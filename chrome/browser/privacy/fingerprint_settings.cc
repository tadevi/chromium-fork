// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/privacy/fingerprint_settings.h"

#include "base/i18n/tag_converters.h"
#include "base/values.h"
#include "chrome/common/pref_names.h"
#include "components/language/core/browser/language_prefs.h"
#include "components/language/core/browser/pref_names.h"
#include "components/prefs/pref_service.h"

namespace fingerprint_settings {

const base::DictValue* GetEnabledSettings(const PrefService& prefs) {
  if (!prefs.FindPreference(prefs::kFingerprintSettings)) {
    return nullptr;
  }
  const auto& settings = prefs.GetDict(prefs::kFingerprintSettings);
  return settings.FindBool("enabled").value_or(false) ? &settings : nullptr;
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
