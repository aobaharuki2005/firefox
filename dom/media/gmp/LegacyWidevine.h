/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#ifndef LegacyWidevine_h_
#define LegacyWidevine_h_

#include <string>
#include <utility>
#include <vector>

#include "nsString.h"
#include "nsTArray.h"

namespace mozilla::gmp {

/**
 * On macOS 10.9-10.14, the current Widevine CDM cannot be loaded as shipped.
 * Writes a copy next to it, patched by PatchWidevineForLegacyMac, together
 * with a copy of the gap library, and returns the copy's path in aLoadPath.
 * The original is never modified, since the CDM verifies its host against it.
 *
 * On any other OS aLoadPath is aCdmPath and the result is true. On failure
 * aLoadPath is aCdmPath and the result is false.
 *
 * aShimSourcePath is the path of libwvgap.dylib in the application bundle.
 */
bool PrepareLegacyWidevineCdm(const nsACString& aCdmPath,
                              const nsACString& aShimSourcePath,
                              nsACString& aLoadPath);

// True on macOS 10.9-10.14, where the Widevine CDM needs the treatment above.
bool IsLegacyMacOS();

// The directory that holds Mozilla's signed host files, derived from the path
// of the CDM: <profile>/gmp-widevinecdm-host.
std::string LegacyWidevineHostDir(const std::string& aCdmPath);

// If a downloaded Firefox archive (firefox.complete.mar) is waiting in the host
// directory, extracts the files the CDM verifies as its host, keeping their
// bundle-relative layout, and deletes the archive. Returns whether the host
// files are ready. Safe to call from several processes at once.
bool EnsureLegacyWidevineHostFiles(const std::string& aHostDir);

// Appends the host files in the order the CDM expects after the CDM itself:
// the media plugin helper, firefox and XUL, each with its signature.
// Returns false, appending nothing, unless all of them are present.
bool GetLegacyWidevineHostFiles(
    const std::string& aHostDir,
    nsTArray<std::pair<nsCString, nsCString>>& aPairs);

}  // namespace mozilla::gmp

#endif  // LegacyWidevine_h_
