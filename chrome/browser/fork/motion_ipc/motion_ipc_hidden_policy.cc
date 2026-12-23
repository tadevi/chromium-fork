// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license in LICENSE.
#include "chrome/browser/fork/motion_ipc/motion_ipc_hidden_policy.h"
#include "base/functional/callback.h"
#include "base/no_destructor.h"
namespace motion_ipc {
namespace {
// Visible manual login always retains Chromium's stock dialogs.
class HiddenDialogs : public content::JavaScriptDialogManager {
 public:
  void RunJavaScriptDialog(content::WebContents*, content::RenderFrameHost*,
      content::JavaScriptDialogType, const std::u16string&, const std::u16string&,
      DialogClosedCallback, bool* suppressed) override;
  void RunBeforeUnloadDialog(content::WebContents*, content::RenderFrameHost*,
      bool, DialogClosedCallback callback) override;
  void CancelDialogs(content::WebContents*, bool) override {}
};
void HiddenDialogs::RunJavaScriptDialog(content::WebContents*, content::RenderFrameHost*,
    content::JavaScriptDialogType, const std::u16string&, const std::u16string&,
    DialogClosedCallback, bool* suppressed) { *suppressed = true; }
void HiddenDialogs::RunBeforeUnloadDialog(content::WebContents*, content::RenderFrameHost*,
    bool, DialogClosedCallback callback) {
  std::move(callback).Run(true, std::u16string());
}
}
content::JavaScriptDialogManager* HiddenDialogManager() {
  static base::NoDestructor<HiddenDialogs> dialogs;
  return dialogs.get();
}
}  // namespace motion_ipc
