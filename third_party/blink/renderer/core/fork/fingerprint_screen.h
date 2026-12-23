// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_FORK_FINGERPRINT_SCREEN_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_FORK_FINGERPRINT_SCREEN_H_

#include "third_party/blink/renderer/core/core_export.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"

namespace blink {

class LocalDOMWindow;
class LocalFrame;
class Screen;

namespace fingerprint {

// The profile's web-exposed screen size in CSS pixels. A zero component means
// that axis keeps its usual behavior.
CORE_EXPORT gfx::Size ProfileScreenSize(LocalFrame& frame);

// Applies the profile's screen size to |rect| when |screen| is window.screen,
// not a window management ScreenDetailed object. Call after scaling, because
// the configured dimensions are CSS px.
void ApplyProfileScreenSize(const Screen& screen,
                            LocalDOMWindow& window,
                            gfx::Rect& rect);

}  // namespace fingerprint
}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_FORK_FINGERPRINT_SCREEN_H_
