// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_FORK_WEB_CONTENTS_GEOLOCATION_INTERNAL_H_
#define CONTENT_BROWSER_FORK_WEB_CONTENTS_GEOLOCATION_INTERNAL_H_

namespace device::mojom {
class GeolocationContext;
}  // namespace device::mojom

namespace content {

class WebContents;

// Called by WebContentsImpl when it binds a new geolocation context. Applies
// the default set with SetDefaultGeolocation(), if any.
void ApplyDefaultGeolocation(WebContents& web_contents,
                             device::mojom::GeolocationContext* context);

}  // namespace content

#endif  // CONTENT_BROWSER_FORK_WEB_CONTENTS_GEOLOCATION_INTERNAL_H_
