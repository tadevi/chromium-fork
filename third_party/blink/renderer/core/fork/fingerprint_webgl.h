// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_FORK_FINGERPRINT_WEBGL_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_FORK_FINGERPRINT_WEBGL_H_

#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace blink {

class ExecutionContext;

namespace fingerprint {

// The WEBGL_debug_renderer_info strings the profile reports for the real
// |vendor| or |renderer| of the GPU. |context| is the top execution context.
CORE_EXPORT String WebGLVendor(const ExecutionContext* context,
                               const String& vendor);
CORE_EXPORT String WebGLRenderer(const ExecutionContext* context,
                                 const String& renderer);

}  // namespace fingerprint
}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_FORK_FINGERPRINT_WEBGL_H_
