// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/universal_web_contents_observers.h"

#include "chrome/browser/fork/fingerprint/fingerprint_settings.h"  // FORK(fingerprint)
#include "chrome/browser/profiles/profile.h"
#include "components/performance_manager/embedder/performance_manager_registry.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/fork/web_contents_geolocation.h"  // FORK(fingerprint)
#include "extensions/buildflags/buildflags.h"

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/extensions/chrome_content_browser_client_extensions_part.h"
#include "extensions/browser/extensions_browser_client.h"
#endif

void AttachUniversalWebContentsObservers(content::WebContents* web_contents) {
  // This function is for attaching *universal* WebContentsObservers - ones that
  // should be attached to *every* WebContents. Such universal observers and/or
  // helpers are relatively rare and therefore only a limited set of observers
  // should be handled below.
  //
  // In particular, TabFeatures are attached to tabs but not to other flavors of
  // WebContents. There are WebContents that are not tabs and not every
  // WebContents has (or needs) every tab helper.

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (!extensions::ChromeContentBrowserClientExtensionsPart::
          AreExtensionsDisabledForProfile(web_contents->GetBrowserContext())) {
    extensions::ExtensionsBrowserClient::Get()
        ->CreateExtensionWebContentsObserver(web_contents);
  }
#endif

  // FORK(fingerprint)
  const PrefService* prefs =
      Profile::FromBrowserContext(web_contents->GetBrowserContext())
          ->GetPrefs();
  if (prefs && fingerprint_settings::IsCustomLocationEnabled(*prefs)) {
    const auto location = fingerprint_settings::ReadCustomLocation(
        *fingerprint_settings::GetEnabledSettings(*prefs));
    content::SetDefaultGeolocation(
        *web_contents,
        location
            ? std::make_optional(content::GeolocationCoordinates{
                  location->latitude, location->longitude, location->accuracy})
            : std::nullopt);
  }

  if (auto* pm_registry =
          performance_manager::PerformanceManagerRegistry::GetInstance()) {
    pm_registry->MaybeCreatePageNodeForWebContents(web_contents);
  }
}
