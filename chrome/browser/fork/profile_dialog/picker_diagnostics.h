// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_FORK_PROFILE_DIALOG_PICKER_DIAGNOSTICS_H_
#define CHROME_BROWSER_FORK_PROFILE_DIALOG_PICKER_DIAGNOSTICS_H_

#include <memory>

namespace content {
class WebContents;
}  // namespace content

namespace profile_dialog {

// Public ownership interface; observer implementation stays private.
class PickerDiagnostics {
 public:
  virtual ~PickerDiagnostics() = default;
};

// Own after WebContents so observation ends before WebContents is destroyed.
std::unique_ptr<PickerDiagnostics> CreatePickerDiagnostics(
    content::WebContents* contents);

}  // namespace profile_dialog

#endif  // CHROME_BROWSER_FORK_PROFILE_DIALOG_PICKER_DIAGNOSTICS_H_
