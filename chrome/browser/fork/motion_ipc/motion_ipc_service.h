// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license in LICENSE.
#ifndef CHROME_BROWSER_FORK_MOTION_IPC_MOTION_IPC_SERVICE_H_
#define CHROME_BROWSER_FORK_MOTION_IPC_MOTION_IPC_SERVICE_H_
#include <map>
#include <memory>
#include <set>
#include <string>
#include "base/memory/weak_ptr.h"
#include "base/values.h"
#include "chrome/browser/fork/motion_ipc/motion_ipc_extension_bundle.h"
#include "content/public/browser/web_contents_observer.h"
#include "extensions/browser/api/messaging/native_message_host.h"

class Profile;
namespace motion_ipc {
class Transport;
class Capture;
class Input;
class Bootstrap;
class ExtensionProvision;
class Tab : public content::WebContentsObserver {
 public:
  Tab(content::WebContents* contents, std::string value);
  ~Tab() override;
  void WebContentsDestroyed() override;
  void PrimaryMainFrameRenderProcessGone(base::TerminationStatus status) override;
  void PrimaryPageChanged(content::Page& page) override;
  std::string handle;
  std::unique_ptr<Capture> capture;
  std::unique_ptr<Input> input;
};
class Service {
 public:
  explicit Service(std::string token, int input, int output);
  ~Service();
  void Receive(std::string json);
  void Disconnect();
  void Reply(int id, base::DictValue result = {});
  void Error(int id, std::string message, std::string code = "invalid-request");
  void Event(std::string method, base::DictValue params);
  void ProfileCommand(int id, const std::string& method, const base::DictValue& p);
  void TabCommand(int id, const std::string& method, const base::DictValue& p);
  void PreviewCommand(int id, const std::string& method, const base::DictValue& p);
  void BootstrapCommand(int id, const base::DictValue& p);
  void ProvisionCommand(int id, const base::DictValue& p);
  std::unique_ptr<extensions::NativeMessageHost> ConnectBootstrap(
      Profile* profile, const std::string& extension);
  Profile* FindProfile(const base::DictValue& p);
  Tab* FindTab(const base::DictValue& p);
  Tab* OwnTab(content::WebContents* contents);
  base::DictValue Describe(Tab& tab);
 private:
  void ProfileLoaded(int id, std::string directory, Profile* profile);
  std::string token_;
  bool authenticated_ = false;
  bool disconnected_ = false;
  std::set<std::string> allowed_;
  std::set<int> requests_;
  std::set<std::string> subscriptions_;
  std::map<std::string, Profile*> profiles_;
  std::map<std::string, std::string> profile_handles_;
  std::map<std::string, std::unique_ptr<Tab>> tabs_;
  std::map<Profile*, std::unique_ptr<Bootstrap>> bootstraps_;
  std::optional<ExtensionBundle> extension_bundle_;
  std::map<std::string, std::unique_ptr<ExtensionProvision>> provisions_;
  std::unique_ptr<Transport> transport_;
  base::WeakPtrFactory<Service> weak_{this};
};
Service* CurrentService();
// Called only by the native messaging factory on the UI thread. Returns null
// unless an authenticated, matching bootstrap is pending.
std::unique_ptr<extensions::NativeMessageHost> CreateBootstrapHost(
    Profile* profile, const std::string& extension);
}  // namespace motion_ipc
#endif
