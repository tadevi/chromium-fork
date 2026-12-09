// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_STARTUP_PROFILE_WORKSPACE_COLORS_H_
#define CHROME_BROWSER_UI_STARTUP_PROFILE_WORKSPACE_COLORS_H_

#include <array>
#include <string_view>

#include "chrome/browser/ui/color/chrome_color_id.h"
#include "ui/color/color_id.h"

namespace profile_workspace_spike {

// Empty means the workspace assigns a color based on group order.
inline constexpr char kWorkspaceColorPref[] = "profile.workspace_color";

struct WorkspaceColor {
  std::string_view key;
  std::u16string_view label;
  ui::ColorId accent;
};

inline constexpr auto kWorkspaceColors = std::to_array<WorkspaceColor>({
    {"blue", u"Blue", kColorTabGroupTabStripFrameActiveBlue},
    {"green", u"Green", kColorTabGroupTabStripFrameActiveGreen},
    {"purple", u"Purple", kColorTabGroupTabStripFrameActivePurple},
    {"orange", u"Orange", kColorTabGroupTabStripFrameActiveOrange},
    {"red", u"Red", kColorTabGroupTabStripFrameActiveRed},
    {"yellow", u"Yellow", kColorTabGroupTabStripFrameActiveYellow},
    {"pink", u"Pink", kColorTabGroupTabStripFrameActivePink},
    {"cyan", u"Cyan", kColorTabGroupTabStripFrameActiveCyan},
});

}  // namespace profile_workspace_spike

#endif  // CHROME_BROWSER_UI_STARTUP_PROFILE_WORKSPACE_COLORS_H_
