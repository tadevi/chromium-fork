// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license in LICENSE.
#include "chrome/browser/fork/motion_ipc/motion_ipc_extension_provision.h"
#include "base/functional/bind.h"
#include "base/one_shot_event.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/extensions/extension_util.h"
#include "chrome/browser/fork/motion_ipc/motion_ipc_bootstrap.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/browser/extension_system.h"
#include "extensions/browser/unpacked_installer.h"
#include "extensions/common/extension.h"
#include "extensions/common/manifest.h"
#include "extensions/common/mojom/manifest.mojom.h"

namespace motion_ipc {
ExtensionProvision::ExtensionProvision(Profile* profile, ExtensionBundle bundle, Done done)
    : profile_(profile->GetWeakPtr()), bundle_(std::move(bundle)), done_(std::move(done)) {
  profile_observation_.Observe(profile);
  registry_observation_.Observe(extensions::ExtensionRegistry::Get(profile));
}
ExtensionProvision::~ExtensionProvision() = default;
void ExtensionProvision::Start() {
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(FROM_HERE,
      base::BindOnce(&ExtensionProvision::Finish, weak_.GetWeakPtr(),
                     "Bundled extension provisioning timed out"), base::Seconds(30));
  base::ThreadPool::PostTaskAndReplyWithResult(FROM_HERE,
      {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&ValidateExtensionBundle, bundle_),
      base::BindOnce(&ExtensionProvision::Validated, weak_.GetWeakPtr()));
}
void ExtensionProvision::Validated(std::string error) {
  if (!error.empty()) { Finish(error); return; }
  if (!profile_) { Finish("Profile closed during extension validation"); return; }
  auto* system = extensions::ExtensionSystem::Get(profile_.get());
  if (!system) { Finish("Profile extension system unavailable"); return; }
  if (system->is_ready()) Install();
  else system->ready().Post(FROM_HERE,
      base::BindOnce(&ExtensionProvision::Install, weak_.GetWeakPtr()));
}
void ExtensionProvision::Install() {
  if (!profile_) { Finish("Profile closed during extension provisioning"); return; }
  auto* prefs = profile_->GetPrefs();
  const auto* preference = prefs->FindPreference(prefs::kExtensionsUIDeveloperMode);
  if (!preference || (!preference->IsUserModifiable() && !preference->GetValue()->GetBool())) {
    Finish("Developer mode is unavailable or blocked by profile policy"); return;
  }
  changed_ = !prefs->GetBoolean(prefs::kExtensionsUIDeveloperMode);
  if (changed_) extensions::util::SetDeveloperModeForProfile(profile_.get(), true);
  auto* registry = extensions::ExtensionRegistry::Get(profile_.get());
  if (registry->blocked_extensions().Contains(kBootstrapExtension) ||
      registry->blocklisted_extensions().Contains(kBootstrapExtension)) {
    Finish("Native extension is blocked; provisioning cannot bypass that decision"); return;
  }
  const auto* existing = registry->GetInstalledExtension(kBootstrapExtension);
  if (existing && existing->location() != extensions::mojom::ManifestLocation::kUnpacked) {
    Finish("Fixed Native extension exists outside the normal unpacked lifecycle"); return;
  }
  if (existing && existing->version().CompareTo(base::Version(bundle_.version)) > 0) {
    Finish("Installed Native extension is newer than the bundled source"); return;
  }
  bool same = existing && existing->path() == bundle_.path &&
      NativeExtensionManifest(*existing->manifest()->value(), bundle_.version);
  if (same && registry->enabled_extensions().Contains(kBootstrapExtension)) {
    Reload(); return;
  }
  if (same && registry->disabled_extensions().Contains(kBootstrapExtension)) {
    changed_ = true;
    extensions::ExtensionRegistrar::Get(profile_.get())->EnableExtension(kBootstrapExtension);
    if (registry->disabled_extensions().Contains(kBootstrapExtension)) {
      Finish("Native extension remains disabled by policy or incompatible permissions"); return;
    }
    Reload(); return;
  }
  // Missing, terminated, older or relocated trusted unpacked install. Standard
  // UnpackedInstaller performs policy/requirements checks and preserves storage.
  changed_ = true;
  installer_ = extensions::UnpackedInstaller::Create(profile_.get());
  installer_->set_be_noisy_on_failure(false);
  installer_->set_completion_callback(base::BindOnce(
      &ExtensionProvision::Installed, weak_.GetWeakPtr()));
  installer_->Load(bundle_.path);
}
void ExtensionProvision::Installed(const extensions::Extension* extension,
    const base::FilePath& path, const std::u16string& error) {
  if (!profile_ || !extension || !error.empty() || path != bundle_.path ||
      extension->id() != kBootstrapExtension || extension->path() != bundle_.path ||
      extension->location() != extensions::mojom::ManifestLocation::kUnpacked ||
      !NativeExtensionManifest(*extension->manifest()->value(), bundle_.version)) {
    Finish("Bundled Native extension installation failed policy, compatibility or result validation");
    return;
  }
  auto* registry = extensions::ExtensionRegistry::Get(profile_.get());
  if (!registry->enabled_extensions().Contains(kBootstrapExtension)) {
    extensions::ExtensionRegistrar::Get(profile_.get())->EnableExtension(kBootstrapExtension);
    if (!active()) return;  // Registry readiness can complete synchronously.
  }
  Reload();
}
void ExtensionProvision::Reload() {
  if (!active() || !profile_) return;
  // Manifest equality is not worker-code identity: an unpacked install can have
  // a persisted MV3 registration from the previous bundle. The ordinary reload
  // lifecycle unloads only this fixed extension, unregisters its worker, then
  // reloads source with the normal policy/permission/storage checks intact.
  changed_ = true;
  lifecycle_started_ = true;
  awaiting_reload_ = true;
  extensions::ExtensionRegistrar::Get(profile_.get())->ReloadExtensionWithQuietFailure(kBootstrapExtension);
}
void ExtensionProvision::CheckReady() {
  if (!active() || !profile_ || !lifecycle_started_ || awaiting_reload_) return;
  auto* registry = extensions::ExtensionRegistry::Get(profile_.get());
  const auto* extension = registry->enabled_extensions().GetByID(kBootstrapExtension);
  if (!extension || extension->path() != bundle_.path ||
      extension->location() != extensions::mojom::ManifestLocation::kUnpacked ||
      !NativeExtensionManifest(*extension->manifest()->value(), bundle_.version)) {
    Finish("Native extension did not become enabled with the expected bundle contract"); return;
  }
  if (registry->ready_extensions().Contains(kBootstrapExtension)) Finish({});
}
void ExtensionProvision::OnExtensionReady(content::BrowserContext*, const extensions::Extension* extension) {
  if (extension->id() != kBootstrapExtension || !lifecycle_started_) return;
  awaiting_reload_ = false;
  CheckReady();
}
void ExtensionProvision::OnShutdown(extensions::ExtensionRegistry*) {
  registry_observation_.Reset();
  Finish("Profile extension service shut down during provisioning");
}
void ExtensionProvision::OnProfileWillBeDestroyed(Profile*) {
  profile_observation_.Reset();
  profile_.reset();
  Finish("Profile closed during extension provisioning");
}
void ExtensionProvision::Finish(std::string error) {
  if (!active()) return;
  weak_.InvalidateWeakPtrs();
  profile_observation_.Reset();
  registry_observation_.Reset();
  // No extension storage/proxy preferences, compatibility checks, install
  // location privilege, file access or incognito permissions are overridden.
  std::move(done_).Run(changed_, std::move(error));
}
}  // namespace motion_ipc
