// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/fork/profile_dialog/profile_dialog_proxy_location.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "chrome/browser/fork/proxy/profile_http_proxy.h"
#include "chrome/browser/profiles/profile.h"
#include "components/prefs/pref_service.h"
#include "components/proxy_config/proxy_config_dictionary.h"
#include "components/proxy_config/proxy_config_pref_names.h"
#include "content/public/browser/storage_partition.h"
#include "net/base/load_flags.h"
#include "net/base/net_errors.h"
#include "net/base/network_anonymization_key.h"
#include "net/proxy_resolution/proxy_config.h"
#include "net/proxy_resolution/proxy_info.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"

namespace profile_dialog {

ProxyLocationRequest::ProxyLocationRequest(Callback callback)
    : callback_(std::move(callback)) {}
ProxyLocationRequest::~ProxyLocationRequest() = default;

void ProxyLocationRequest::Start(Profile& profile, const GURL& endpoint) {
  if (!profile_http_proxy::IsActive(*profile.GetPrefs())) {
    Fail(
        u"No saved profile proxy configured. Save a proxy, then reopen this "
        u"dialog.");
    return;
  }
  profile_ = &profile;
  endpoint_ = endpoint;
  observation_.Observe(&profile);
  const ProxyConfigDictionary config(
      profile.GetPrefs()->GetDict(proxy_config::prefs::kProxy).Clone());
  std::string servers;
  net::ProxyConfig::ProxyRules rules;
  if (config.GetProxyServer(&servers)) {
    rules.ParseFromString(servers);
  }
  expected_proxies_ = rules.single_proxies;
  if (expected_proxies_.IsEmpty()) {
    Fail(u"No saved profile proxy configured.");
    return;
  }
  pref_changes_.Init(profile.GetPrefs());
  pref_changes_.Add(proxy_config::prefs::kProxy,
                    base::BindRepeating(&ProxyLocationRequest::Fail,
                                        weak_factory_.GetWeakPtr(),
                                        u"Proxy changed. Detection canceled."));
  timeout_.Start(
      FROM_HERE, base::Seconds(10),
      base::BindOnce(&ProxyLocationRequest::Fail, weak_factory_.GetWeakPtr(),
                     u"Proxy location request timed out after 10 seconds."));
  // Check the effective route before issuing HTTP, not merely the text field.
  // No system context, direct fallback, temporary pref edits, or auth headers.
  profile.GetDefaultStoragePartition()->GetNetworkContext()->LookUpProxyForURL(
      endpoint_, net::NetworkAnonymizationKey(),
      receiver_.BindNewPipeAndPassRemote());
  receiver_.set_disconnect_handler(
      base::BindOnce(&ProxyLocationRequest::Fail, weak_factory_.GetWeakPtr(),
                     u"Proxy lookup failed. No location request sent."));
}

void ProxyLocationRequest::OnProxyLookupComplete(
    int32_t net_error,
    const std::optional<net::ProxyInfo>& proxy_info) {
  receiver_.reset();
  // A proxy that failed recently moves to the end of the effective list, so
  // this also stops when Chrome currently skips the first proxy.
  if (net_error != net::OK || !proxy_info ||
      !proxy_info->proxy_list().Equals(expected_proxies_)) {
    Fail(
        u"The first saved proxy is not the effective route, or failed "
        u"recently. No location request sent.");
    return;
  }
  auto request = std::make_unique<network::ResourceRequest>();
  request->url = endpoint_;
  request->load_flags = net::LOAD_DISABLE_CACHE;
  request->credentials_mode = network::mojom::CredentialsMode::kOmit;
  request->redirect_mode = network::mojom::RedirectMode::kError;
  request->do_not_prompt_for_login = true;
  constexpr auto annotation = net::DefineNetworkTrafficAnnotation(
      "profile_dialog_proxy_geolocation", R"(
        semantics {
          sender: "Profile settings dialog"
          description:
            "On explicit confirmation, looks up the configured proxy exit's "
            "approximate location. Results require Apply and Save."
          trigger: "User confirms Detect location from proxy notice."
          data: "Proxy exit IP and ordinary HTTP/TLS request metadata; no "
                "cookies, profile name, coordinates, or proxy credentials "
                "are sent to the geolocation service."
          destination: OTHER
          destination_other: "https://ipinfo.io/json"
        }
        policy {
          cookies_allowed: NO
          setting: "Only runs after the user presses Detect and Continue."
          policy_exception_justification: "User-initiated diagnostic action."
        })");
  loader_ = network::SimpleURLLoader::Create(std::move(request), annotation);
  // No retries. Redirects are errors. The outer timer includes proxy lookup.
  loader_->SetTimeoutDuration(base::Seconds(10));
  loader_->DownloadToString(profile_->GetDefaultStoragePartition()
                                ->GetURLLoaderFactoryForBrowserProcess()
                                .get(),
                            base::BindOnce(&ProxyLocationRequest::OnDownloaded,
                                           weak_factory_.GetWeakPtr()),
                            kMaxProxyGeolocationBytes);
}

void ProxyLocationRequest::OnDownloaded(std::optional<std::string> body) {
  if (loader_->NetError() != net::OK || !body) {
    Fail(u"Proxy location request failed: " +
         base::UTF8ToUTF16(net::ErrorToShortString(loader_->NetError())));
    return;
  }
  const auto* response = loader_->ResponseInfo();
  if (!response || response->proxy_chain != expected_proxies_.First()) {
    Fail(u"The first saved proxy did not answer. Location not detected.");
    return;
  }
  auto result = ParseProxyLocation(*body);
  if (!result) {
    Fail(
        u"Bad location reply: expected country, region, city, timezone and "
        u"valid coordinates.");
    return;
  }
  Finish(std::move(result), {});
}

void ProxyLocationRequest::OnProfileWillBeDestroyed(Profile* profile) {
  Fail(u"Profile closed. Detection canceled.");
}

void ProxyLocationRequest::Fail(std::u16string message) {
  Finish(std::nullopt, std::move(message));
}

void ProxyLocationRequest::Finish(std::optional<ProxyLocation> result,
                                  std::u16string error) {
  timeout_.Stop();
  receiver_.reset();
  loader_.reset();
  pref_changes_.RemoveAll();
  observation_.Reset();
  profile_ = nullptr;
  weak_factory_.InvalidateWeakPtrs();
  if (callback_) {
    std::move(callback_).Run(std::move(result), std::move(error));
  }
}

}  // namespace profile_dialog
