// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/content_settings/core/browser/fork/fingerprint_geolocation.h"

#include <string>

#include "components/content_settings/core/browser/permission_settings_info.h"
#include "components/content_settings/core/browser/permission_settings_registry.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_utils.h"

namespace content_settings {

base::Value ComputeFingerprintGeolocationDefault(
    const base::Value::Dict& settings) {
  const std::string* location = settings.FindBool("enabled").value_or(false)
                                    ? settings.FindString("location")
                                    : nullptr;
  ContentSetting setting = CONTENT_SETTING_DEFAULT;
  if (location) {
    if (*location == "ask") {
      setting = CONTENT_SETTING_ASK;
    } else if (*location == "allow") {
      setting = CONTENT_SETTING_ALLOW;
    } else if (*location == "block") {
      setting = CONTENT_SETTING_BLOCK;
    }
  }

  const ContentSettingsType type = GeolocationContentSettingsType();
  base::Value value;
  if (setting != CONTENT_SETTING_DEFAULT) {
    if (type == ContentSettingsType::GEOLOCATION_WITH_OPTIONS) {
      const auto option = ToPermissionOption(setting);
      value = PermissionSettingsRegistry::GetInstance()
                  ->Get(type)
                  ->delegate()
                  .ToValue(GeolocationSetting{option, option});
    } else {
      value = ContentSettingToValue(setting);
    }
  }
  return value;
}

const base::Value* GetFingerprintGeolocationOverride(
    const base::Value& overlay,
    ContentSettingsType content_type) {
  if (!overlay.is_none() && content_type == GeolocationContentSettingsType()) {
    return &overlay;
  }
  return nullptr;
}

}  // namespace content_settings
