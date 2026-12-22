// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_STARTUP_MOTION_BROWSER_VIEW_SPIKE_H_
#define CHROME_BROWSER_UI_STARTUP_MOTION_BROWSER_VIEW_SPIKE_H_

#include "base/command_line.h"
#include "build/build_config.h"

namespace motion_browser_view_spike {

inline bool Enabled() {
#if BUILDFLAG(IS_MAC)
  const auto* command_line = base::CommandLine::ForCurrentProcess();
  return command_line->HasSwitch("motion-browser-view") &&
         command_line->HasSwitch("no-startup-window") &&
         command_line->HasSwitch("disable-profile-workspace") &&
         (command_line->HasSwitch("motionscript-ipc") ||
          command_line->HasSwitch("remote-debugging-pipe"));
#else
  return false;
#endif
}

}  // namespace motion_browser_view_spike

#endif  // CHROME_BROWSER_UI_STARTUP_MOTION_BROWSER_VIEW_SPIKE_H_
