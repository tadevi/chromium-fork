// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PRIVACY_FINGERPRINT_SETTINGS_H_
#define CHROME_BROWSER_PRIVACY_FINGERPRINT_SETTINGS_H_

#include <optional>
#include <string>

#include "base/compiler_specific.h"

class PrefService;

namespace base {
class DictValue;
}  // namespace base

namespace fingerprint_settings {

// Returns the stored settings only when protection is enabled.
const base::DictValue* GetEnabledSettings(
    const PrefService& prefs LIFETIME_BOUND);

// The validated language override, when set and not superseded by policy.
std::optional<std::string> GetLanguageOverride(const PrefService& prefs);

// Effective preferences shared by the renderer and browser request paths.
std::string GetAcceptLanguages(const PrefService& prefs, bool off_the_record);
bool IsDoNotTrackEnabled(const PrefService& prefs);

}  // namespace fingerprint_settings

#endif  // CHROME_BROWSER_PRIVACY_FINGERPRINT_SETTINGS_H_
