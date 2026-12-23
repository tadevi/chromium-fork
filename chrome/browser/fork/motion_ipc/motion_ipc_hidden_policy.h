// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license in LICENSE.
#ifndef CHROME_BROWSER_FORK_MOTION_IPC_MOTION_IPC_HIDDEN_POLICY_H_
#define CHROME_BROWSER_FORK_MOTION_IPC_MOTION_IPC_HIDDEN_POLICY_H_
#include "base/command_line.h"
#include "build/build_config.h"
#include "content/public/browser/javascript_dialog_manager.h"
namespace motion_ipc {
inline bool DenyHiddenUi() {
#if BUILDFLAG(IS_MAC)
  const auto& command = *base::CommandLine::ForCurrentProcess();
  return command.HasSwitch("motionscript-ipc") &&
         command.HasSwitch("motion-browser-view") &&
         command.HasSwitch("no-startup-window");
#else
  return false;
#endif
}
#if BUILDFLAG(IS_MAC)
content::JavaScriptDialogManager* HiddenDialogManager();
#else
inline content::JavaScriptDialogManager* HiddenDialogManager() { return nullptr; }
#endif
}  // namespace motion_ipc
#endif
