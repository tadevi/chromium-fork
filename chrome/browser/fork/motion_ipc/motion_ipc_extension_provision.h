// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license in LICENSE.
#ifndef CHROME_BROWSER_FORK_MOTION_IPC_MOTION_IPC_EXTENSION_PROVISION_H_
#define CHROME_BROWSER_FORK_MOTION_IPC_MOTION_IPC_EXTENSION_PROVISION_H_
#include <string>
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "chrome/browser/fork/motion_ipc/motion_ipc_extension_bundle.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_registry_observer.h"
namespace extensions { class UnpackedInstaller; }
namespace motion_ipc {
// One authorized fixed-bundle lifecycle operation, owned by the IPC service.
class ExtensionProvision : public ProfileObserver,
                           public extensions::ExtensionRegistryObserver {
 public:
  using Done = base::OnceCallback<void(bool changed, std::string error)>;
  ExtensionProvision(Profile* profile, ExtensionBundle bundle, Done done);
  ~ExtensionProvision() override;
  void Start();
  bool active() const { return !done_.is_null(); }
 private:
  void Validated(std::string error);
  void Install();
  void Installed(const extensions::Extension* extension,
                 const base::FilePath& path, const std::u16string& error);
  void Reload();
  void CheckReady();
  void Finish(std::string error);
  void OnExtensionReady(content::BrowserContext*, const extensions::Extension*) override;
  void OnShutdown(extensions::ExtensionRegistry*) override;
  void OnProfileWillBeDestroyed(Profile*) override;
  base::WeakPtr<Profile> profile_;
  ExtensionBundle bundle_;
  Done done_;
  bool changed_ = false;
  bool lifecycle_started_ = false;
  bool awaiting_reload_ = false;
  scoped_refptr<extensions::UnpackedInstaller> installer_;
  base::ScopedObservation<Profile, ProfileObserver> profile_observation_{this};
  base::ScopedObservation<extensions::ExtensionRegistry,
      extensions::ExtensionRegistryObserver> registry_observation_{this};
  base::WeakPtrFactory<ExtensionProvision> weak_{this};
};
}  // namespace motion_ipc
#endif
