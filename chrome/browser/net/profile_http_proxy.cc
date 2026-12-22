// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/net/profile_http_proxy.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "chrome/browser/profiles/profile.h"
#include "components/prefs/pref_service.h"
#include "components/proxy_config/proxy_config_dictionary.h"
#include "components/proxy_config/proxy_config_pref_names.h"
#include "content/public/browser/storage_partition.h"
#include "net/base/auth.h"
#include "net/base/host_port_pair.h"
#include "net/base/proxy_server.h"
#include "services/network/public/mojom/clear_data_filter.mojom.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/scheme_host_port.h"
#include "url/url_constants.h"

namespace profile_http_proxy {
namespace {

// Chrome's proxy config parser ignores this key. Keeping the credentials in
// the user proxy dictionary binds them to the endpoint and setting owner;
// they are not part of the proxy rules sent to the network service.
// Keep the stored key unchanged for saved proxy logins.
constexpr char kProfileProxyAuth[] = "workspace_auth";
constexpr char kProfileProxyBypass[] = "<-loopback>";
constexpr char16_t kInvalidProxy[] =
    u"General tab: use host:port or host:port:username:password.";

size_t AuthSeparator(std::string_view auth) {
  const size_t separator = auth.find(':');
  if (separator == 0 || separator == std::string_view::npos ||
      separator + 1 == auth.size() ||
      std::ranges::any_of(
          auth, [](unsigned char c) { return c < 0x20 || c == 0x7f; })) {
    return std::string_view::npos;
  }
  return separator;
}

std::string ProfileProxyEndpoint(const base::DictValue& config) {
  const ProxyConfigDictionary proxy(config.Clone());
  ProxyPrefs::ProxyMode mode;
  std::string bypass;
  std::string endpoint;
  if (!proxy.GetMode(&mode) || mode != ProxyPrefs::MODE_FIXED_SERVERS ||
      !proxy.GetBypassList(&bypass) || bypass != kProfileProxyBypass ||
      !proxy.GetProxyServer(&endpoint)) {
    return {};
  }
  return endpoint;
}

const std::string* MatchingAuth(const Profile& profile,
                                const net::AuthChallengeInfo& challenge) {
  if (!challenge.is_proxy ||
      challenge.challenger.scheme() != url::kHttpScheme) {
    return nullptr;
  }
  const PrefService& prefs = *profile.GetPrefs();
  const auto* pref = prefs.FindPreference(proxy_config::prefs::kProxy);
  if (!pref || !pref->IsUserControlled()) {
    return nullptr;
  }
  const auto& config = pref->GetValue()->GetDict();
  if (ProfileProxyEndpoint(config) !=
      net::HostPortPair::FromSchemeHostPort(challenge.challenger).ToString()) {
    return nullptr;
  }
  return config.FindString(kProfileProxyAuth);
}

}  // namespace

std::u16string Parse(std::u16string_view text, base::DictValue* config) {
  if (text.empty()) {
    if (config) {
      *config = ProxyConfigDictionary::CreateSystem();
    }
    return {};
  }

  const std::string utf8 = base::UTF16ToUTF8(text);
  std::string_view input(utf8);
  if (base::StartsWith(input, "http://",
                       base::CompareCase::INSENSITIVE_ASCII)) {
    input.remove_prefix(7);
  } else if (base::StartsWith(input, "socks",
                              base::CompareCase::INSENSITIVE_ASCII) &&
             input.find(':') == input.find("://") &&
             input.find(':') != std::string_view::npos) {
    return u"General tab: SOCKS proxies and SOCKS credentials are not "
           u"supported.";
  }

  // Bracketed IPv6 literals may contain colons within the host.
  const size_t host_end =
      input.find(':', input.starts_with('[') ? input.find(']') : 0);
  if (host_end == std::string_view::npos) {
    return kInvalidProxy;
  }
  const auto host = input.substr(0, host_end);
  const auto port_and_auth = input.substr(host_end + 1);
  const size_t port_end = port_and_auth.find(':');
  const auto port = port_and_auth.substr(0, port_end);
  unsigned port_number;
  if (host.empty() ||
      host.find_first_of(" /\\@?#%,;=\t\r\n") != std::string_view::npos ||
      !std::ranges::all_of(port, base::IsAsciiDigit<char>) ||
      !base::StringToUint(port, &port_number) || port_number == 0 ||
      port_number > 65535) {
    return kInvalidProxy;
  }
  const auto server = net::ProxyServer::FromSchemeHostAndPort(
      net::ProxyServer::SCHEME_HTTP, host, static_cast<uint16_t>(port_number));
  if (!server.is_valid()) {
    return kInvalidProxy;
  }

  std::string_view auth;
  if (port_end != std::string_view::npos) {
    auth = port_and_auth.substr(port_end + 1);
    if (AuthSeparator(auth) == std::string_view::npos) {
      return kInvalidProxy;
    }
  }

  if (config) {
    // A single HTTP proxy, no DIRECT fallback and no implicit loopback bypass.
    *config = ProxyConfigDictionary::CreateFixedServers(
        server.host_port_pair().ToString(), kProfileProxyBypass);
    if (!auth.empty()) {
      config->Set(kProfileProxyAuth, auth);
    }
  }
  return {};
}

std::u16string Read(const PrefService& prefs) {
  const auto* user_value = prefs.GetUserPrefValue(proxy_config::prefs::kProxy);
  if (!user_value || !user_value->is_dict()) {
    return {};
  }
  const auto& config = user_value->GetDict();
  const auto endpoint = ProfileProxyEndpoint(config);
  auto text = base::UTF8ToUTF16(endpoint);
  if (const auto* auth = config.FindString(kProfileProxyAuth);
      !endpoint.empty() && auth) {
    text += u":" + base::UTF8ToUTF16(*auth);
  }
  return text;
}

bool IsActive(const PrefService& prefs) {
  const auto* pref = prefs.FindPreference(proxy_config::prefs::kProxy);
  return pref && pref->IsUserControlled() &&
         !ProfileProxyEndpoint(pref->GetValue()->GetDict()).empty();
}

void Save(Profile& profile, base::DictValue config) {
  PrefService& prefs = *profile.GetPrefs();
  const auto* previous = prefs.GetUserPrefValue(proxy_config::prefs::kProxy);
  if (previous && previous->is_dict() && previous->GetDict() != config) {
    const auto& previous_config = previous->GetDict();
    const auto endpoint = ProfileProxyEndpoint(previous_config);
    if (!endpoint.empty() && previous_config.FindString(kProfileProxyAuth)) {
      const auto origin = url::Origin::Create(GURL("http://" + endpoint));
      profile.ForEachLoadedStoragePartition(
          [&](content::StoragePartition* partition) {
            auto filter = network::mojom::ClearDataFilter::New();
            filter->type =
                network::mojom::ClearDataFilter::Type::DELETE_MATCHES;
            filter->origins.push_back(origin);
            partition->GetNetworkContext()->ClearHttpAuthCache(
                base::Time(), base::Time::Max(), std::move(filter),
                base::DoNothing());
          });
    }
  }
  prefs.SetDict(proxy_config::prefs::kProxy, std::move(config));
}

bool MaybeRespondToAuth(
    Profile& profile,
    const net::AuthChallengeInfo& challenge,
    bool first_auth_attempt,
    content::LoginDelegate::LoginAuthRequiredCallback& callback) {
  const auto* auth = MatchingAuth(profile, challenge);
  if (!auth) {
    return false;
  }

  std::optional<net::AuthCredentials> credentials;
  if (first_auth_attempt) {
    const std::string_view text(*auth);
    const size_t separator = AuthSeparator(text);
    if (separator != std::string_view::npos) {
      credentials.emplace(base::UTF8ToUTF16(text.substr(0, separator)),
                          base::UTF8ToUTF16(text.substr(separator + 1)));
    }
  }
  std::move(callback).Run(credentials);
  return true;
}

}  // namespace profile_http_proxy
