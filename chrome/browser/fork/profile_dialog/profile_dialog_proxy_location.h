// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_FORK_PROFILE_DIALOG_PROFILE_DIALOG_PROXY_LOCATION_H_
#define CHROME_BROWSER_FORK_PROFILE_DIALOG_PROFILE_DIALOG_PROXY_LOCATION_H_

#include <memory>
#include <optional>
#include <string>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/timer/timer.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "chrome/browser/fork/profile_dialog/profile_dialog_data.h"
#include "components/prefs/pref_change_registrar.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "net/proxy_resolution/proxy_list.h"
#include "services/network/public/mojom/proxy_lookup_client.mojom.h"
#include "url/gurl.h"

class Profile;
namespace network {
class SimpleURLLoader;
}

namespace profile_dialog {

// Owned by the dialog; destruction cancels lookup/download. Uses the profile's
// default StoragePartition, including its normal proxy authentication flow.
class ProxyLocationRequest : public network::mojom::ProxyLookupClient,
                             public ProfileObserver {
 public:
  using Callback =
      base::OnceCallback<void(std::optional<ProxyLocation>, std::u16string)>;
  explicit ProxyLocationRequest(Callback callback);
  ~ProxyLocationRequest() override;

  // A test can supply a loopback endpoint; UI always uses the named HTTPS URL.
  void Start(Profile& profile,
             const GURL& endpoint = GURL(kProxyGeolocationEndpoint));

 private:
  void OnProxyLookupComplete(
      int32_t net_error,
      const std::optional<net::ProxyInfo>& proxy_info) override;
  void OnProfileWillBeDestroyed(Profile* profile) override;
  void OnDownloaded(std::optional<std::string> body);
  void Fail(std::u16string message);
  void Finish(std::optional<ProxyLocation> result, std::u16string error);

  Callback callback_;
  raw_ptr<Profile> profile_ = nullptr;
  GURL endpoint_;
  net::ProxyList expected_proxies_;
  base::ScopedObservation<Profile, ProfileObserver> observation_{this};
  PrefChangeRegistrar pref_changes_;
  mojo::Receiver<network::mojom::ProxyLookupClient> receiver_{this};
  base::OneShotTimer timeout_;
  std::unique_ptr<network::SimpleURLLoader> loader_;
  base::WeakPtrFactory<ProxyLocationRequest> weak_factory_{this};
};

}  // namespace profile_dialog

#endif  // CHROME_BROWSER_FORK_PROFILE_DIALOG_PROFILE_DIALOG_PROXY_LOCATION_H_
