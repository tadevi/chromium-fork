// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_STARTUP_PROFILE_WORKSPACE_SPIKE_H_
#define CHROME_BROWSER_UI_STARTUP_PROFILE_WORKSPACE_SPIKE_H_

class Profile;

namespace profile_workspace_spike {

inline constexpr char kSwitch[] = "profile-workspace-spike";
inline constexpr char kInitializedPref[] = "profile.workspace_initialized";

// Opens the saved profiles in a single macOS workspace. Seeds a second profile
// on the first launch if needed. The caller must require an explicit user-data
// directory.
bool Start(Profile* first_profile);

}  // namespace profile_workspace_spike

#endif  // CHROME_BROWSER_UI_STARTUP_PROFILE_WORKSPACE_SPIKE_H_
