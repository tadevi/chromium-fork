// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/execution_context/fingerprint_noise.h"

#include <algorithm>
#include <string>

#include "base/command_line.h"
#include "base/hash/hash.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/platform/graphics/unaccelerated_static_bitmap_image.h"
#include "third_party/blink/renderer/platform/network/blink_schemeful_site.h"
#include "third_party/blink/renderer/platform/storage/blink_storage_key.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkImage.h"

namespace blink::fingerprint {

uint64_t Mix(uint64_t seed, uint64_t value) {
  // SplitMix64 finalizer.
  uint64_t z = seed + value * 0x9E3779B97F4A7C15ull;
  z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
  z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
  return z ^ (z >> 31);
}

String SwitchValue(const char* name) {
  const std::string value =
      base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(name);
  return value.empty() ? String() : String::FromUtf8(value);
}

std::optional<uint64_t> Seed(const ExecutionContext* context,
                             std::string_view feature) {
  const auto* command_line = base::CommandLine::ForCurrentProcess();
  uint64_t profile_seed = 0;
  if (!context ||
      !base::StringToUint64(
          command_line->GetSwitchValueASCII("fingerprint-seed"),
          &profile_seed)) {
    return std::nullopt;
  }
  const std::string off =
      command_line->GetSwitchValueASCII("fingerprint-off");
  const auto disabled = base::SplitStringPiece(
      off, ",", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
  if (std::ranges::find(disabled, feature) != disabled.end()) {
    return std::nullopt;
  }

  const auto* window = DynamicTo<LocalDOMWindow>(context);
  const String site =
      window ? window->GetStorageKey().GetTopLevelSite().Serialize()
             : BlinkSchemefulSite(context->GetSecurityOrigin()).Serialize();
  return Mix(profile_seed, base::PersistentHash(site.Utf8()));
}

void NoisePixels(uint64_t seed,
                 base::span<uint8_t> pixels,
                 int x,
                 int y,
                 int width,
                 int height,
                 size_t row_bytes) {
  for (int row = 0; row < height; ++row) {
    for (int column = 0; column < width; ++column) {
      const size_t offset = static_cast<size_t>(row) * row_bytes +
                            static_cast<size_t>(column) * 4;
      if (offset + 4 > pixels.size()) {
        return;
      }
      const uint64_t position =
          (static_cast<uint64_t>(static_cast<uint32_t>(y + row)) << 32) |
          static_cast<uint32_t>(x + column);
      const uint64_t hash = Mix(seed, position);
      // Transparent pixels stay exactly zero.
      if ((hash & 63) == 0 && pixels[offset + 3] != 0) {
        pixels[offset + (hash >> 8) % 3] ^= 1;
      }
    }
  }
}

scoped_refptr<StaticBitmapImage> NoiseImage(
    const ExecutionContext* context,
    std::string_view feature,
    scoped_refptr<StaticBitmapImage> image) {
  const std::optional<uint64_t> seed = Seed(context, feature);
  if (!seed || !image) {
    return image;
  }
  PaintImage paint_image = image->PaintImageForCurrentFrame();
  const SkImageInfo info = paint_image.GetSkImageInfo().makeAlphaType(
      kUnpremul_SkAlphaType);
  if (info.bytesPerPixel() != 4) {
    return image;
  }
  SkBitmap bitmap;
  if (!bitmap.tryAllocPixels(info) ||
      !paint_image.readPixels(bitmap.pixmap(), 0, 0)) {
    return image;
  }
  // SAFETY: SkBitmap owns computeByteSize() bytes at getPixels().
  auto pixels = UNSAFE_BUFFERS(base::span(
      static_cast<uint8_t*>(bitmap.getPixels()), bitmap.computeByteSize()));
  NoisePixels(*seed, pixels, 0, 0, info.width(), info.height(),
              bitmap.rowBytes());
  bitmap.setImmutable();
  return UnacceleratedStaticBitmapImage::Create(bitmap.asImage(),
                                                image->Orientation());
}

void NoiseSamples(uint64_t seed, base::span<float> samples) {
  // One gain per seed, in [1 - 5e-5, 1 + 5e-5]: inaudible.
  const float gain =
      1.0f + (static_cast<float>(Mix(seed, 1) % 1001) - 500.0f) * 1e-7f;
  for (float& sample : samples) {
    sample *= gain;
  }
}

gfx::RectF NoiseRect(const ExecutionContext* context, gfx::RectF rect) {
  const std::optional<uint64_t> seed = Seed(context, "rects");
  if (!seed || rect.IsEmpty()) {
    return rect;
  }
  // At most 0.001px on the size; the origin is left alone.
  const float delta = static_cast<float>(Mix(*seed, 2) % 1000 + 1) * 1e-6f;
  rect.set_width(rect.width() + delta);
  rect.set_height(rect.height() + delta);
  return rect;
}

}  // namespace blink::fingerprint
