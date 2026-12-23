// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_CONTENT_SETTINGS_CORE_BROWSER_FORK_FINGERPRINT_GEOLOCATION_H_
#define COMPONENTS_CONTENT_SETTINGS_CORE_BROWSER_FORK_FINGERPRINT_GEOLOCATION_H_

#include "base/values.h"
#include "components/content_settings/core/common/content_settings_types.h"

namespace content_settings {

// The embedder may register this dictionary (Chrome does). It is not a
// default content setting pref and must never be written by DefaultProvider.
inline constexpr char kFingerprintSettingsPref[] = "privacy.fingerprint";

// Returns the geolocation default that the fingerprint settings impose, in
// the form DefaultProvider stores defaults, or a none value if they impose
// none. Site exceptions and policy are resolved before this default.
base::Value ComputeFingerprintGeolocationDefault(
    const base::Value::Dict& fingerprint_settings);

// Returns `overlay` if it applies to `content_type`, otherwise nullptr.
const base::Value* GetFingerprintGeolocationOverride(
    const base::Value& overlay,
    ContentSettingsType content_type);

}  // namespace content_settings

#endif  // COMPONENTS_CONTENT_SETTINGS_CORE_BROWSER_FORK_FINGERPRINT_GEOLOCATION_H_
