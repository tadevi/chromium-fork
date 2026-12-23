// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/public/browser/fork/web_contents_foreground_rendering.h"

#include <memory>

#include "base/supports_user_data.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"

namespace content {

namespace {

const int kForegroundRenderingKey = 0;

}  // namespace

bool IsWebContentsForegroundRenderingEnabled(const WebContents& contents) {
  return contents.GetUserData(&kForegroundRenderingKey) != nullptr;
}

void SetWebContentsForegroundRendering(WebContents& contents, bool enabled) {
  if (IsWebContentsForegroundRenderingEnabled(contents) == enabled) {
    return;
  }
  if (enabled) {
    contents.SetUserData(&kForegroundRenderingKey,
                         std::make_unique<base::SupportsUserData::Data>());
  } else {
    contents.RemoveUserData(&kForegroundRenderingKey);
  }
  // Reapply renderer visibility without changing the native visibility or
  // recording user activity. A visible page is already fully rendered.
  switch (contents.GetVisibility()) {
    case Visibility::VISIBLE:
      break;
    case Visibility::HIDDEN:
      contents.WasHidden();
      break;
    case Visibility::OCCLUDED:
      contents.WasOccluded();
      break;
  }
}

}  // namespace content
