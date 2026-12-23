// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_PUBLIC_BROWSER_FORK_WEB_CONTENTS_GEOLOCATION_H_
#define CONTENT_PUBLIC_BROWSER_FORK_WEB_CONTENTS_GEOLOCATION_H_

#include <optional>

#include "content/common/content_export.h"

namespace content {

class WebContents;

struct GeolocationCoordinates {
  double latitude;
  double longitude;
  double accuracy;
};

// Call at WebContents creation to substitute a position after the usual
// geolocation permission checks. With no coordinates, reports unavailable
// instead of using the device location.
CONTENT_EXPORT void SetDefaultGeolocation(
    WebContents& web_contents,
    std::optional<GeolocationCoordinates> coordinates);

// Removes DevTools emulation and restores the embedder's default, if any.
CONTENT_EXPORT void RestoreDefaultGeolocation(WebContents& web_contents);

}  // namespace content

#endif  // CONTENT_PUBLIC_BROWSER_FORK_WEB_CONTENTS_GEOLOCATION_H_
