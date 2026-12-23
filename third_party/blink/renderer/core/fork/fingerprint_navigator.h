// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_FORK_FINGERPRINT_NAVIGATOR_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_FORK_FINGERPRINT_NAVIGATOR_H_

#include <optional>

namespace blink {

class ExecutionContext;

namespace fingerprint {

// The navigator.hardwareConcurrency and navigator.deviceMemory values the
// profile reports, or nullopt to keep the real ones.
std::optional<unsigned int> HardwareConcurrencyOverride(
    const ExecutionContext* context);
std::optional<float> DeviceMemoryOverride(const ExecutionContext* context);

}  // namespace fingerprint
}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_FORK_FINGERPRINT_NAVIGATOR_H_
