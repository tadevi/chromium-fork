// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/fork/proxy/profile_http_proxy.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "chrome/browser/profiles/profile.h"
#include "components/prefs/pref_service.h"
#include "components/proxy_config/proxy_config_dictionary.h"
#include "components/proxy_config/proxy_config_pref_names.h"
#include "content/public/browser/storage_partition.h"
#include "net/base/auth.h"
#include "net/base/host_port_pair.h"
#include "net/base/proxy_server.h"
#include "net/base/proxy_string_util.h"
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
// Holds a dictionary from each proxy, spelled as in the proxy rules, to its
// "username:password". Profiles saved before proxy lists hold the login of
// their only proxy as a string. Keep the stored key unchanged for those.
constexpr char kProfileProxyAuth[] = "workspace_auth";
constexpr char kProfileProxyBypass[] = "<-loopback>";
constexpr std::u16string_view kInvalidProxy =
    u"use host:port or host:port:username:password.";
constexpr std::u16string_view kInvalidScheme =
    u"use http://, https:// or socks5://, or no prefix for HTTP.";
constexpr std::u16string_view kSocksLogin =
    u"SOCKS5 proxies with a username and password are not supported.";
constexpr std::u16string_view kDuplicateProxy =
    u"this proxy is already listed.";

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

// The profile's proxies in fallback order, spelled as in the proxy rules. Empty
// when `config` was not saved by the profile dialog.
std::vector<std::string> ProfileProxies(const base::DictValue& config) {
  const ProxyConfigDictionary proxy(config.Clone());
  ProxyPrefs::ProxyMode mode;
  std::string bypass;
  std::string servers;
  if (!proxy.GetMode(&mode) || mode != ProxyPrefs::MODE_FIXED_SERVERS ||
      !proxy.GetBypassList(&bypass) || bypass != kProfileProxyBypass ||
      !proxy.GetProxyServer(&servers)) {
    return {};
  }
  return base::SplitString(servers, ",", base::TRIM_WHITESPACE,
                           base::SPLIT_WANT_NONEMPTY);
}

// `proxy` must be one of ProfileProxies(config).
const std::string* FindAuth(const base::DictValue& config,
                            std::string_view proxy) {
  const auto* auth = config.Find(kProfileProxyAuth);
  if (!auth) {
    return nullptr;
  }
  return auth->is_dict() ? auth->GetDict().FindString(proxy)
                         : auth->GetIfString();
}

const std::string* MatchingAuth(const Profile& profile,
                                const net::AuthChallengeInfo& challenge) {
  const auto& challenger = challenge.challenger;
  if (!challenge.is_proxy || !challenger.IsValid()) {
    return nullptr;
  }
  const PrefService& prefs = *profile.GetPrefs();
  const auto* pref = prefs.FindPreference(proxy_config::prefs::kProxy);
  if (!pref || !pref->IsUserControlled()) {
    return nullptr;
  }
  const auto& config = pref->GetValue()->GetDict();
  // Only HTTP and HTTPS proxies send challenges.
  const std::string proxy = net::ProxyServerToProxyUri(net::ProxyServer(
      challenger.scheme() == url::kHttpsScheme ? net::ProxyServer::SCHEME_HTTPS
                                               : net::ProxyServer::SCHEME_HTTP,
      net::HostPortPair::FromSchemeHostPort(challenger)));
  return std::ranges::contains(ProfileProxies(config), proxy)
             ? FindAuth(config, proxy)
             : nullptr;
}

struct ParsedProxy {
  // Spelled as in the proxy rules.
  std::string proxy;
  // Points into the parsed line. Empty without credentials.
  std::string_view auth;
};

base::expected<ParsedProxy, std::u16string_view> ParseLine(
    std::string_view input) {
  auto scheme = net::ProxyServer::SCHEME_HTTP;
  if (const size_t scheme_end = input.find("://");
      scheme_end != std::string_view::npos && scheme_end == input.find(':')) {
    scheme = net::GetSchemeFromUriScheme(input.substr(0, scheme_end));
    if (scheme != net::ProxyServer::SCHEME_HTTP &&
        scheme != net::ProxyServer::SCHEME_HTTPS &&
        scheme != net::ProxyServer::SCHEME_SOCKS5) {
      return base::unexpected(kInvalidScheme);
    }
    input.remove_prefix(scheme_end + 3);
  }

  // Bracketed IPv6 literals may contain colons within the host.
  const size_t host_end =
      input.find(':', input.starts_with('[') ? input.find(']') : 0);
  if (host_end == std::string_view::npos) {
    return base::unexpected(kInvalidProxy);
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
    return base::unexpected(kInvalidProxy);
  }
  const auto server = net::ProxyServer::FromSchemeHostAndPort(
      scheme, host, static_cast<uint16_t>(port_number));
  if (!server.is_valid()) {
    return base::unexpected(kInvalidProxy);
  }

  std::string_view auth;
  if (port_end != std::string_view::npos) {
    auth = port_and_auth.substr(port_end + 1);
    if (AuthSeparator(auth) == std::string_view::npos) {
      return base::unexpected(kInvalidProxy);
    }
    if (server.is_socks()) {
      return base::unexpected(kSocksLogin);
    }
  }
  return ParsedProxy{net::ProxyServerToProxyUri(server), auth};
}

}  // namespace

std::u16string Parse(std::u16string_view text, base::DictValue* config) {
  const std::string utf8 = base::UTF16ToUTF8(text);
  std::vector<std::string> proxies;
  base::DictValue logins;
  int line_number = 0;
  for (std::string_view line : base::SplitStringPiece(
           utf8, "\n", base::TRIM_WHITESPACE, base::SPLIT_WANT_ALL)) {
    ++line_number;
    if (line.empty()) {
      continue;
    }
    auto parsed = ParseLine(line);
    if (parsed.has_value() && std::ranges::contains(proxies, parsed->proxy)) {
      parsed = base::unexpected(kDuplicateProxy);
    }
    if (!parsed.has_value()) {
      return base::StrCat({u"Proxy tab, line ",
                           base::NumberToString16(line_number), u": ",
                           parsed.error()});
    }
    if (!parsed->auth.empty()) {
      logins.Set(parsed->proxy, parsed->auth);
    }
    proxies.push_back(std::move(parsed->proxy));
  }

  if (config) {
    if (proxies.empty()) {
      *config = ProxyConfigDictionary::CreateSystem();
      return {};
    }
    // Chrome moves to the next proxy when one cannot be reached. There is no
    // DIRECT fallback and no implicit loopback bypass.
    *config = ProxyConfigDictionary::CreateFixedServers(
        base::JoinString(proxies, ","), kProfileProxyBypass);
    if (!logins.empty()) {
      config->Set(kProfileProxyAuth, std::move(logins));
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
  std::string text;
  for (const auto& proxy : ProfileProxies(config)) {
    if (!text.empty()) {
      text += '\n';
    }
    text += proxy;
    if (const auto* auth = FindAuth(config, proxy)) {
      base::StrAppend(&text, {":", *auth});
    }
  }
  return base::UTF8ToUTF16(text);
}

bool IsActive(const PrefService& prefs) {
  const auto* pref = prefs.FindPreference(proxy_config::prefs::kProxy);
  return pref && pref->IsUserControlled() &&
         !ProfileProxies(pref->GetValue()->GetDict()).empty();
}

void Save(Profile& profile, base::DictValue config) {
  PrefService& prefs = *profile.GetPrefs();
  const auto* previous = prefs.GetUserPrefValue(proxy_config::prefs::kProxy);
  if (previous && previous->is_dict() && previous->GetDict() != config) {
    const auto& previous_config = previous->GetDict();
    std::vector<url::Origin> origins;
    for (const auto& proxy : ProfileProxies(previous_config)) {
      if (FindAuth(previous_config, proxy)) {
        origins.push_back(url::Origin::Create(
            GURL(proxy.contains("://") ? proxy : "http://" + proxy)));
      }
    }
    if (!origins.empty()) {
      profile.ForEachLoadedStoragePartition(
          [&](content::StoragePartition* partition) {
            auto filter = network::mojom::ClearDataFilter::New();
            filter->type =
                network::mojom::ClearDataFilter::Type::DELETE_MATCHES;
            filter->origins = origins;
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
