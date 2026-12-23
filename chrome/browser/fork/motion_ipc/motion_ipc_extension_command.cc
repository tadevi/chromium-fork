// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license in LICENSE.
#include "chrome/browser/fork/motion_ipc/motion_ipc_service.h"
#include "base/functional/bind.h"
#include "chrome/browser/fork/motion_ipc/motion_ipc_bootstrap.h"
#include "chrome/browser/fork/motion_ipc/motion_ipc_extension_provision.h"
namespace motion_ipc {
void Service::ProvisionCommand(int id, const base::DictValue& p) {
  const auto* directory = p.FindString("profileDirectory");
  auto* profile = FindProfile(p);
  if (p.size() != 1 || !profile || !directory || !extension_bundle_) {
    Error(id, "Provisioning requires an opened authorized profile and authenticated fixed bundle",
          "invalid-bundle"); return;
  }
  auto it = provisions_.find(*directory);
  if (it != provisions_.end() && it->second->active()) {
    Error(id, "Native extension provisioning is already active for this profile", "busy"); return;
  }
  auto version = extension_bundle_->version;
  auto done = base::BindOnce([](base::WeakPtr<Service> self, int id,
      std::string version, bool changed, std::string error) {
    if (!self) return;
    if (!error.empty()) {
      self->Error(id, std::move(error), "extension-provision-failed"); return;
    }
    self->Reply(id, base::DictValue().Set("extensionId", kBootstrapExtension)
        .Set("version", version).Set("changed", changed).Set("developerMode", true));
  }, weak_.GetWeakPtr(), id, version);
  auto provision = std::make_unique<ExtensionProvision>(profile, *extension_bundle_, std::move(done));
  auto* started = provision.get();
  provisions_[*directory] = std::move(provision);
  started->Start();
}
}  // namespace motion_ipc
