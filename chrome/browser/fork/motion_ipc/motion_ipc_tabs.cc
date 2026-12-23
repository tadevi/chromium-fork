// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license in LICENSE.
#include "chrome/browser/fork/motion_ipc/motion_ipc_service.h"
#include "base/functional/bind.h"
#include "base/strings/utf_string_conversions.h"
#include "base/uuid.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/fork/fingerprint/fingerprint_settings.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/fork/motion_ipc/motion_ipc_input.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/browser/renderer_host/render_widget_host_impl.h"
#include "content/public/browser/fork/web_contents_foreground_rendering.h"

namespace motion_ipc {
Profile* Service::FindProfile(const base::DictValue& p) {
  const auto* directory = p.FindString("profileDirectory");
  if (!directory) return nullptr;
  auto it = profiles_.find(*directory);
  return it == profiles_.end() ? nullptr : it->second;
}
void Service::ProfileCommand(int id, const std::string&, const base::DictValue& p) {
  const auto* directory = p.FindString("profileDirectory");
  if (!directory || !allowed_.contains(*directory)) {
    Error(id, "Profile not authorized", "unauthorized"); return;
  }
  auto* manager = g_browser_process->profile_manager();
  if (!manager->LoadProfile(base::FilePath(*directory), false,
      base::BindOnce(&Service::ProfileLoaded, weak_.GetWeakPtr(), id, *directory)))
    Error(id, "Profile does not exist", "not-found");
}
void Service::ProfileLoaded(int id, std::string directory, Profile* profile) {
  if (!authenticated_) return;
  if (!profile || profile->IsOffTheRecord() ||
      !fingerprint_settings::GetEnabledSettings(*profile->GetPrefs())) {
    Error(id, "Profile unavailable or fingerprint protection disabled", "privacy-required");
    return;
  }
  profiles_[directory] = profile;
  if (!profile_handles_.contains(directory))
    profile_handles_[directory] = base::Uuid::GenerateRandomV4().AsLowercaseString();
  Reply(id, base::DictValue().Set("profileDirectory", directory)
      .Set("handle", profile_handles_[directory]));
}
Tab* Service::OwnTab(content::WebContents* contents) {
  std::erase_if(tabs_, [](const auto& entry) {
    return !entry.second->web_contents();
  });
  for (auto& [key, tab] : tabs_)
    if (tab->web_contents() == contents) return tab.get();
  if (tabs_.size() >= 1024) return nullptr;
  auto handle = base::Uuid::GenerateRandomV4().AsLowercaseString();
  auto tab = std::make_unique<Tab>(contents, handle);
  auto* result = tab.get();
  tabs_.emplace(handle, std::move(tab));
  content::SetWebContentsForegroundRendering(*contents, true);
  return result;
}
Tab* Service::FindTab(const base::DictValue& p) {
  const auto* handle = p.FindString("handle");
  if (!handle) return nullptr;
  auto it = tabs_.find(*handle);
  if (it == tabs_.end() || !it->second->web_contents()) return nullptr;
  return it->second.get();
}
base::DictValue Service::Describe(Tab& tab) {
  auto* contents = tab.web_contents();
  return base::DictValue().Set("handle", tab.handle)
      .Set("tabId", extensions::ExtensionTabUtil::GetTabId(contents))
      .Set("url", contents->GetVisibleURL().spec())
      .Set("title", base::UTF16ToUTF8(contents->GetTitle()));
}
void Service::TabCommand(int id, const std::string& method, const base::DictValue& p) {
  if (method == "tabs.resolve") {
    auto* profile = FindProfile(p);
    auto tab_id = p.FindInt("tabId");
    content::WebContents* contents = nullptr;
    if (!profile || !tab_id || !extensions::ExtensionTabUtil::GetTabById(
        *tab_id, profile, false, &contents) || !contents ||
        contents->GetBrowserContext() != profile) {
      Error(id, "Tab not in authorized profile", "not-found"); return;
    }
    auto* tab = OwnTab(contents);
    if (!tab) { Error(id, "Tab handle limit reached", "resource-limit"); return; }
    Reply(id, Describe(*tab)); return;
  }
  if (method == "tabs.list" || method == "tabs.create") {
    auto* profile = FindProfile(p);
    if (!profile) { Error(id, "Open an authorized profile first"); return; }
    BrowserWindowInterface* owner = nullptr;
    base::ListValue list;
    for (auto* browser : GetAllBrowserWindowInterfaces()) {
      if (browser->GetProfile() != profile) continue;
      owner = browser;
      if (method != "tabs.list") continue;
      auto* strip = browser->GetTabStripModel();
      for (int i = 0; i < strip->count(); ++i) {
        auto* tab = OwnTab(strip->GetWebContentsAt(i));
        if (tab) list.Append(Describe(*tab));
      }
    }
    if (method == "tabs.list") {
      Reply(id, base::DictValue().Set("tabs", std::move(list))); return;
    }
    const auto* url = p.FindString("url");
    GURL target(url ? *url : "about:blank");
    if (!target.is_valid() || !(target.SchemeIsHTTPOrHTTPS() || target == GURL("about:blank"))) {
      Error(id, "Tab URL must be HTTP(S) or about:blank"); return;
    }
    if (!owner) {
      BrowserWindowCreateParams params(*profile, false);
      params.omit_from_session_restore = true;
      params.should_trigger_session_restore = false;
      owner = CreateBrowserWindow(std::move(params));
    }
    auto* contents = chrome::AddAndReturnTabAt(owner, target, -1, true,
        std::nullopt, false, NavigateParams::WindowAction::kNoAction);
    auto* tab = contents ? OwnTab(contents) : nullptr;
    if (!tab) { Error(id, "Could not create tab"); return; }
    Reply(id, Describe(*tab)); return;
  }
  auto* tab = FindTab(p);
  if (!tab) { Error(id, "Stale or unknown tab handle", "not-found"); return; }
  auto* contents = tab->web_contents();
  if (method.starts_with("input.")) {
    auto error = tab->input->Dispatch(method, p);
    if (error.empty()) Reply(id); else Error(id, error);
  } else if (method == "tab.resize") {
    int width = p.FindInt("width").value_or(0);
    int height = p.FindInt("height").value_or(0);
    if (width < 1 || height < 1 || width > 4096 || height > 4096 ||
        width * height > 4096 * 2160) { Error(id, "Invalid viewport dimensions"); return; }
    auto* view = contents->GetRenderWidgetHostView();
    if (!view) { Error(id, "No live render view"); return; }
    view->SetSize(gfx::Size(width, height));
    Reply(id);
  } else if (method == "tab.focus") {
    bool focus = p.FindBool("focused").value_or(true);
    auto* view = contents->GetRenderWidgetHostView();
    if (!view) { Error(id, "No live render view"); return; }
    auto* host = static_cast<content::RenderWidgetHostImpl*>(view->GetRenderWidgetHost());
    host->SetPageFocus(focus);
    if (focus) contents->Focus(); else tab->input->Reset();
    Reply(id);
  } else if (method == "tab.reload") {
    contents->GetController().Reload(content::ReloadType::NORMAL, false); Reply(id);
  } else if (method == "tab.back") {
    if (contents->GetController().CanGoBack()) contents->GetController().GoBack();
    Reply(id);
  } else if (method == "tab.close" || method == "tabs.close") {
    tab->input->Reset();
    contents->Close(); Reply(id);
  } else Error(id, "Unsupported tab/input method", "unsupported");
}
}  // namespace motion_ipc
