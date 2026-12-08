// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_STARTUP_FINGERPRINT_PROFILE_DIALOG_H_
#define CHROME_BROWSER_UI_STARTUP_FINGERPRINT_PROFILE_DIALOG_H_

#include <string>

#include "base/functional/callback.h"
#include "base/values.h"
#include "ui/gfx/native_ui_types.h"

namespace profile_workspace_spike {

struct ProfileDialogResult {
  std::u16string name;
  bool block_sensitive_permissions = false;
  // Value for prefs::kFingerprintSettings.
  base::DictValue fingerprint;
};

// Window-modal dialog with "General" and "Fingerprint" tabs. |accept| runs only
// when the user confirms.
void ShowProfileDialog(
    gfx::NativeWindow parent,
    bool is_new_profile,
    const std::u16string& name,
    const base::DictValue& fingerprint,
    base::OnceCallback<void(ProfileDialogResult)> accept);

}  // namespace profile_workspace_spike

#endif  // CHROME_BROWSER_UI_STARTUP_FINGERPRINT_PROFILE_DIALOG_H_
