// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/fork/fingerprint_webgl.h"

#include "base/containers/span.h"
#include "build/build_config.h"
#include "third_party/blink/renderer/core/fork/fingerprint_noise.h"
#include "third_party/blink/renderer/platform/wtf/text/strcat.h"

namespace blink::fingerprint {

String WebGLVendor(const ExecutionContext* context, const String& vendor) {
  if (!Seed(context, "webgl-metadata")) {
    return vendor;
  }
  const String custom = SwitchValue("fingerprint-webgl-vendor");
  return custom.IsNull() ? vendor : custom;
}

String WebGLRenderer(const ExecutionContext* context, const String& renderer) {
  auto seed = Seed(context, "webgl-metadata");
  if (!seed) {
    return renderer;
  }
  const String custom = SwitchValue("fingerprint-webgl-renderer");
  if (!custom.IsNull()) {
    return custom;
  }
#if BUILDFLAG(IS_MAC)
  // Only claim other Apple silicon, which matches what the GPU can really do.
  constexpr const char* kChips[] = {"M1", "M2", "M3", "M4", "M4 Pro", "M5"};
  if (renderer.contains("Apple M")) {
    return StrCat({"ANGLE (Apple, ANGLE Metal Renderer: Apple ",
                   base::span(kChips)[Mix(*seed, 5) % 6],
                   ", Unspecified Version)"});
  }
#endif
  return renderer;
}

}  // namespace blink::fingerprint
