// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license in LICENSE.
#ifndef CHROME_BROWSER_FORK_MOTION_IPC_MOTION_IPC_EXTENSION_BUNDLE_H_
#define CHROME_BROWSER_FORK_MOTION_IPC_MOTION_IPC_EXTENSION_BUNDLE_H_
#include <optional>
#include <string>
#include "base/files/file_path.h"
#include "base/values.h"
namespace motion_ipc {
// The authenticated app binds a single trusted source, not a per-call installer.
struct ExtensionBundle {
  base::FilePath path;
  std::string version;
};
std::optional<ExtensionBundle> ParseExtensionBundle(const base::DictValue& binding);
// Blocking filesystem validation; run on a worker. Returns a fixed safe error,
// never source contents or secrets. Uses the actual manifest public-key ID.
std::string ValidateExtensionBundle(const ExtensionBundle& bundle);
bool NativeExtensionManifest(const base::DictValue& manifest,
                             const std::string& version);
}  // namespace motion_ipc
#endif
