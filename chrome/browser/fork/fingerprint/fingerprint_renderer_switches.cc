// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/fork/fingerprint/fingerprint_renderer_switches.h"

#include <optional>
#include <string>
#include <utility>

#include "base/command_line.h"
#include "base/rand_util.h"
#include "base/strings/string_number_conversions.h"
#include "base/values.h"
#include "chrome/common/pref_names.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/fork/browser_context_user_agent.h"

namespace fingerprint_settings {

void RegisterProfilePrefs(user_prefs::PrefRegistrySyncable* registry) {
  registry->RegisterStringPref(prefs::kFingerprintSeed, std::string());
  registry->RegisterDictionaryPref(prefs::kFingerprintSettings);
}

void AppendRendererSwitches(const base::CommandLine& browser_command_line,
                            content::BrowserContext* browser_context,
                            PrefService& prefs,
                            base::CommandLine* command_line) {
  if (content::GetBrowserContextUserAgentOverride(browser_context)) {
    command_line->AppendSwitch("fingerprint-custom-user-agent");
  }
  const base::DictValue& settings = prefs.GetDict(prefs::kFingerprintSettings);
  const std::optional<bool> enabled = settings.FindBool("enabled");
  if (!enabled.value_or(
          browser_command_line.HasSwitch("fingerprint-protection"))) {
    return;
  }
  std::string seed = prefs.GetString(prefs::kFingerprintSeed);
  if (seed.empty()) {
    seed = base::NumberToString(base::RandUint64());
    prefs.SetString(prefs::kFingerprintSeed, seed);
  }
  command_line->AppendSwitchASCII("fingerprint-seed", seed);

  if (!enabled) {
    for (const char* name : {"fingerprint-off", "fingerprint-webgl-vendor",
                             "fingerprint-webgl-renderer",
                             "fingerprint-block-webgpu"}) {
      if (browser_command_line.HasSwitch(name)) {
        command_line->AppendSwitchASCII(
            name, browser_command_line.GetSwitchValueASCII(name));
      }
    }
    return;
  }
  const auto append_string = [&](const char* key, const char* name) {
    if (const std::string* value = settings.FindString(key);
        value && !value->empty()) {
      command_line->AppendSwitchUTF8(name, *value);
    }
  };
  append_string("off", "fingerprint-off");
  append_string("vendor", "fingerprint-webgl-vendor");
  append_string("renderer", "fingerprint-webgl-renderer");
  append_string("timezone", "fingerprint-timezone");
  const int screen_width = settings.FindInt("screen_width").value_or(0);
  const int screen_height = settings.FindInt("screen_height").value_or(0);
  if (screen_width > 0 && screen_width <= 32768 && screen_height > 0 &&
      screen_height <= 32768) {
    command_line->AppendSwitchASCII("fingerprint-screen-width",
                                    base::NumberToString(screen_width));
    command_line->AppendSwitchASCII("fingerprint-screen-height",
                                    base::NumberToString(screen_height));
  }
  if (settings.FindBool("block_webgpu").value_or(false)) {
    command_line->AppendSwitch("fingerprint-block-webgpu");
  }
  if (settings.FindBool("limit_media_devices").value_or(false)) {
    command_line->AppendSwitch("fingerprint-limit-media-devices");
  }
  for (const auto& [key, name] :
       {std::pair{"cores", "fingerprint-cores"},
        std::pair{"memory", "fingerprint-memory"}}) {
    if (const int value = settings.FindInt(key).value_or(0); value > 0) {
      command_line->AppendSwitchASCII(name, base::NumberToString(value));
    }
  }
}

}  // namespace fingerprint_settings
