/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

// This file contains branding-specific prefs.

pref("startup.homepage_override_url", "about:blank");
pref("startup.homepage_welcome_url", "about:blank");
pref("startup.homepage_welcome_url.additional", "");
// The time interval between checks for a new version (in seconds)
pref("app.update.interval", 7200); // 2 hours
// Give the user x seconds to react before showing the big UI. default=12 hours
pref("app.update.promptWaitTime", 43200);
// URL user can browse to manually if for some reason all update installation
// attempts fail.
pref("app.update.url.manual", "https://github.com/aobaharuki2005/momiji-web-browser");
// A default value for the "More information about this update" link
// supplied in the "An update is available" page of the update wizard.
pref("app.update.url.details", "https://github.com/aobaharuki2005/momiji-web-browser");

pref("app.releaseNotesURL", "https://github.com/aobaharuki2005/momiji-web-browser");
pref("app.releaseNotesURL.aboutDialog", "https://github.com/aobaharuki2005/momiji-web-browser");
pref("app.releaseNotesURL.prompt", "https://github.com/aobaharuki2005/momiji-web-browser");

// The number of days a binary is permitted to be old
// without checking for an update.  This assumes that
// app.update.checkInstallTime is true.
pref("app.update.checkInstallTime.days", 2);

// Give the user x seconds to reboot before showing a badge on the hamburger
// button. default=immediately
pref("app.update.badgeWaitTime", 0);

// Software variable-font instancing (before 10.13) and outline drawing
// (before 10.10). Without the first, variable web fonts are rejected or
// flattened, e.g. icon fonts declared with tech(variations).
pref("gfx.font_rendering.legacy_macos.variations", true);
pref("gfx.font_rendering.legacy_macos.outlines", true);

// Number of usages of the web console.
// If this is less than 5, then pasting code into the web console is disabled
pref("devtools.selfxss.count", 5);


/* MOMIJI TWEAKS */
// Disable preboarding experience by default on Momiji
pref("browser.preonboarding.enabled", false);

// Disable data collection permissions.
pref("extensions.dataCollectionPermissions.enabled", false);

// Enable installation of unsigned extensions by default
pref("extensions.langpacks.signatures.required", false);
pref("xpinstall.signatures.required", false);