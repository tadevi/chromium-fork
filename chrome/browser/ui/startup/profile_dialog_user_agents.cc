// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/startup/profile_dialog_user_agents.h"

#include "base/strings/stringprintf.h"
#include "chrome/common/chrome_version.h"

namespace profile_workspace_spike {

std::array<std::string, 27> ProfileDialogUserAgents() {
  // This dialog is macOS-only. Custom UA omits UA metadata/client hints (see
  // browser_context_user_agent.h and LocalFrameClientImpl::UserAgentMetadata),
  // but does NOT change navigator.platform (MacIntel on Intel and Apple
  // Silicon). Keep Chrome's stock reduced macOS/Intel token, WebKit and Safari
  // versions. Only build/patch vary; the major always comes from this fork's
  // milestone. These are plausible desktop formats, not claims of released
  // Chrome builds.
  constexpr int kPatches[] = {0, 12, 27, 42, 58, 73, 91, 108, 126};
  std::array<std::string, 27> result;
  size_t index = 0;
  for (int build_delta : {-2, -1, 0}) {
    for (int patch : kPatches) {
      result[index++] = base::StringPrintf(
          "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) "
          "AppleWebKit/537.36 (KHTML, like Gecko) Chrome/%d.0.%d.%d "
          "Safari/537.36",
          CHROME_VERSION_MAJOR, CHROME_VERSION_BUILD + build_delta, patch);
    }
  }
  return result;
}

}  // namespace profile_workspace_spike
