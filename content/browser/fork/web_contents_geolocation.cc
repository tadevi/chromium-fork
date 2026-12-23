// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/public/browser/fork/web_contents_geolocation.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/supports_user_data.h"
#include "base/time/time.h"
#include "content/browser/fork/web_contents_geolocation_internal.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "services/device/public/mojom/geolocation_context.mojom.h"
#include "services/device/public/mojom/geoposition.mojom.h"

namespace content {

namespace {

constexpr char kDefaultGeolocationKey[] = "default_geolocation";

class DefaultGeolocation : public base::SupportsUserData::Data {
 public:
  explicit DefaultGeolocation(std::optional<GeolocationCoordinates> coordinates)
      : coordinates_(coordinates) {}

  device::mojom::GeopositionResultPtr MakeResult() const {
    if (!coordinates_) {
      return device::mojom::GeopositionResult::NewError(
          device::mojom::GeopositionError::New(
              device::mojom::GeopositionErrorCode::kPositionUnavailable, "",
              ""));
    }
    auto position = device::mojom::Geoposition::New();
    position->latitude = coordinates_->latitude;
    position->longitude = coordinates_->longitude;
    position->accuracy = coordinates_->accuracy;
    position->timestamp = base::Time::Now();
    return device::mojom::GeopositionResult::NewPosition(std::move(position));
  }

 private:
  const std::optional<GeolocationCoordinates> coordinates_;
};

const DefaultGeolocation* GetDefaultGeolocation(WebContents& web_contents) {
  return static_cast<const DefaultGeolocation*>(
      web_contents.GetUserData(kDefaultGeolocationKey));
}

}  // namespace

void SetDefaultGeolocation(WebContents& web_contents,
                           std::optional<GeolocationCoordinates> coordinates) {
  web_contents.SetUserData(kDefaultGeolocationKey,
                           std::make_unique<DefaultGeolocation>(coordinates));
}

void RestoreDefaultGeolocation(WebContents& web_contents) {
  auto* context =
      static_cast<WebContentsImpl&>(web_contents).GetGeolocationContext();
  if (const auto* location = GetDefaultGeolocation(web_contents)) {
    context->SetOverride(location->MakeResult());
  } else {
    context->ClearOverride();
  }
}

void ApplyDefaultGeolocation(WebContents& web_contents,
                             device::mojom::GeolocationContext* context) {
  if (const auto* location = GetDefaultGeolocation(web_contents)) {
    context->SetOverride(location->MakeResult());
  }
}

}  // namespace content
