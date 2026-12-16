/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "WidevineMachOPatch.h"

#include <mach-o/loader.h>
#include <mach/machine.h>

#include <cstring>
#include <set>

namespace mozilla::gmp {

namespace {

constexpr char kLibSystem[] = "/usr/lib/libSystem.B.dylib";
constexpr char kLibObjc[] = "/usr/lib/libobjc.A.dylib";
constexpr uint32_t kLcLoadWeakDylib = 0x80000018;
constexpr uint32_t kLcReexportDylib = 0x8000001f;
constexpr uint32_t kLcLazyLoadDylib = 0x20;
constexpr uint32_t kLcLoadUpwardDylib = 0x80000023;
constexpr uint32_t kLcDyldInfo = 0x22;
constexpr uint32_t kLcDyldInfoOnly = 0x80000022;
constexpr uint32_t kLcDyldChainedFixups = 0x80000034;
constexpr uint32_t kSegReadOnly = 0x10;

struct LoadCommand {
  size_t mOffset;
  uint32_t mCmd;
  uint32_t mSize;
};

bool IsDylibCommand(uint32_t aCmd) {
  return aCmd == LC_LOAD_DYLIB || aCmd == kLcLoadWeakDylib ||
         aCmd == kLcReexportDylib || aCmd == kLcLazyLoadDylib ||
         aCmd == kLcLoadUpwardDylib;
}

template <typename T>
bool ReadAt(const std::vector<uint8_t>& aImage, size_t aOffset, T& aOut) {
  if (aOffset > aImage.size() || aImage.size() - aOffset < sizeof(T)) {
    return false;
  }
  memcpy(&aOut, aImage.data() + aOffset, sizeof(T));
  return true;
}

template <typename T>
void WriteAt(std::vector<uint8_t>& aImage, size_t aOffset, const T& aValue) {
  memcpy(aImage.data() + aOffset, &aValue, sizeof(T));
}

bool ReadDylibName(const std::vector<uint8_t>& aImage, const LoadCommand& aCmd,
                   std::string& aName, size_t& aNameOffset) {
  dylib_command dc;
  if (aCmd.mSize < sizeof(dc) || !ReadAt(aImage, aCmd.mOffset, dc)) {
    return false;
  }
  if (dc.dylib.name.offset < sizeof(dc) || dc.dylib.name.offset >= aCmd.mSize) {
    return false;
  }
  const char* begin = reinterpret_cast<const char*>(aImage.data()) +
                      aCmd.mOffset + dc.dylib.name.offset;
  size_t room = aCmd.mSize - dc.dylib.name.offset;
  size_t len = strnlen(begin, room);
  if (len == room) {
    return false;
  }
  aName.assign(begin, len);
  aNameOffset = aCmd.mOffset + dc.dylib.name.offset;
  return true;
}

// Also clears the required compatibility version, which the new library may
// not meet.
bool OverwriteName(std::vector<uint8_t>& aImage, const LoadCommand& aCmd,
                   size_t aNameOffset, const std::string& aNewName) {
  size_t room = aCmd.mOffset + aCmd.mSize - aNameOffset;
  if (aNewName.size() + 1 > room) {
    return false;
  }
  memset(aImage.data() + aNameOffset, 0, room);
  memcpy(aImage.data() + aNameOffset, aNewName.data(), aNewName.size());
  dylib_command dc;
  if (ReadAt(aImage, aCmd.mOffset, dc)) {
    dc.dylib.compatibility_version = 0;
    WriteAt(aImage, aCmd.mOffset, dc);
  }
  return true;
}

// Collects the positive library ordinals a dyld bind opcode stream binds
// through.
bool ScanBindStream(const std::vector<uint8_t>& aImage, uint32_t aOffset,
                    uint32_t aSize, std::set<uint64_t>& aUsed,
                    std::string& aError) {
  if (!aSize) {
    return true;
  }
  if (aOffset > aImage.size() || aImage.size() - aOffset < aSize) {
    aError = "bind stream is outside the image";
    return false;
  }
  const uint8_t* p = aImage.data() + aOffset;
  const uint8_t* end = p + aSize;
  uint64_t ordinal = 0;

  auto skipUleb = [&](uint64_t* aValue) {
    uint64_t value = 0;
    unsigned shift = 0;
    while (p < end) {
      uint8_t byte = *p++;
      if (shift < 64) {
        value |= uint64_t(byte & 0x7f) << shift;
      }
      shift += 7;
      if (!(byte & 0x80)) {
        if (aValue) {
          *aValue = value;
        }
        return true;
      }
    }
    return false;
  };
  auto record = [&]() {
    if (ordinal) {
      aUsed.insert(ordinal);
    }
  };

  while (p < end) {
    uint8_t byte = *p++;
    uint8_t imm = byte & 0x0f;
    bool ok = true;
    switch (byte & 0xf0) {
      case BIND_OPCODE_DONE:
        break;
      case BIND_OPCODE_SET_DYLIB_ORDINAL_IMM:
        ordinal = imm;
        break;
      case BIND_OPCODE_SET_DYLIB_ORDINAL_ULEB:
        ok = skipUleb(&ordinal);
        break;
      case BIND_OPCODE_SET_DYLIB_SPECIAL_IMM:
        ordinal = 0;
        break;
      case BIND_OPCODE_SET_SYMBOL_TRAILING_FLAGS_IMM:
        while (p < end && *p++) {
        }
        break;
      case BIND_OPCODE_SET_TYPE_IMM:
        break;
      case BIND_OPCODE_SET_ADDEND_SLEB:
      case BIND_OPCODE_SET_SEGMENT_AND_OFFSET_ULEB:
      case BIND_OPCODE_ADD_ADDR_ULEB:
        ok = skipUleb(nullptr);
        break;
      case BIND_OPCODE_DO_BIND:
      case BIND_OPCODE_DO_BIND_ADD_ADDR_IMM_SCALED:
        record();
        break;
      case BIND_OPCODE_DO_BIND_ADD_ADDR_ULEB:
        record();
        ok = skipUleb(nullptr);
        break;
      case BIND_OPCODE_DO_BIND_ULEB_TIMES_SKIPPING_ULEB:
        record();
        ok = skipUleb(nullptr) && skipUleb(nullptr);
        break;
      default:
        aError = "unsupported bind opcode";
        return false;
    }
    if (!ok) {
      aError = "truncated bind stream";
      return false;
    }
  }
  return true;
}

}  // namespace

bool PatchWidevineForLegacyMac(std::vector<uint8_t>& aImage,
                               const WidevinePatchOptions& aOptions,
                               std::string& aError) {
  mach_header_64 header;
  if (!ReadAt(aImage, 0, header) || header.magic != MH_MAGIC_64 ||
      header.cputype != CPU_TYPE_X86_64 || header.filetype != MH_DYLIB) {
    aError = "not a thin x86_64 dylib";
    return false;
  }
  size_t commandsEnd = sizeof(header) + size_t(header.sizeofcmds);
  if (commandsEnd > aImage.size()) {
    aError = "load commands are outside the image";
    return false;
  }

  std::vector<LoadCommand> commands;
  size_t offset = sizeof(header);
  for (uint32_t i = 0; i < header.ncmds; i++) {
    load_command lc;
    if (offset + sizeof(lc) > commandsEnd || !ReadAt(aImage, offset, lc) ||
        lc.cmdsize < sizeof(lc) || lc.cmdsize > commandsEnd - offset) {
      aError = "malformed load command";
      return false;
    }
    commands.push_back({offset, lc.cmd, lc.cmdsize});
    offset += lc.cmdsize;
  }

  const LoadCommand* dyldInfo = nullptr;
  const LoadCommand* libSystem = nullptr;
  size_t libSystemNameOffset = 0;
  const LoadCommand* libObjc = nullptr;
  size_t libObjcNameOffset = 0;
  struct Absent {
    const LoadCommand* mCommand;
    size_t mNameOffset;
    uint64_t mOrdinal;
    std::string mName;
  };
  std::vector<Absent> absent;
  std::vector<std::pair<Absent, std::string>> alternatives;
  uint64_t ordinal = 0;

  for (const LoadCommand& command : commands) {
    if (command.mCmd == kLcDyldChainedFixups) {
      aError = "chained fixups are not supported";
      return false;
    }
    if (command.mCmd == kLcDyldInfo || command.mCmd == kLcDyldInfoOnly) {
      dyldInfo = &command;
    }
    if (!IsDylibCommand(command.mCmd)) {
      continue;
    }
    ordinal++;
    std::string name;
    size_t nameOffset;
    if (!ReadDylibName(aImage, command, name, nameOffset)) {
      aError = "malformed dylib load command";
      return false;
    }
    if (command.mCmd != LC_LOAD_DYLIB) {
      continue;
    }
    if (name == kLibSystem) {
      if (libSystem) {
        aError = "more than one libSystem load command";
        return false;
      }
      libSystem = &command;
      libSystemNameOffset = nameOffset;
    } else if (name == kLibObjc) {
      libObjc = &command;
      libObjcNameOffset = nameOffset;
    } else if (!name.empty() && name[0] != '@' && aOptions.mLibraryExists &&
               !aOptions.mLibraryExists(name)) {
      Absent entry = {&command, nameOffset, ordinal, name};
      const std::string* alternative = nullptr;
      for (const auto& pair : aOptions.mAlternatives) {
        if (pair.first == name && aOptions.mLibraryExists(pair.second) &&
            pair.second.size() + 1 <=
                command.mSize - (nameOffset - command.mOffset)) {
          alternative = &pair.second;
          break;
        }
      }
      if (alternative) {
        alternatives.push_back({entry, *alternative});
      } else {
        absent.push_back(entry);
      }
    }
  }

  if (!libSystem) {
    aError = "no libSystem load command";
    return false;
  }
  if (!dyldInfo) {
    aError = "no dyld info load command";
    return false;
  }

  dyld_info_command info;
  if (!ReadAt(aImage, dyldInfo->mOffset, info)) {
    aError = "malformed dyld info";
    return false;
  }
  std::set<uint64_t> used;
  if (!ScanBindStream(aImage, info.bind_off, info.bind_size, used, aError) ||
      !ScanBindStream(aImage, info.lazy_bind_off, info.lazy_bind_size, used,
                      aError)) {
    return false;
  }
  for (const Absent& a : absent) {
    if (used.count(a.mOrdinal)) {
      aError =
          "symbols are bound from a library absent on this host: " + a.mName;
      return false;
    }
  }

  if (!OverwriteName(aImage, *libSystem, libSystemNameOffset,
                     aOptions.mShimPath)) {
    aError = "shim path does not fit in the libSystem load command";
    return false;
  }
  for (const Absent& a : absent) {
    if (!OverwriteName(aImage, *a.mCommand, a.mNameOffset, kLibSystem)) {
      aError = "no room to repoint " + a.mName;
      return false;
    }
  }
  for (const auto& [a, path] : alternatives) {
    if (!OverwriteName(aImage, *a.mCommand, a.mNameOffset, path)) {
      aError = "no room to repoint " + a.mName;
      return false;
    }
  }
  if (aOptions.mRepointObjcToShim && libObjc &&
      !OverwriteName(aImage, *libObjc, libObjcNameOffset, aOptions.mShimPath)) {
    aError = "shim path does not fit in the libobjc load command";
    return false;
  }

  if (aOptions.mRenameDataConst) {
    for (const LoadCommand& command : commands) {
      segment_command_64 seg;
      if (command.mCmd != LC_SEGMENT_64) {
        continue;
      }
      if (command.mSize < sizeof(seg) ||
          !ReadAt(aImage, command.mOffset, seg)) {
        aError = "malformed segment command";
        return false;
      }
      if (strncmp(seg.segname, "__DATA_CONST", sizeof(seg.segname)) != 0) {
        continue;
      }
      if (command.mSize <
          sizeof(seg) + size_t(seg.nsects) * sizeof(section_64)) {
        aError = "malformed segment command";
        return false;
      }
      memset(seg.segname, 0, sizeof(seg.segname));
      memcpy(seg.segname, "__DATA", 6);
      seg.flags &= ~kSegReadOnly;
      WriteAt(aImage, command.mOffset, seg);
      for (uint32_t s = 0; s < seg.nsects; s++) {
        size_t sectionOffset =
            command.mOffset + sizeof(seg) + size_t(s) * sizeof(section_64);
        section_64 sect;
        ReadAt(aImage, sectionOffset, sect);
        memset(sect.segname, 0, sizeof(sect.segname));
        memcpy(sect.segname, "__DATA", 6);
        WriteAt(aImage, sectionOffset, sect);
      }
    }
  }
  return true;
}

}  // namespace mozilla::gmp
