/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "LegacyWidevine.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <unistd.h>

#include <string>
#include <vector>

#include "GMPLog.h"
#include "WidevineMachOPatch.h"
#include "WidevineMarExtract.h"
#include "nsDirectoryServiceDefs.h"
#include "nsDirectoryServiceUtils.h"
#include "nsIFile.h"

namespace mozilla::gmp {

namespace {

constexpr char kShimName[] = "libwvgap.dylib";
constexpr char kPatchedName[] = "libwidevinecdm.legacy.dylib";
constexpr char kShimLoadPath[] = "@loader_path/libwvgap.dylib";

// Darwin 11 is OS X 10.7 and Darwin 18 is macOS 10.14.
constexpr int kFirstLegacyDarwin = 11;
constexpr int kLastLegacyDarwin = 18;
// Up to and including OS X 10.7, libobjc does not export NSObject.
constexpr int kLastNoObjcNSObjectDarwin = 11;
// Up to and including OS X 10.7, CoreGraphics lives inside ApplicationServices.
constexpr char kCoreGraphics[] =
    "/System/Library/Frameworks/CoreGraphics.framework/Versions/A/CoreGraphics";
constexpr char kApplicationServices[] =
    "/System/Library/Frameworks/ApplicationServices.framework/"
    "ApplicationServices";
// Up to and including OS X 10.11 (Darwin 15), the ObjC runtime only reads
// __objc_imageinfo from __DATA.
constexpr int kLastRenameDataConstDarwin = 15;

constexpr char kHostDirName[] = "gmp-widevinecdm-host";
constexpr char kArchiveName[] = "firefox.complete.mar";
constexpr char kReadyName[] = ".ready";
constexpr char kLockName[] = ".lock";

struct HostFileLayout {
  const char* mImage;
  const char* mSignature;
  uint64_t mMaxSize;
};

// Mozilla's own bundle layout. The CDM rejects the host files as tampered
// when they are stored under other names.
constexpr HostFileLayout kHostFiles[] = {
    {"Contents/MacOS/media-plugin-helper.app/Contents/MacOS/"
     "Firefox Media Plugin Helper",
     "Contents/MacOS/media-plugin-helper.app/Contents/Resources/"
     "Firefox Media Plugin Helper.sig",
     16ull << 20},
    {"Contents/MacOS/firefox", "Contents/Resources/firefox.sig", 16ull << 20},
    {"Contents/MacOS/XUL", "Contents/Resources/XUL.sig", 768ull << 20},
};
constexpr uint64_t kMaxSignatureSize = 1ull << 20;

bool FileExists(const std::string& aPath) {
  struct stat st;
  return stat(aPath.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

bool HostFilesPresent(const std::string& aHostDir) {
  if (!FileExists(aHostDir + "/" + kReadyName)) {
    return false;
  }
  for (const HostFileLayout& file : kHostFiles) {
    if (!FileExists(aHostDir + "/" + file.mImage) ||
        !FileExists(aHostDir + "/" + file.mSignature)) {
      return false;
    }
  }
  return true;
}

int DarwinMajorVersion() {
  char release[32] = {};
  size_t length = sizeof(release) - 1;
  if (sysctlbyname("kern.osrelease", release, &length, nullptr, 0) != 0) {
    return 0;
  }
  return atoi(release);
}

bool ReadFile(const std::string& aPath, std::vector<uint8_t>& aOut) {
  FILE* file = fopen(aPath.c_str(), "rb");
  if (!file) {
    return false;
  }
  struct stat st;
  bool ok = fstat(fileno(file), &st) == 0 && st.st_size > 0;
  if (ok) {
    aOut.resize(size_t(st.st_size));
    ok = fread(aOut.data(), 1, aOut.size(), file) == aOut.size();
  }
  fclose(file);
  return ok;
}

bool WriteFileAtomically(const std::string& aPath, const uint8_t* aData,
                         size_t aSize) {
  std::string temp = aPath + ".tmp" + std::to_string(getpid());
  int fd = open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0755);
  if (fd < 0) {
    return false;
  }
  size_t written = 0;
  while (written < aSize) {
    ssize_t n = write(fd, aData + written, aSize - written);
    if (n <= 0) {
      close(fd);
      unlink(temp.c_str());
      return false;
    }
    written += size_t(n);
  }
  if (close(fd) != 0 || rename(temp.c_str(), aPath.c_str()) != 0) {
    unlink(temp.c_str());
    return false;
  }
  return true;
}

// True if aDest exists, has aSize bytes and is not older than aSource.
bool IsCurrent(const std::string& aDest, const std::string& aSource,
               size_t aSize) {
  struct stat dest, source;
  return stat(aDest.c_str(), &dest) == 0 &&
         stat(aSource.c_str(), &source) == 0 && size_t(dest.st_size) == aSize &&
         dest.st_mtimespec.tv_sec >= source.st_mtimespec.tv_sec;
}

// True if the host files were extracted from aArchive or a newer one.
bool ExtractedFrom(const std::string& aHostDir, const std::string& aArchive) {
  struct stat marker, archive;
  return HostFilesPresent(aHostDir) &&
         stat((aHostDir + "/" + kReadyName).c_str(), &marker) == 0 &&
         stat(aArchive.c_str(), &archive) == 0 &&
         marker.st_mtimespec.tv_sec >= archive.st_mtimespec.tv_sec;
}

// The path of aName in Contents/MacOS of the running application.
std::string BundledFilePath(const char* aName) {
  nsCOMPtr<nsIFile> file;
  nsAutoCString path;
  if (NS_FAILED(NS_GetSpecialDirectory(NS_GRE_BIN_DIR, getter_AddRefs(file))) ||
      NS_FAILED(file->AppendNative(nsDependentCString(aName))) ||
      NS_FAILED(file->GetNativePath(path))) {
    return std::string();
  }
  return std::string(path.get(), path.Length());
}

}  // namespace

bool IsLegacyMacOS() {
  int darwin = DarwinMajorVersion();
  return darwin >= kFirstLegacyDarwin && darwin <= kLastLegacyDarwin;
}

std::string LegacyWidevineHostDir(const std::string& aCdmPath) {
  // <profile>/gmp-widevinecdm/<version>/libwidevinecdm.dylib
  std::string path = aCdmPath;
  for (int i = 0; i < 3; i++) {
    size_t slash = path.rfind('/');
    if (slash == std::string::npos) {
      return std::string();
    }
    path.resize(slash);
  }
  return path + "/" + kHostDirName;
}

std::string LegacyWidevineBundledArchive() {
  return BundledFilePath(kArchiveName);
}

std::string LegacyWidevineShimPath() { return BundledFilePath(kShimName); }

bool EnsureLegacyWidevineHostFiles(const std::string& aHostDir,
                                   const std::string& aBundledArchive) {
  std::string archive = aHostDir + "/" + kArchiveName;
  bool downloaded = FileExists(archive);
  bool bundled = !aBundledArchive.empty() && FileExists(aBundledArchive);
  if (!downloaded && !bundled) {
    return HostFilesPresent(aHostDir);
  }
  if (!downloaded && ExtractedFrom(aHostDir, aBundledArchive)) {
    return true;
  }

  mkdir(aHostDir.c_str(), 0755);
  int lock = open((aHostDir + "/" + kLockName).c_str(), O_RDWR | O_CREAT, 0600);
  if (lock < 0) {
    return false;
  }
  bool ready = false;
  if (flock(lock, LOCK_EX) == 0) {
    downloaded = FileExists(archive);
    // A downloaded archive is consumed. The one shipped in the application
    // bundle is only read, and is extracted again when it is newer than the
    // marker.
    const std::string& source = downloaded ? archive : aBundledArchive;
    if (!downloaded && ExtractedFrom(aHostDir, aBundledArchive)) {
      ready = HostFilesPresent(aHostDir);
    } else {
      // Another process may be about to read the old files; the marker keeps
      // it from pairing them with half-replaced ones.
      unlink((aHostDir + "/" + kReadyName).c_str());
      std::vector<MarMemberToExtract> wanted;
      for (const HostFileLayout& file : kHostFiles) {
        wanted.push_back({file.mImage, file.mImage, file.mMaxSize});
        wanted.push_back({file.mSignature, file.mSignature, kMaxSignatureSize});
      }
      std::string error;
      if (ExtractMarMembers(source, aHostDir, wanted, error)) {
        int marker = open((aHostDir + "/" + kReadyName).c_str(),
                          O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (marker >= 0) {
          close(marker);
          ready = HostFilesPresent(aHostDir);
        }
      } else {
        GMP_LOG_ERROR("{} cannot extract {}: {}", __func__, source.c_str(),
                      error.c_str());
      }
      if (downloaded) {
        unlink(archive.c_str());
      }
    }
    flock(lock, LOCK_UN);
  }
  close(lock);
  return ready;
}

bool GetLegacyWidevineHostFiles(
    const std::string& aHostDir,
    nsTArray<std::pair<nsCString, nsCString>>& aPairs) {
  if (!HostFilesPresent(aHostDir)) {
    return false;
  }
  for (const HostFileLayout& file : kHostFiles) {
    aPairs.AppendElement(
        std::make_pair(nsCString((aHostDir + "/" + file.mImage).c_str()),
                       nsCString((aHostDir + "/" + file.mSignature).c_str())));
  }
  return true;
}

bool PrepareLegacyWidevineCdm(const nsACString& aCdmPath,
                              const nsACString& aShimSourcePath,
                              nsACString& aLoadPath) {
  aLoadPath.Assign(aCdmPath);

  int darwin = DarwinMajorVersion();
  if (darwin < kFirstLegacyDarwin || darwin > kLastLegacyDarwin) {
    return true;
  }

  std::string cdmPath(aCdmPath.BeginReading(), aCdmPath.Length());
  std::string shimSource(aShimSourcePath.BeginReading(),
                         aShimSourcePath.Length());
  size_t slash = cdmPath.rfind('/');
  if (slash == std::string::npos) {
    return false;
  }
  std::string directory = cdmPath.substr(0, slash + 1);
  std::string shimDest = directory + kShimName;
  std::string patchedPath = directory + kPatchedName;

  std::vector<uint8_t> shim;
  if (!ReadFile(shimSource, shim)) {
    GMP_LOG_ERROR("{} cannot read the gap library {}", __func__,
                  shimSource.c_str());
    return false;
  }
  if (!IsCurrent(shimDest, shimSource, shim.size()) &&
      !WriteFileAtomically(shimDest, shim.data(), shim.size())) {
    GMP_LOG_ERROR("{} cannot write {}", __func__, shimDest.c_str());
    return false;
  }

  struct stat original;
  if (stat(cdmPath.c_str(), &original) != 0) {
    return false;
  }
  if (!IsCurrent(patchedPath, cdmPath, size_t(original.st_size)) ||
      !IsCurrent(patchedPath, shimSource, size_t(original.st_size))) {
    std::vector<uint8_t> image;
    if (!ReadFile(cdmPath, image)) {
      GMP_LOG_ERROR("{} cannot read {}", __func__, cdmPath.c_str());
      return false;
    }
    WidevinePatchOptions options;
    options.mShimPath = kShimLoadPath;
    options.mRenameDataConst = darwin <= kLastRenameDataConstDarwin;
    options.mRepointObjcToShim = darwin <= kLastNoObjcNSObjectDarwin;
    options.mAlternatives.push_back({kCoreGraphics, kApplicationServices});
    options.mLibraryExists = [](const std::string& aPath) {
      return access(aPath.c_str(), F_OK) == 0;
    };
    std::string error;
    if (!PatchWidevineForLegacyMac(image, options, error)) {
      GMP_LOG_ERROR("{} cannot patch {}: {}", __func__, cdmPath.c_str(),
                    error.c_str());
      return false;
    }
    if (!WriteFileAtomically(patchedPath, image.data(), image.size())) {
      GMP_LOG_ERROR("{} cannot write {}", __func__, patchedPath.c_str());
      return false;
    }
  }

  aLoadPath.Assign(patchedPath.c_str(), patchedPath.length());
  GMP_LOG_DEBUG("{} loading {}", __func__, patchedPath.c_str());
  return true;
}

}  // namespace mozilla::gmp
