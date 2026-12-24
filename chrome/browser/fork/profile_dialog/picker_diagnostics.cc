// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/fork/profile_dialog/picker_diagnostics.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <string_view>

#include "base/logging.h"
#include "base/process/process.h"
#include "base/scoped_observation.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "content/public/browser/child_process_termination_info.h"
#include "content/public/browser/gpu_data_manager.h"
#include "content/public/browser/gpu_data_manager_observer.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_process_host_observer.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "url/gurl.h"

namespace profile_dialog {
namespace {

// No URLs, console sources/stacks, profile identifiers or exception text leave
// this observer. GPU notifications are global, but observed only while it
// lives.
class PickerDiagnosticsImpl : public PickerDiagnostics,
                              public content::WebContentsObserver,
                              public content::RenderProcessHostObserver,
                              public content::GpuDataManagerObserver {
 public:
  explicit PickerDiagnosticsImpl(content::WebContents* contents)
      : content::WebContentsObserver(contents) {
    content::GpuDataManager::GetInstance()->AddObserver(this);
    LOG(WARNING) << "[MotionBrowserPicker] contents-created";
    ObservePrimaryFrame(contents->GetPrimaryMainFrame());
  }

  ~PickerDiagnosticsImpl() override {
    content::GpuDataManager::GetInstance()->RemoveObserver(this);
  }

  void RenderFrameCreated(content::RenderFrameHost* frame) override {
    ObservePrimaryFrame(frame);
  }

  void RenderFrameHostChanged(content::RenderFrameHost* old_host,
                              content::RenderFrameHost* new_host) override {
    ObservePrimaryFrame(new_host);
  }

  void DidFinishNavigation(content::NavigationHandle* navigation) override {
    if (!navigation->IsInPrimaryMainFrame()) {
      return;
    }
    const GURL& url = navigation->GetURL();
    const char* category = url.SchemeIs("chrome")      ? "webui"
                           : url.SchemeIsHTTPOrHTTPS() ? "web"
                           : url.SchemeIs("about")     ? "about"
                                                       : "other";
    LOG(WARNING) << "[MotionBrowserPicker] navigation-finished category="
                 << category << " committed=" << navigation->HasCommitted()
                 << " error_page=" << navigation->IsErrorPage()
                 << " net_error=" << navigation->GetNetErrorCode()
                 << " same_document=" << navigation->IsSameDocument();
    ObservePrimaryFrame(web_contents()->GetPrimaryMainFrame());
  }

  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override {
    LOG(WARNING) << "[MotionBrowserPicker] primary-renderer-gone status="
                 << static_cast<int>(status);
  }

  void RenderProcessExited(
      content::RenderProcessHost* host,
      const content::ChildProcessTerminationInfo& info) override {
    LOG(WARNING) << "[MotionBrowserPicker] renderer-exited child_id="
                 << host->GetID().GetUnsafeValue() << " pid=" << renderer_pid_
                 << " status=" << static_cast<int>(info.status)
                 << " exit_code=" << info.exit_code;
  }

  void RenderProcessHostDestroyed(content::RenderProcessHost* host) override {
    process_observation_.Reset();
  }

  void OnGpuProcessCrashed() override {
    LOG(WARNING) << "[MotionBrowserPicker] gpu-process-crashed"
                    " scope=global-while-picker-alive";
  }

  void WebContentsDestroyed() override {
    process_observation_.Reset();
    LOG(WARNING) << "[MotionBrowserPicker] contents-destroyed";
  }

  void OnDidAddMessageToConsole(
      content::RenderFrameHost* source_frame,
      blink::mojom::ConsoleMessageLevel log_level,
      const std::u16string& message,
      int32_t line_no,
      const std::u16string& source_id,
      const std::optional<std::u16string>& untrusted_stack_trace) override {
    if (source_frame != web_contents()->GetPrimaryMainFrame()) {
      return;
    }
    const GURL& url = source_frame->GetLastCommittedURL();
    if (!url.SchemeIs("chrome") || url.host() != "profile-picker" ||
        message.size() > 160) {
      return;
    }
    const auto fields = base::SplitStringPiece(
        message, u" ", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
    static constexpr std::u16string_view kPhases[] = {
        u"before-showAt", u"after-showAt", u"showAt-threw", u"raf",
        u"timer-100ms"};
    if (fields.size() != 7 || fields[0] != u"[MotionBrowserPicker]" ||
        fields[1] != u"menu" || !std::ranges::contains(kPhases, fields[2])) {
      return;
    }
    static constexpr std::array<std::u16string_view, 4> kKeys = {
        u"anchor_ok=", u"dialog_ok=", u"dialog_open=", u"connected="};
    std::array<bool, kKeys.size()> values{};
    for (size_t i = 0; i < std::size(kKeys); ++i) {
      std::u16string_view value = fields[i + 3];
      if (!base::StartsWith(value, kKeys[i])) {
        return;
      }
      value.remove_prefix(kKeys[i].size());
      if (value != u"0" && value != u"1") {
        return;
      }
      values[i] = value == u"1";
    }
    // Reconstruct only allowlisted fields; never forward arbitrary console
    // text.
    LOG(WARNING) << "[MotionBrowserPicker] menu "
                 << base::UTF16ToASCII(fields[2]) << " anchor_ok=" << values[0]
                 << " dialog_ok=" << values[1] << " dialog_open=" << values[2]
                 << " connected=" << values[3];
  }

 private:
  void ObservePrimaryFrame(content::RenderFrameHost* frame) {
    if (!frame || frame != web_contents()->GetPrimaryMainFrame() ||
        !frame->IsRenderFrameLive()) {
      return;
    }
    auto* process = frame->GetProcess();
    // A live frame can be reported before the renderer process has launched.
    // Process::Pid() requires a valid handle, even for diagnostic-only reads.
    if (!process->GetProcess().IsValid()) {
      return;
    }
    const base::ProcessId pid = process->GetProcess().Pid();
    if (process_observation_.IsObservingSource(process) &&
        renderer_pid_ == pid) {
      return;
    }
    if (!process_observation_.IsObservingSource(process)) {
      process_observation_.Reset();
      process_observation_.Observe(process);
    }
    renderer_pid_ = pid;
    LOG(WARNING) << "[MotionBrowserPicker] primary-frame-live child_id="
                 << process->GetID().GetUnsafeValue()
                 << " pid=" << renderer_pid_;
  }

  base::ProcessId renderer_pid_ = base::kNullProcessId;
  base::ScopedObservation<content::RenderProcessHost,
                          content::RenderProcessHostObserver>
      process_observation_{this};
};

}  // namespace

std::unique_ptr<PickerDiagnostics> CreatePickerDiagnostics(
    content::WebContents* contents) {
  return std::make_unique<PickerDiagnosticsImpl>(contents);
}

}  // namespace profile_dialog
