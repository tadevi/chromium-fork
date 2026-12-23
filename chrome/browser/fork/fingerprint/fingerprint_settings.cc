// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/fork/fingerprint/fingerprint_settings.h"

#include <cmath>

#include "base/i18n/tag_converters.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/values.h"
#include "chrome/common/pref_names.h"
#include "components/language/core/browser/language_prefs.h"
#include "components/language/core/browser/pref_names.h"
#include "components/prefs/pref_service.h"
#include "url/gurl.h"

namespace fingerprint_settings {

const base::DictValue* GetEnabledSettings(const PrefService& prefs) {
  if (!prefs.FindPreference(prefs::kFingerprintSettings)) {
    return nullptr;
  }
  const auto& settings = prefs.GetDict(prefs::kFingerprintSettings);
  return settings.FindBool("enabled").value_or(false) ? &settings : nullptr;
}

bool CustomLocation::IsValid() const {
  return latitude >= -90 && latitude <= 90 && longitude >= -180 &&
         longitude <= 180 && std::isfinite(accuracy) && accuracy >= 0;
}

bool IsCustomLocationEnabled(const PrefService& prefs) {
  const auto* settings = GetEnabledSettings(prefs);
  const auto* mode = settings ? settings->FindString("location") : nullptr;
  return mode && *mode == "custom";
}

std::optional<CustomLocation> ReadCustomLocation(
    const base::DictValue& settings) {
  const auto latitude = settings.FindDouble("location_latitude");
  const auto longitude = settings.FindDouble("location_longitude");
  const auto accuracy = settings.FindDouble("location_accuracy");
  if (!latitude || !longitude || !accuracy) {
    return std::nullopt;
  }
  const CustomLocation location{*latitude, *longitude, *accuracy};
  return location.IsValid() ? std::make_optional(location) : std::nullopt;
}

std::optional<std::vector<net::HostPortPair>> ParseLocalPortExceptions(
    std::string_view text) {
  // Bound both parsing work and the size of the rules transferred to the
  // network service. Reject malformed input instead of broadening a rule.
  if (text.size() > 4096) {
    return std::nullopt;
  }
  std::vector<net::HostPortPair> exceptions;
  for (std::string_view token : base::SplitStringPiece(
           text, ",", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
    unsigned port;
    if (token.find(':') == std::string_view::npos) {
      if (!base::ContainsOnlyChars(token, "0123456789") ||
          !base::StringToUint(token, &port) || port == 0 || port > 65535) {
        return std::nullopt;
      }
      exceptions.emplace_back("", static_cast<uint16_t>(port));
      continue;
    }
    if (token.find_first_of("/?#@%\\* \t\r\n") != std::string_view::npos ||
        net::HostPortPair::FromString(token).port() == 0) {
      return std::nullopt;
    }
    const GURL url(base::StrCat({"http://", token}));
    if (!url.is_valid() || !url.has_host()) {
      return std::nullopt;
    }
    exceptions.push_back(net::HostPortPair::FromURL(url));
  }
  return exceptions;
}

std::optional<std::string> GetLanguageOverride(const PrefService& prefs) {
  const auto* settings = GetEnabledSettings(prefs);
  if (!settings) {
    return std::nullopt;
  }
  const auto* accept_languages =
      prefs.FindPreference(language::prefs::kAcceptLanguages);
  const auto* forced_languages =
      prefs.FindPreference(language::prefs::kForcedLanguages);
  // ForcedLanguages is merged into the native accept-languages preference by
  // LanguagePrefs; honor it even when accept_languages itself is not managed.
  if (accept_languages && accept_languages->IsUserModifiable() &&
      (!forced_languages || forced_languages->GetValue()->GetList().empty())) {
    if (const std::string* language = settings->FindString("language")) {
      if (auto tag = base::i18n::GetLanguageTagFromString(*language)) {
        return std::string(tag->tag_string());
      }
    }
  }
  return std::nullopt;
}

std::string GetAcceptLanguages(const PrefService& prefs, bool off_the_record) {
  if (auto language = GetLanguageOverride(prefs)) {
    return *language;
  }
  const std::string& native_languages =
      prefs.GetString(language::prefs::kAcceptLanguages);
  return language::GetLanguagesWithMaxCount(
      off_the_record ? language::GetIncognitoLanguageList(native_languages)
                     : native_languages);
}

bool IsDoNotTrackEnabled(const PrefService& prefs) {
  if (const auto* settings = GetEnabledSettings(prefs);
      settings &&
      prefs.FindPreference(prefs::kEnableDoNotTrack)->IsUserModifiable()) {
    if (auto dnt = settings->FindBool("dnt")) {
      return *dnt;
    }
  }
  return prefs.GetBoolean(prefs::kEnableDoNotTrack);
}

}  // namespace fingerprint_settings
