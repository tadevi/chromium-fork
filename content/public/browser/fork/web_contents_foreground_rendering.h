// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_PUBLIC_BROWSER_FORK_WEB_CONTENTS_FOREGROUND_RENDERING_H_
#define CONTENT_PUBLIC_BROWSER_FORK_WEB_CONTENTS_FOREGROUND_RENDERING_H_

#include "content/common/content_export.h"

namespace content {

class WebContents;

// Keeps the page visible to the renderer even when the embedder is not
// displaying it. Does not select the tab, focus the page, or change the
// native visibility reported by WebContents::GetVisibility().
CONTENT_EXPORT void SetWebContentsForegroundRendering(WebContents& contents,
                                                      bool enabled);

CONTENT_EXPORT bool IsWebContentsForegroundRenderingEnabled(
    const WebContents& contents);

}  // namespace content

#endif  // CONTENT_PUBLIC_BROWSER_FORK_WEB_CONTENTS_FOREGROUND_RENDERING_H_
