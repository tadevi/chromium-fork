// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/fork/fingerprint_screen.h"

#include "base/command_line.h"
#include "base/strings/string_number_conversions.h"
#include "third_party/blink/renderer/core/exported/web_view_impl.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/screen.h"
#include "third_party/blink/renderer/core/inspector/dev_tools_emulator.h"
#include "third_party/blink/renderer/core/page/chrome_client.h"

namespace blink::fingerprint {

namespace {

int ReadProfileDimension(const char* name) {
  constexpr int kMaxProfileDimension = 32768;
  int value;
  if (!base::StringToInt(
          base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(name),
          &value) ||
      value < 1 || value > kMaxProfileDimension) {
    return 0;
  }
  return value;
}

}  // namespace

gfx::Size ProfileScreenSize(LocalFrame& frame) {
  static const gfx::Size profile_size(
      ReadProfileDimension("fingerprint-screen-width"),
      ReadProfileDimension("fingerprint-screen-height"));
  if (!profile_size.width() && !profile_size.height()) {
    return profile_size;
  }

  // Give local DevTools device emulation precedence. Remote local roots receive
  // ScreenInfos from their embedder without its device emulation state.
  if (auto* view = frame.GetChromeClient().GetWebView();
      view && view->GetDevToolsEmulator()->IsDeviceMetricsEnabled()) {
    return gfx::Size();
  }
  return profile_size;
}

void ApplyProfileScreenSize(const Screen& screen,
                            LocalDOMWindow& window,
                            gfx::Rect& rect) {
  const gfx::Size profile_size = ProfileScreenSize(*window.GetFrame());
  if ((profile_size.width() || profile_size.height()) &&
      &screen == window.screen()) {
    if (profile_size.width()) {
      rect.set_x(0);
      rect.set_width(profile_size.width());
    }
    if (profile_size.height()) {
      rect.set_y(0);
      rect.set_height(profile_size.height());
    }
  }
}

}  // namespace blink::fingerprint
