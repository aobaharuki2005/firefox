/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

/*
 * On macOS 10.9-10.14 the Widevine CDM verifies the host (VMP) against files
 * signed by Mozilla. Momiji's own binaries are not signed that way, so the
 * latest official Firefox release archive is downloaded and unpacked by the
 * GMP code (LegacyWidevine.cpp) into <profile>/gmp-widevinecdm-host. Release
 * builds ship that archive in Contents/MacOS, and then nothing is downloaded.
 */

const lazy = {};
ChromeUtils.defineESModuleGetters(lazy, {
  clearTimeout: "resource://gre/modules/Timer.sys.mjs",
  setTimeout: "resource://gre/modules/Timer.sys.mjs",
  Downloads: "resource://gre/modules/Downloads.sys.mjs",
});

const PREF_ENABLED = "media.gmp-widevinecdm.legacy-host.enabled";
const VERSIONS_URL =
  "https://product-details.mozilla.org/1.0/firefox_versions.json";
const RELEASES_URL = "https://archive.mozilla.org/pub/firefox/releases/";
const ARCHIVE_NAME = "firefox.complete.mar";
const VERSION_FILE = "version.txt";
const READY_FILE = ".ready";
const FETCH_TIMEOUT_MS = 30000;

export var GMPLegacyHost = {
  isLegacyMacOS() {
    if (Services.appinfo.OS != "Darwin") {
      return false;
    }
    let darwin = parseInt(Services.sysinfo.getProperty("version"), 10);
    return darwin >= 13 && darwin <= 18;
  },

  async ensureHostFiles(log) {
    if (
      !this.isLegacyMacOS() ||
      !Services.prefs.getBoolPref(PREF_ENABLED, true)
    ) {
      return;
    }
    let bundled = PathUtils.join(
      Services.dirsvc.get("CurProcD", Ci.nsIFile).path,
      ARCHIVE_NAME
    );
    if (await IOUtils.exists(bundled)) {
      return;
    }
    let dir = PathUtils.join(PathUtils.profileDir, "gmp-widevinecdm-host");
    let archive = PathUtils.join(dir, ARCHIVE_NAME);
    try {
      if (
        (await IOUtils.exists(PathUtils.join(dir, READY_FILE))) ||
        (await IOUtils.exists(PathUtils.join(dir, VERSION_FILE))) ||
        (await IOUtils.exists(archive))
      ) {
        return;
      }

      let version = (
        await fetchJSON(VERSIONS_URL, FETCH_TIMEOUT_MS)
      ).LATEST_FIREFOX_VERSION;
      if (!/^\d+(\.\d+){1,2}$/.test(version)) {
        throw new Error("unexpected version " + version);
      }
      let base = RELEASES_URL + version + "/";
      let marName = "update/mac/en-US/firefox-" + version + ".complete.mar";
      let sums = await fetchText(base + "SHA512SUMS", FETCH_TIMEOUT_MS);
      let expected = null;
      for (let line of sums.split("\n")) {
        let [hash, name] = line.trim().split(/\s+/);
        if (name === marName && /^[0-9a-f]{128}$/.test(hash)) {
          expected = hash;
        }
      }
      if (!expected) {
        throw new Error("no checksum for " + marName);
      }

      await IOUtils.makeDirectory(dir, { createAncestors: true });
      let partial = archive + ".part";
      let download = await lazy.Downloads.createDownload({
        source: { url: base + marName, isPrivate: true },
        target: partial,
      });
      await download.start();
      let actual = await IOUtils.computeHexDigest(partial, "sha512");
      if (actual !== expected) {
        await IOUtils.remove(partial, { ignoreAbsent: true });
        throw new Error("checksum mismatch");
      }
      await IOUtils.writeUTF8(PathUtils.join(dir, VERSION_FILE), version);
      await IOUtils.move(partial, archive);
      log.info("legacy Widevine host archive " + version + " downloaded");
    } catch (e) {
      log.warn("legacy Widevine host download failed", e);
    }
  },
};

async function fetchText(url, timeout) {
  let controller = new AbortController();
  let timer = lazy.setTimeout(() => controller.abort(), timeout);
  try {
    let res = await fetch(url, { signal: controller.signal });
    if (!res.ok) {
      throw new Error(url + " returned " + res.status);
    }
    return await res.text();
  } finally {
    lazy.clearTimeout(timer);
  }
}

async function fetchJSON(url, timeout) {
  return JSON.parse(await fetchText(url, timeout));
}
