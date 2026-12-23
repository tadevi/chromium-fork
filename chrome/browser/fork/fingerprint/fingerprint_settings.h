// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_FORK_FINGERPRINT_FINGERPRINT_SETTINGS_H_
#define CHROME_BROWSER_FORK_FINGERPRINT_FINGERPRINT_SETTINGS_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/compiler_specific.h"
#include "net/base/host_port_pair.h"

class PrefService;

namespace base {
class DictValue;
}  // namespace base

namespace fingerprint_settings {

// Returns the stored settings only when protection is enabled.
const base::DictValue* GetEnabledSettings(
    const PrefService& prefs LIFETIME_BOUND);

struct CustomLocation {
  double latitude;
  double longitude;
  double accuracy;

  bool IsValid() const;
};

// A malformed custom location must not fall back to the device's location.
// Callers distinguish that case via IsCustomLocationEnabled().
bool IsCustomLocationEnabled(const PrefService& prefs);
std::optional<CustomLocation> ReadCustomLocation(
    const base::DictValue& settings);

// Parses comma-separated ports and host:port pairs (IPv6 in brackets).
// An empty host in the result matches any host at that port.
std::optional<std::vector<net::HostPortPair>> ParseLocalPortExceptions(
    std::string_view text);

// The validated language override, when set and not superseded by policy.
std::optional<std::string> GetLanguageOverride(const PrefService& prefs);

// Effective preferences shared by the renderer and browser request paths.
std::string GetAcceptLanguages(const PrefService& prefs, bool off_the_record);
bool IsDoNotTrackEnabled(const PrefService& prefs);

}  // namespace fingerprint_settings

#endif  // CHROME_BROWSER_FORK_FINGERPRINT_FINGERPRINT_SETTINGS_H_
