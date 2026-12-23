// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_FORK_PROFILE_DIALOG_FINGERPRINT_PROFILE_DIALOG_H_
#define CHROME_BROWSER_FORK_PROFILE_DIALOG_FINGERPRINT_PROFILE_DIALOG_H_

#include "ui/gfx/native_ui_types.h"

class Profile;

namespace profile_dialog {

// Edits the name, proxy and fingerprint settings of `profile`.
void ShowEditFingerprintProfileDialog(gfx::NativeWindow parent,
                                      Profile& profile);
// Creates a profile whose proxy and fingerprint settings apply from its first
// network request, then opens a window for it. A null `parent` opens a
// centered, non-modal dialog.
void ShowNewFingerprintProfileDialog(gfx::NativeWindow parent);

}  // namespace profile_dialog

#endif  // CHROME_BROWSER_FORK_PROFILE_DIALOG_FINGERPRINT_PROFILE_DIALOG_H_
