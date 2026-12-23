// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_FORK_PROFILE_DIALOG_PROFILE_DIALOG_DATA_H_
#define CHROME_BROWSER_FORK_PROFILE_DIALOG_PROFILE_DIALOG_DATA_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"

namespace profile_dialog {

struct TimeZoneChoice {
  std::string id;
  std::u16string name;
  std::u16string label;
  int offset_minutes = 0;
};

struct Place {
  const char* zone;
  const char* country;
  double latitude;
  double longitude;
};

// Uses ICU canonical LOCATION zones, translated to current IANA spellings.
// Offsets are standard (not seasonal), so labels and ordering stay stable.
std::vector<TimeZoneChoice> BuildTimeZoneChoices();
std::string CanonicalTimeZone(std::string_view id);
std::string SystemTimeZone();
base::span<const Place> ProfileDialogPlaces();

// Case-insensitive substring/token search, including compact offsets (+7) and
// IDs written with spaces instead of underscores. All tokens must match.
bool MatchesPickerSearch(std::u16string_view label, std::u16string_view query);
std::optional<size_t> FindPickerChoice(base::span<const TimeZoneChoice> choices,
                                       std::u16string_view text);

inline constexpr char kProxyGeolocationEndpoint[] = "https://ipinfo.io/json";
inline constexpr size_t kMaxProxyGeolocationBytes = 16 * 1024;

struct ProxyLocation {
  std::string country;
  std::string region;
  std::string city;
  std::string timezone;
  double latitude = 0;
  double longitude = 0;
};

// ipinfo.io documents country, region, city, timezone and comma-separated loc:
// https://ipinfo.io/developers/responses. Missing/malformed fields are errors.
std::optional<ProxyLocation> ParseProxyLocation(std::string_view json);
std::u16string DescribeProxyLocation(const ProxyLocation& location);

}  // namespace profile_dialog

#endif  // CHROME_BROWSER_FORK_PROFILE_DIALOG_PROFILE_DIALOG_DATA_H_
