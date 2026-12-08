// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_STARTUP_PROFILE_WORKSPACE_SPIKE_H_
#define CHROME_BROWSER_UI_STARTUP_PROFILE_WORKSPACE_SPIKE_H_

class Profile;

namespace profile_workspace_spike {

inline constexpr char kSwitch[] = "profile-workspace-spike";

// Creates a disposable two-profile workspace for the macOS UI experiment.
// The caller must require an explicit user-data directory.
bool Start(Profile* first_profile);

}  // namespace profile_workspace_spike

#endif  // CHROME_BROWSER_UI_STARTUP_PROFILE_WORKSPACE_SPIKE_H_
