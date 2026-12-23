// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license in LICENSE.
#include "chrome/browser/fork/motion_ipc/motion_ipc_service.h"
#include <fcntl.h>
#include <unistd.h>
#include <cstdlib>
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/no_destructor.h"
#include "chrome/browser/lifetime/application_lifetime.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/fork/motion_ipc/motion_ipc.h"
#include "chrome/browser/fork/motion_ipc/motion_ipc_bootstrap.h"
#include "chrome/browser/fork/motion_ipc/motion_ipc_capture.h"
#include "chrome/browser/fork/motion_ipc/motion_ipc_input.h"
#include "chrome/browser/fork/motion_ipc/motion_ipc_transport.h"
#include "chrome/browser/fork/motion_ipc/motion_ipc_extension_provision.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"

namespace motion_ipc {
namespace {
std::string& LaunchToken() {
  static base::NoDestructor<std::string> token;
  return *token;
}
Service* service = nullptr;
int command_fd = -1;
int response_fd = -1;
}
bool InitializeEarly() {
  const auto& command = *base::CommandLine::ForCurrentProcess();
  const char* secret = getenv("MOTIONSCRIPT_IPC_TOKEN");
  if (command.HasSwitch("type") || !command.HasSwitch("motionscript-ipc")) {
    unsetenv("MOTIONSCRIPT_IPC_TOKEN");
    return true;
  }
  if (secret) LaunchToken() = secret;
  unsetenv("MOTIONSCRIPT_IPC_TOKEN");
  if (LaunchToken().size() < 32 || LaunchToken().size() > 256 ||
      !command.HasSwitch("user-data-dir") ||
      command.HasSwitch("remote-debugging-pipe") ||
      command.HasSwitch("remote-debugging-port")) return false;
  // Reserve early so Chromium's other startup code cannot reuse these slots.
  command_fd = fcntl(3, F_DUPFD_CLOEXEC, 5);
  response_fd = fcntl(4, F_DUPFD_CLOEXEC, 5);
  if (command_fd < 0 || response_fd < 0) return false;
  close(3);
  close(4);
  return true;
}
void Start() {
  if (command_fd >= 0 && response_fd >= 0 && !service) {
    service = new Service(std::move(LaunchToken()), command_fd, response_fd);
    command_fd = response_fd = -1;
  }
}
void Stop() {
  auto* previous = service;
  service = nullptr;  // A normal shutdown must not request a second exit.
  delete previous;
}
Service* CurrentService() { return service; }
Service::Service(std::string token, int input, int output)
    : token_(std::move(token)) {
  transport_ = std::make_unique<Transport>(input, output,
      base::BindRepeating(&Service::Receive, weak_.GetWeakPtr()),
      base::BindRepeating(&Service::Disconnect, weak_.GetWeakPtr()));
  content::GetUIThreadTaskRunner({})->PostDelayedTask(FROM_HERE,
      base::BindOnce([](base::WeakPtr<Service> self) {
        if (self && !self->authenticated_) self->Disconnect();
      }, weak_.GetWeakPtr()), base::Seconds(10));
}
Service::~Service() {
  Disconnect();
  weak_.InvalidateWeakPtrs();
  transport_.reset();
}
void Service::Disconnect() {
  if (disconnected_) return;
  disconnected_ = true;
  authenticated_ = false;
  token_.clear();
  provisions_.clear();
  extension_bundle_.reset();
  bootstraps_.clear();
  tabs_.clear();  // Release pressed inputs and stop compositor capture first.
  profiles_.clear();
  allowed_.clear();
  if (transport_) transport_->RequestStop();
  transport_.reset();
  if (service == this && !browser_shutdown::IsTryingToQuit())
    chrome::ExitIgnoreUnloadHandlers();
}
void Service::Reply(int id, base::DictValue result) {
  requests_.erase(id);
  if (transport_) transport_->Send(base::DictValue().Set("id", id).Set("result", std::move(result)));
}
void Service::Error(int id, std::string message, std::string code) {
  requests_.erase(id);
  if (transport_) transport_->Send(base::DictValue().Set("id", id).Set("error",
      base::DictValue().Set("code", code).Set("message", message)));
}
void Service::Event(std::string method, base::DictValue params) {
  if (transport_) transport_->Send(base::DictValue().Set("event", method)
      .Set("params", std::move(params)));
}
void Service::Receive(std::string json) {
  if (disconnected_) return;
  auto value = base::JSONReader::Read(json, base::JSON_PARSE_RFC);
  if (!value || !value->is_dict()) { Disconnect(); return; }
  auto& request = value->GetDict();
  auto id = request.FindInt("id");
  const auto* method = request.FindString("method");
  const auto* params = request.FindDict("params");
  if (!id || !method || !params || requests_.size() >= 64 ||
      !requests_.insert(*id).second) { Disconnect(); return; }
  if (!authenticated_) {
    const auto* token = params->FindString("token");
    const auto* profiles = params->FindList("profiles");
    if (*method != "auth" || !token || token_ != *token || !profiles ||
        profiles->empty() || profiles->size() > 32) {
      Error(*id, "Authentication failed", "unauthorized");
      Disconnect();
      return;
    }
    for (const auto& profile : *profiles) {
      if (!profile.is_string()) { Disconnect(); return; }
      const std::string& name = profile.GetString();
      if (name.empty() || name.size() > 80 || name == "." || name == ".." ||
          name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 _-") != std::string::npos) {
        Disconnect(); return;
      }
      allowed_.insert(name);
    }
    if (params->contains("extensionBundle")) {
      const auto* binding = params->FindDict("extensionBundle");
      extension_bundle_ = binding ? ParseExtensionBundle(*binding) : std::nullopt;
      if (!extension_bundle_) {
        Error(*id, "Invalid authenticated Native extension bundle", "invalid-bundle");
        Disconnect(); return;
      }
    }
    token_.clear();
    authenticated_ = true;
    Reply(*id, base::DictValue().Set("version", 1));
    return;
  }
  if (*method == "profiles.open") ProfileCommand(*id, *method, *params);
  else if (method->starts_with("tabs.") || method->starts_with("tab.") ||
           method->starts_with("input.")) TabCommand(*id, *method, *params);
  else if (method->starts_with("preview.")) PreviewCommand(*id, *method, *params);
  else if (*method == "extension.bootstrap") BootstrapCommand(*id, *params);
  else if (*method == "extension.provision") ProvisionCommand(*id, *params);
  else if (*method == "browser.close") {
    Reply(*id);
    chrome::AttemptExit();
  } else Error(*id, "Unsupported method", "unsupported");
}
Tab::Tab(content::WebContents* contents, std::string value)
    : WebContentsObserver(contents), handle(std::move(value)),
      input(std::make_unique<Input>(contents)) {}
Tab::~Tab() = default;
void Tab::PrimaryPageChanged(content::Page&) {
  if (input) input->Reset();
  if (capture) capture->Rebind();
}
void Tab::WebContentsDestroyed() {
  capture.reset();
  input.reset();
  if (service) service->Event("tab.closed", base::DictValue().Set("handle", handle));
}
void Tab::PrimaryMainFrameRenderProcessGone(base::TerminationStatus) {
  capture.reset();
  input->Reset();
  if (service) service->Event("tab.crashed", base::DictValue().Set("handle", handle));
}
}  // namespace motion_ipc
