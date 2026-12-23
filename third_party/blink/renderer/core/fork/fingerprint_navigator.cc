// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/fork/fingerprint_navigator.h"

#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/strings/string_number_conversions.h"
#include "third_party/blink/renderer/core/fork/fingerprint_noise.h"

namespace blink::fingerprint {

std::optional<unsigned int> HardwareConcurrencyOverride(
    const ExecutionContext* context) {
  auto seed = Seed(context, "hardware");
  if (!seed) {
    return std::nullopt;
  }
  constexpr unsigned int kCores[] = {4, 6, 8, 10, 12};
  unsigned int chosen = 0;
  return base::StringToUint(base::CommandLine::ForCurrentProcess()
                                ->GetSwitchValueASCII("fingerprint-cores"),
                            &chosen)
             ? chosen
             : base::span(kCores)[Mix(*seed, 3) % 5];
}

std::optional<float> DeviceMemoryOverride(const ExecutionContext* context) {
  auto seed = Seed(context, "hardware");
  if (!seed) {
    return std::nullopt;
  }
  unsigned int chosen = 0;
  if (base::StringToUint(base::CommandLine::ForCurrentProcess()
                             ->GetSwitchValueASCII("fingerprint-memory"),
                         &chosen)) {
    return chosen;
  }
  return Mix(*seed, 4) % 2 ? 16.0f : 8.0f;
}

}  // namespace blink::fingerprint
