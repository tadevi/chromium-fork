// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license in LICENSE.
#ifndef CHROME_BROWSER_FORK_MOTION_IPC_MOTION_IPC_BOOTSTRAP_H_
#define CHROME_BROWSER_FORK_MOTION_IPC_MOTION_IPC_BOOTSTRAP_H_
#include <memory>
#include <string>
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/memory/raw_ptr.h"
#include "base/values.h"
#include "extensions/browser/api/messaging/native_message_host.h"
namespace motion_ipc {
inline constexpr char kBootstrapExtension[] = "emmgjlekdbfhnajipcikodbfgkgplbfe";
inline constexpr char kBootstrapHost[] = "com.motionscript.bootstrap";
class Bootstrap {
 public:
  Bootstrap(base::DictValue config, base::OnceCallback<void(std::string)> done);
  ~Bootstrap();
  std::unique_ptr<extensions::NativeMessageHost> Connect();
 private:
  class Host;
  void Complete(std::string outcome);
  base::DictValue config_;
  base::OnceCallback<void(std::string)> done_;
  raw_ptr<Host> host_ = nullptr;
  bool claimed_ = false;
  base::WeakPtrFactory<Bootstrap> weak_{this};
};
}  // namespace motion_ipc
#endif
