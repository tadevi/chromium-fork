// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_EXECUTION_CONTEXT_FINGERPRINT_NOISE_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_EXECUTION_CONTEXT_FINGERPRINT_NOISE_H_

#include <stddef.h>
#include <stdint.h>

#include <optional>
#include <string_view>

#include "base/containers/span.h"
#include "base/memory/scoped_refptr.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "ui/gfx/geometry/rect_f.h"

namespace blink {

class ExecutionContext;
class StaticBitmapImage;

// Fingerprinting protection. The browser passes a per-profile seed with
// --fingerprint-seed; it is mixed with the top-level site, so one profile looks
// stable within a site but cannot be linked across sites.
namespace fingerprint {

// Returns the noise seed for |context|, or nullopt if |feature| must not be
// altered. |feature| is a name accepted by --fingerprint-off.
CORE_EXPORT std::optional<uint64_t> Seed(const ExecutionContext* context,
                                         std::string_view feature);

CORE_EXPORT uint64_t Mix(uint64_t seed, uint64_t value);

// Flips the low bit of one colour channel in a sparse set of 8-bit, 4 bytes
// per pixel data. |x| and |y| are the coordinates of the first pixel, so that
// overlapping reads agree.
CORE_EXPORT void NoisePixels(uint64_t seed,
                             base::span<uint8_t> pixels,
                             int x,
                             int y,
                             int width,
                             int height,
                             size_t row_bytes);

// Returns a noised copy of |image|, or |image| itself if it cannot be altered.
CORE_EXPORT scoped_refptr<StaticBitmapImage> NoiseImage(
    const ExecutionContext* context,
    std::string_view feature,
    scoped_refptr<StaticBitmapImage> image);

CORE_EXPORT void NoiseSamples(uint64_t seed, base::span<float> samples);

CORE_EXPORT gfx::RectF NoiseRect(const ExecutionContext* context,
                                 gfx::RectF rect);

// Value of a --fingerprint-* switch, or a null string.
CORE_EXPORT String SwitchValue(const char* name);

}  // namespace fingerprint
}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_EXECUTION_CONTEXT_FINGERPRINT_NOISE_H_
