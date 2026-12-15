/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#ifndef WidevineMachOPatch_h_
#define WidevineMachOPatch_h_

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace mozilla::gmp {

struct WidevinePatchOptions {
  // Path written over the CDM's libSystem load command. Must fit in the space
  // the original "/usr/lib/libSystem.B.dylib" command occupies.
  std::string mShimPath;
  // Rename __DATA_CONST to __DATA, for ObjC runtimes that only look for
  // __objc_imageinfo in __DATA.
  bool mRenameDataConst = false;
  // Reports whether a dependent library exists on this host.
  std::function<bool(const std::string&)> mLibraryExists;
  // For a library that is absent on this host, another path to load it from,
  // e.g. a framework that older systems nest inside an umbrella framework.
  // Used when the path exists and fits in the load command.
  std::vector<std::pair<std::string, std::string>> mAlternatives;
  // Point the libobjc load command at the shim too. For hosts whose libobjc
  // does not export NSObject: the shim re-exports it from Foundation.
  bool mRepointObjcToShim = false;
};

// Rewrites a thin x86_64 dylib in place so that an old dyld accepts it:
//  - the libSystem load command is pointed at the shim, which re-exports
//    libSystem and defines the symbols the host's libSystem lacks;
//  - libraries absent on the host are pointed at an alternative path when one
//    is given and exists, else at libSystem, so that library ordinals do not
//    shift. Fails if the image binds a symbol from one of the latter;
//  - optionally renames __DATA_CONST to __DATA.
// Only load commands and segment names are touched. Images with chained
// fixups are rejected.
bool PatchWidevineForLegacyMac(std::vector<uint8_t>& aImage,
                               const WidevinePatchOptions& aOptions,
                               std::string& aError);

}  // namespace mozilla::gmp

#endif  // WidevineMachOPatch_h_
