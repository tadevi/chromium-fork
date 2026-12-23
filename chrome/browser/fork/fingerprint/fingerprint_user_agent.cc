// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/fork/fingerprint/fingerprint_user_agent.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/strings/string_util.h"
#include "base/values.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/fork/browser_context_user_agent.h"

namespace fingerprint_settings {

namespace {

class FingerprintUserAgent {
 public:
  explicit FingerprintUserAgent(
      base::RepeatingCallback<const PrefService*()> get_prefs)
      : get_prefs_(std::move(get_prefs)) {}

  std::optional<std::string> Get();

 private:
  const base::RepeatingCallback<const PrefService*()> get_prefs_;
  bool initialized_ = false;
  std::optional<std::string> user_agent_;
};

std::optional<std::string> FingerprintUserAgent::Get() {
  if (initialized_) {
    return user_agent_;
  }
  const PrefService* prefs = get_prefs_.Run();
  if (!prefs ||
      prefs->GetInitializationStatus() ==
          PrefService::INITIALIZATION_STATUS_WAITING ||
      !prefs->FindPreference(prefs::kFingerprintSettings)) {
    return std::nullopt;
  }
  initialized_ = true;
  const base::DictValue& settings = prefs->GetDict(prefs::kFingerprintSettings);
  if (!settings.FindBool("enabled").value_or(false)) {
    return std::nullopt;
  }
  const std::string* configured = settings.FindString("user_agent");
  if (!configured) {
    return std::nullopt;
  }
  const std::string_view user_agent =
      base::TrimWhitespaceASCII(*configured, base::TRIM_ALL);
  if (user_agent.empty() || user_agent.size() > 512 ||
      !std::ranges::all_of(user_agent,
                           [](char c) { return c >= ' ' && c <= '~'; })) {
    return std::nullopt;
  }
  user_agent_.emplace(user_agent);
  return user_agent_;
}

}  // namespace

void InstallUserAgentOverride(
    content::BrowserContext* browser_context,
    base::RepeatingCallback<const PrefService*()> get_prefs) {
  content::SetBrowserContextUserAgentOverrideProvider(
      browser_context,
      base::BindRepeating(&FingerprintUserAgent::Get,
                          base::Owned(std::make_unique<FingerprintUserAgent>(
                              std::move(get_prefs)))));
}

}  // namespace fingerprint_settings
