// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/fork/profile_dialog/profile_dialog_data.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <set>
#include <tuple>

#include "base/json/json_reader.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "third_party/icu/source/common/unicode/locid.h"
#include "third_party/icu/source/common/unicode/strenum.h"
#include "third_party/icu/source/i18n/unicode/timezone.h"
#include "third_party/icu/source/i18n/unicode/tznames.h"

namespace profile_dialog {
namespace {

constexpr Place kPlaces[] = {
#include "chrome/browser/fork/profile_dialog/profile_dialog_places.inc"
};

std::u16string ToUTF16(const icu::UnicodeString& text) {
  return std::u16string(text.getBuffer(), text.length());
}

std::u16string NormalizeSearch(std::u16string_view text) {
  auto result = base::ToLowerASCII(text);
  std::ranges::replace(result, u'_', u' ');
  // UTC+07:00 and the frequently typed +7 must find the same entry.
  for (size_t i = 0; i + 2 < result.size(); ++i) {
    if ((result[i] == u'+' || result[i] == u'-') && result[i + 1] == u'0' &&
        base::IsAsciiDigit(result[i + 2])) {
      result.erase(i + 1, 1);
    }
  }
  return result;
}

bool ValidReplyText(const std::string* text, bool allow_empty = false) {
  return text && (allow_empty || !text->empty()) && text->size() <= 256 &&
         base::IsStringUTF8(*text) &&
         std::ranges::none_of(
             *text, [](unsigned char c) { return c < 0x20 || c == 0x7f; });
}

}  // namespace

std::string CanonicalTimeZone(std::string_view id) {
  if (id.empty()) {
    return {};
  }
  UErrorCode status = U_ZERO_ERROR;
  icu::UnicodeString canonical;
  UBool system_id = false;
  icu::TimeZone::getCanonicalID(icu::UnicodeString::fromUTF8(id), canonical,
                                system_id, status);
  if (U_FAILURE(status) || !system_id) {
    return {};
  }
  // CLDR's canonical spellings can be legacy IANA links (Asia/Saigon,
  // Asia/Calcutta, Europe/Kiev). Store and display the current IANA spelling.
  icu::UnicodeString iana;
  icu::TimeZone::getIanaID(canonical, iana, status);
  std::string result;
  if (U_SUCCESS(status)) {
    iana.toUTF8String(result);
  }
  return result;
}

std::vector<TimeZoneChoice> BuildTimeZoneChoices() {
  UErrorCode status = U_ZERO_ERROR;
  std::unique_ptr<icu::StringEnumeration> ids(
      icu::TimeZone::createTimeZoneIDEnumeration(
          UCAL_ZONE_TYPE_CANONICAL_LOCATION, nullptr, nullptr, status));
  std::unique_ptr<icu::TimeZoneNames> names(
      icu::TimeZoneNames::createInstance(icu::Locale::getEnglish(), status));
  std::vector<TimeZoneChoice> choices;
  std::set<std::string> seen;
  if (!ids || !names || U_FAILURE(status)) {
    return {{"", u"System (default)", u"System (default)", 0}};
  }
  while (const char* id = ids->next(nullptr, status)) {
    auto canonical = CanonicalTimeZone(id);
    if (canonical.empty() || canonical.starts_with("Etc/") ||
        canonical.find('/') == std::string::npos ||
        !seen.insert(canonical).second) {
      continue;
    }
    const auto unicode_id = icu::UnicodeString::fromUTF8(canonical);
    char country[4] = {};
    UErrorCode region_status = U_ZERO_ERROR;
    icu::TimeZone::getRegion(unicode_id, country, sizeof(country),
                             region_status);
    if (U_FAILURE(region_status) || std::string_view(country) == "001") {
      continue;
    }
    icu::UnicodeString city;
    names->getExemplarLocationName(unicode_id, city);
    if (city.isEmpty()) {
      city = icu::UnicodeString::fromUTF8(
          canonical.substr(canonical.rfind('/') + 1));
      city.findAndReplace(u"_", u" ");
    }
    icu::UnicodeString country_name;
    icu::Locale("", country)
        .getDisplayCountry(icu::Locale::getEnglish(), country_name);
    std::unique_ptr<icu::TimeZone> zone(
        icu::TimeZone::createTimeZone(unicode_id));
    const int minutes = zone->getRawOffset() / 60000;
    auto name = ToUTF16(city) + u", " + ToUTF16(country_name);
    const auto offset =
        base::StringPrintf("(UTC%c%02d:%02d) ", minutes < 0 ? '-' : '+',
                           std::abs(minutes) / 60, std::abs(minutes) % 60);
    auto label = base::UTF8ToUTF16(offset) + name + u"  [" +
                 base::UTF8ToUTF16(canonical) + u"]";
    choices.push_back(
        {std::move(canonical), std::move(name), std::move(label), minutes});
  }
  std::ranges::sort(choices, [](const auto& a, const auto& b) {
    return std::tie(a.offset_minutes, a.name, a.id) <
           std::tie(b.offset_minutes, b.name, b.id);
  });
  choices.insert(choices.begin(),
                 {"", u"System (default)", u"System (default)", 0});
  return choices;
}

std::string SystemTimeZone() {
  icu::UnicodeString id;
  std::unique_ptr<icu::TimeZone> zone(icu::TimeZone::createDefault());
  std::string result;
  zone->getID(id).toUTF8String(result);
  return CanonicalTimeZone(result);
}

base::span<const Place> ProfileDialogPlaces() {
  return kPlaces;
}

bool MatchesPickerSearch(std::u16string_view label, std::u16string_view query) {
  const auto normalized = NormalizeSearch(label);
  const auto normalized_query = NormalizeSearch(query);
  for (const auto token :
       base::SplitStringPiece(normalized_query, u" \t", base::TRIM_WHITESPACE,
                              base::SPLIT_WANT_NONEMPTY)) {
    if (normalized.find(token) == std::u16string::npos) {
      return false;
    }
  }
  return true;
}

std::optional<size_t> FindPickerChoice(base::span<const TimeZoneChoice> choices,
                                       std::u16string_view text) {
  for (size_t i = 0; i < choices.size(); ++i) {
    if (choices[i].label == text) {
      return i;
    }
  }
  return std::nullopt;
}

std::optional<ProxyLocation> ParseProxyLocation(std::string_view json) {
  if (json.size() > kMaxProxyGeolocationBytes) {
    return std::nullopt;
  }
  auto reply = base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!reply || reply->contains("error") ||
      reply->FindBool("bogon").value_or(false)) {
    return std::nullopt;
  }
  const auto* country = reply->FindString("country");
  const auto* region = reply->FindString("region");
  const auto* city = reply->FindString("city");
  const auto* timezone = reply->FindString("timezone");
  const auto* loc = reply->FindString("loc");
  if (!ValidReplyText(country) || country->size() != 2 ||
      !std::ranges::all_of(*country, base::IsAsciiAlpha<char>) ||
      !ValidReplyText(region, true) || !ValidReplyText(city, true) ||
      !ValidReplyText(timezone) || !loc || loc->size() > 80) {
    return std::nullopt;
  }
  const auto coordinates = base::SplitStringPiece(
      *loc, ",", base::TRIM_WHITESPACE, base::SPLIT_WANT_ALL);
  ProxyLocation result{*country, *region, *city, CanonicalTimeZone(*timezone)};
  if (coordinates.size() != 2 || result.timezone.empty() ||
      result.timezone.starts_with("Etc/") ||
      !base::StringToDouble(coordinates[0], &result.latitude) ||
      !base::StringToDouble(coordinates[1], &result.longitude) ||
      !std::isfinite(result.latitude) || !std::isfinite(result.longitude) ||
      std::abs(result.latitude) > 90 || std::abs(result.longitude) > 180) {
    return std::nullopt;
  }
  return result;
}

std::u16string DescribeProxyLocation(const ProxyLocation& location) {
  return base::UTF8ToUTF16(location.city + ", " + location.region + ", " +
                           location.country + "\n" + location.timezone) +
         u"\nLatitude: " + base::NumberToString16(location.latitude) +
         u"   Longitude: " + base::NumberToString16(location.longitude) +
         u"\nApproximate IP location, not device GPS. Apply sets Custom "
         u"location "
         u"and timezone (accuracy: 50000 m). Save to keep changes.";
}

}  // namespace profile_dialog
