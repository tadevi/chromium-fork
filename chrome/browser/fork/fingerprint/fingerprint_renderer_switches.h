// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_FORK_FINGERPRINT_FINGERPRINT_RENDERER_SWITCHES_H_
#define CHROME_BROWSER_FORK_FINGERPRINT_FINGERPRINT_RENDERER_SWITCHES_H_

class PrefService;

namespace base {
class CommandLine;
}  // namespace base

namespace content {
class BrowserContext;
}  // namespace content

namespace user_prefs {
class PrefRegistrySyncable;
}  // namespace user_prefs

namespace fingerprint_settings {

// Registers the profile prefs that hold the fingerprint seed and settings.
void RegisterProfilePrefs(user_prefs::PrefRegistrySyncable* registry);

// Passes the profile's fingerprint settings to its renderers. Settings saved in
// the profile take precedence over the browser's --fingerprint-* switches.
// |prefs| belongs to |browser_context|.
void AppendRendererSwitches(const base::CommandLine& browser_command_line,
                            content::BrowserContext* browser_context,
                            PrefService& prefs,
                            base::CommandLine* command_line);

}  // namespace fingerprint_settings

#endif  // CHROME_BROWSER_FORK_FINGERPRINT_FINGERPRINT_RENDERER_SWITCHES_H_
