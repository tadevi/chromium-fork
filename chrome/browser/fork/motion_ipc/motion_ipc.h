// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license in LICENSE.
#ifndef CHROME_BROWSER_FORK_MOTION_IPC_MOTION_IPC_H_
#define CHROME_BROWSER_FORK_MOTION_IPC_MOTION_IPC_H_

namespace motion_ipc {
// Browser process only. Consume the launch secret before spawning children.
bool InitializeEarly();
void Start();
void Stop();
}  // namespace motion_ipc
#endif
