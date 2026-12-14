/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#ifndef WidevineMarExtract_h_
#define WidevineMarExtract_h_

#include <cstdint>
#include <string>
#include <vector>

namespace mozilla::gmp {

struct MarMemberToExtract {
  // Member name inside the archive, matched exactly.
  std::string mName;
  // Path of the extracted file relative to the destination directory.
  std::string mDestination;
  // Upper bound on the decompressed size.
  uint64_t mMaxSize;
};

// Extracts the given members of an xz-compressed Mozilla archive (MAR) into
// aDestDir. Members are matched by exact name and written only to the fixed
// destinations given, never to paths derived from the archive. Each file is
// written to a temporary name and renamed into place. Fails if a member is
// missing or duplicated, if the index is malformed or out of range, or if a
// member decompresses to more than its limit.
bool ExtractMarMembers(const std::string& aMarPath,
                       const std::string& aDestDir,
                       const std::vector<MarMemberToExtract>& aWanted,
                       std::string& aError);

}  // namespace mozilla::gmp

#endif  // WidevineMarExtract_h_
