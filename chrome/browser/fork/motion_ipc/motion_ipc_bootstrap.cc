// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license in LICENSE.
#include "chrome/browser/fork/motion_ipc/motion_ipc_bootstrap.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/strings/escape.h"
#include "base/task/single_thread_task_runner.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/fork/motion_ipc/motion_ipc_service.h"
#include "chrome/browser/fork/motion_ipc/motion_ipc_bootstrap_config.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/common/extension.h"
#include "url/gurl.h"
#include "ui/base/base_window.h"

namespace motion_ipc {
class Bootstrap::Host : public extensions::NativeMessageHost {
 public:
  Host(base::WeakPtr<Bootstrap> owner, base::DictValue config)
      : owner_(owner), config_(std::move(config)),
        runner_(base::SingleThreadTaskRunner::GetCurrentDefault()) {}
  ~Host() override { if (owner_) owner_->host_ = nullptr; }
  void Start(Client* client) override {
    client_ = client;
    if (!owner_) { Close(); return; }
    auto message = base::WriteJson(config_);
    config_.clear();
    if (!message) { Close(); return; }
    client_->PostMessageFromNativeHost(*message);
  }
  void OnMessage(const std::string& message) override {
    if (!owner_ || message.size() > 1024) { Close(); return; }
    auto value = base::JSONReader::Read(message, base::JSON_PARSE_RFC);
    if (!value || !value->is_dict()) { Close(); return; }
    const auto& p = value->GetDict();
    if (p.FindBool("ready") == false) {
      const auto error = BootstrapFailure(p);
      if (error) owner_->Complete(*error);
      else Close();
      return;
    }
    if (!p.FindBool("ready").value_or(false)) { Close(); return; }
    const auto* outcome = p.FindString("outcome");
    if (p.FindBool("outcome").value_or(false)) owner_->Complete("ready");
    else if (outcome && (*outcome == "login-ready" || *outcome == "login-blocked"))
      owner_->Complete(*outcome);
    else Close();
  }
  scoped_refptr<base::SingleThreadTaskRunner> task_runner() const override { return runner_; }
  void Close() {
    if (owner_) owner_->host_ = nullptr;
    owner_.reset();
    config_.clear();
    auto* client = client_.get();
    client_ = nullptr;
    // CloseChannel may synchronously destroy this host. Do not touch members
    // after handing control back to the messaging service.
    if (client) client->CloseChannel("MotionScript bootstrap closed");
  }
 private:
  base::WeakPtr<Bootstrap> owner_;
  base::DictValue config_;
  raw_ptr<Client> client_ = nullptr;
  scoped_refptr<base::SingleThreadTaskRunner> runner_;
};
Bootstrap::Bootstrap(base::DictValue config, base::OnceCallback<void(std::string)> done)
    : config_(std::move(config)), done_(std::move(done)) {
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(FROM_HERE,
      base::BindOnce(&Bootstrap::Complete, weak_.GetWeakPtr(), "timeout"), base::Seconds(15));
}
Bootstrap::~Bootstrap() {
  auto* host = host_.get();
  host_ = nullptr;
  weak_.InvalidateWeakPtrs();
  if (host) host->Close();
}
void Bootstrap::Complete(std::string outcome) {
  config_.clear();
  if (done_) std::move(done_).Run(std::move(outcome));
}
std::unique_ptr<extensions::NativeMessageHost> Bootstrap::Connect() {
  if (claimed_ || !done_) return nullptr;
  claimed_ = true;
  auto host = std::make_unique<Host>(weak_.GetWeakPtr(), std::move(config_));
  host_ = host.get();
  return host;
}
std::unique_ptr<extensions::NativeMessageHost> Service::ConnectBootstrap(
    Profile* profile, const std::string& extension) {
  if (!authenticated_ || extension != kBootstrapExtension) return nullptr;
  auto it = bootstraps_.find(profile);
  return it == bootstraps_.end() ? nullptr : it->second->Connect();
}
std::unique_ptr<extensions::NativeMessageHost> CreateBootstrapHost(
    Profile* profile, const std::string& extension) {
  auto* service = CurrentService();
  return service ? service->ConnectBootstrap(profile, extension) : nullptr;
}
void Service::BootstrapCommand(int id, const base::DictValue& p) {
  auto* profile = FindProfile(p);
  const auto* extension = p.FindString("extensionId");
  const auto* mode = p.FindString("mode");
  const auto* directory = p.FindString("profileDirectory");
  auto config = BootstrapConfig(p);
  if (!profile || !extension || *extension != kBootstrapExtension || !config) {
    Error(id, "Invalid scoped bootstrap or loopback capability", "unauthorized"); return;
  }
  const auto* installed = extensions::ExtensionRegistry::Get(profile)
      ->enabled_extensions().GetByID(*extension);
  BrowserWindowInterface* owner = nullptr;
  for (auto* browser : GetAllBrowserWindowInterfaces())
    if (browser->GetProfile() == profile) { owner = browser; break; }
  if (!owner) {
    BrowserWindowCreateParams params(*profile, false);
    params.omit_from_session_restore = true;
    params.should_trigger_session_restore = false;
    owner = CreateBrowserWindow(std::move(params));
  }
  if (!installed) {
    if (*mode != "login") { Error(id, "Native extension missing", "extension-required"); return; }
    chrome::AddTabAt(owner, GURL("chrome://extensions"), -1, true);
    owner->GetWindow()->Show();
    owner->GetWindow()->Activate();
    Reply(id, base::DictValue().Set("outcome", "setup-required")); return;
  }
  if (bootstraps_.contains(profile)) bootstraps_.erase(profile);
  bootstraps_[profile] = std::make_unique<Bootstrap>(std::move(*config),
      base::BindOnce([](base::WeakPtr<Service> self, int id, std::string outcome) {
        if (!self) return;
        if (BootstrapFailure(outcome)) self->Error(id, "Native worker bootstrap failed", outcome);
        else if (outcome == "timeout") self->Error(id, "Extension bootstrap timed out", "timeout");
        else if (outcome == "ready") self->Reply(id, base::DictValue().Set("outcome", true));
        else self->Reply(id, base::DictValue().Set("outcome", outcome));
      }, weak_.GetWeakPtr(), id));
  std::string path = "tools/probe.html";
  if (*mode == "login") path += "?login";
  else path += "#" + base::EscapeQueryParamValue(*directory, false);
  auto* contents = chrome::AddAndReturnTabAt(owner, installed->GetResourceURL(path),
      -1, true, std::nullopt, false, NavigateParams::WindowAction::kNoAction);
  if (!contents) {
    bootstraps_.erase(profile); Error(id, "Could not create extension bootstrap tab"); return;
  }
  OwnTab(contents);
  if (*mode == "login") {
    owner->GetWindow()->Show();
    owner->GetWindow()->Activate();
  }
}
}  // namespace motion_ipc
