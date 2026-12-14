/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "WidevineMarExtract.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <memory>

#ifndef XZ_USE_CRC64
#  define XZ_USE_CRC64 1
#endif
#include "xz.h"

namespace mozilla::gmp {

namespace {

constexpr size_t kChunkSize = 64 * 1024;
constexpr uint32_t kDictionaryLimit = 128 * 1024 * 1024;
constexpr uint32_t kMarHeaderSize = 8;

struct FileCloser {
  void operator()(FILE* aFile) const {
    if (aFile) {
      fclose(aFile);
    }
  }
};
using FilePtr = std::unique_ptr<FILE, FileCloser>;

bool ReadBigEndian(const std::vector<uint8_t>& aBytes, size_t aOffset,
                   uint32_t& aOut) {
  if (aOffset > aBytes.size() || aBytes.size() - aOffset < 4) {
    return false;
  }
  aOut = (uint32_t(aBytes[aOffset]) << 24) | (uint32_t(aBytes[aOffset + 1]) << 16) |
         (uint32_t(aBytes[aOffset + 2]) << 8) | uint32_t(aBytes[aOffset + 3]);
  return true;
}

bool ReadAt(FILE* aFile, uint64_t aOffset, void* aOut, size_t aSize) {
  return fseeko(aFile, off_t(aOffset), SEEK_SET) == 0 &&
         fread(aOut, 1, aSize, aFile) == aSize;
}

bool MakeDirectories(const std::string& aPath) {
  for (size_t i = 1; i <= aPath.size(); i++) {
    if (i == aPath.size() || aPath[i] == '/') {
      std::string part = aPath.substr(0, i);
      if (mkdir(part.c_str(), 0755) != 0 && errno != EEXIST) {
        return false;
      }
    }
  }
  return true;
}

// Decompresses the xz stream stored at aOffset, of aSize bytes, into aOut.
bool DecompressMember(FILE* aMar, uint64_t aOffset, uint32_t aSize,
                      uint64_t aMaxSize, FILE* aOut) {
  struct xz_dec* decoder = xz_dec_init(XZ_DYNALLOC, kDictionaryLimit);
  if (!decoder) {
    return false;
  }
  std::vector<uint8_t> input(kChunkSize), output(kChunkSize);
  struct xz_buf buffer = {};
  buffer.out = output.data();
  buffer.out_size = output.size();
  uint32_t remaining = aSize;
  uint64_t produced = 0;
  uint64_t position = aOffset;
  bool ok = false;

  while (true) {
    if (buffer.in_pos == buffer.in_size && remaining) {
      size_t n = remaining < input.size() ? remaining : input.size();
      if (!ReadAt(aMar, position, input.data(), n)) {
        break;
      }
      position += n;
      remaining -= uint32_t(n);
      buffer.in = input.data();
      buffer.in_pos = 0;
      buffer.in_size = n;
    }
    enum xz_ret ret = xz_dec_run(decoder, &buffer);
    bool hadOutput = buffer.out_pos != 0;
    if (hadOutput) {
      produced += buffer.out_pos;
      if (produced > aMaxSize ||
          fwrite(output.data(), 1, buffer.out_pos, aOut) != buffer.out_pos) {
        break;
      }
      buffer.out_pos = 0;
    }
    if (ret == XZ_STREAM_END) {
      ok = produced > 0;
      break;
    }
    if (ret != XZ_OK) {
      break;
    }
    if (buffer.in_pos == buffer.in_size && !remaining && !hadOutput) {
      // The decoder wants more input than the member holds.
      break;
    }
  }
  xz_dec_end(decoder);
  return ok;
}

}  // namespace

bool ExtractMarMembers(const std::string& aMarPath,
                       const std::string& aDestDir,
                       const std::vector<MarMemberToExtract>& aWanted,
                       std::string& aError) {
  static bool sInitialized = false;
  if (!sInitialized) {
    xz_crc32_init();
    xz_crc64_init();
    sInitialized = true;
  }

  FilePtr mar(fopen(aMarPath.c_str(), "rb"));
  if (!mar) {
    aError = "cannot open the archive";
    return false;
  }
  struct stat st;
  if (fstat(fileno(mar.get()), &st) != 0 || uint64_t(st.st_size) < kMarHeaderSize ||
      uint64_t(st.st_size) > 0xffffffffull) {
    aError = "unexpected archive size";
    return false;
  }
  uint64_t fileSize = uint64_t(st.st_size);

  std::vector<uint8_t> header(kMarHeaderSize);
  uint32_t indexOffset = 0;
  if (!ReadAt(mar.get(), 0, header.data(), header.size()) ||
      memcmp(header.data(), "MAR1", 4) != 0 ||
      !ReadBigEndian(header, 4, indexOffset) || indexOffset < kMarHeaderSize ||
      uint64_t(indexOffset) + 4 > fileSize) {
    aError = "not a MAR archive";
    return false;
  }
  std::vector<uint8_t> sizeBytes(4);
  uint32_t indexSize = 0;
  if (!ReadAt(mar.get(), indexOffset, sizeBytes.data(), 4) ||
      !ReadBigEndian(sizeBytes, 0, indexSize) ||
      uint64_t(indexOffset) + 4 + indexSize != fileSize) {
    aError = "the archive index is truncated";
    return false;
  }
  std::vector<uint8_t> index(indexSize);
  if (indexSize && !ReadAt(mar.get(), uint64_t(indexOffset) + 4, index.data(),
                           index.size())) {
    aError = "cannot read the archive index";
    return false;
  }

  struct Found {
    uint32_t mOffset;
    uint32_t mSize;
  };
  std::vector<std::unique_ptr<Found>> found(aWanted.size());
  size_t position = 0;
  while (position < index.size()) {
    uint32_t offset, size, flags;
    if (!ReadBigEndian(index, position, offset) ||
        !ReadBigEndian(index, position + 4, size) ||
        !ReadBigEndian(index, position + 8, flags)) {
      aError = "a member entry is truncated";
      return false;
    }
    position += 12;
    size_t nameStart = position;
    while (position < index.size() && index[position]) {
      position++;
    }
    if (position == index.size()) {
      aError = "a member name is unterminated";
      return false;
    }
    std::string name(reinterpret_cast<const char*>(&index[nameStart]),
                     position - nameStart);
    position++;
    for (size_t i = 0; i < aWanted.size(); i++) {
      if (name != aWanted[i].mName) {
        continue;
      }
      if (found[i]) {
        aError = "duplicate member " + name;
        return false;
      }
      if (offset < kMarHeaderSize || offset > indexOffset ||
          size > indexOffset - offset) {
        aError = "member out of range: " + name;
        return false;
      }
      found[i].reset(new Found{offset, size});
    }
  }

  for (size_t i = 0; i < aWanted.size(); i++) {
    if (!found[i]) {
      aError = "the archive lacks " + aWanted[i].mName;
      return false;
    }
  }

  for (size_t i = 0; i < aWanted.size(); i++) {
    std::string path = aDestDir + "/" + aWanted[i].mDestination;
    size_t slash = path.rfind('/');
    if (!MakeDirectories(path.substr(0, slash))) {
      aError = "cannot create the directory for " + aWanted[i].mDestination;
      return false;
    }
    std::string temp = path + ".tmp" + std::to_string(getpid());
    FilePtr out(fopen(temp.c_str(), "wb"));
    if (!out) {
      aError = "cannot create " + aWanted[i].mDestination;
      return false;
    }
    bool ok = DecompressMember(mar.get(), found[i]->mOffset, found[i]->mSize,
                               aWanted[i].mMaxSize, out.get());
    ok = (fflush(out.get()) == 0) && ok;
    out.reset();
    if (!ok || rename(temp.c_str(), path.c_str()) != 0) {
      unlink(temp.c_str());
      aError = "cannot extract " + aWanted[i].mName;
      return false;
    }
  }
  return true;
}

}  // namespace mozilla::gmp
