// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/net/profile_http_proxy.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "base/base64.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "components/os_crypt/async/browser/os_crypt_async.h"
#include "components/os_crypt/async/common/encryptor.h"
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

// Chrome's proxy config parser ignores this key. Keeping the encrypted blob in
// the user proxy dictionary binds it atomically to the endpoint and setting
// owner; it is not part of the proxy rules sent to the network service.
constexpr char kWorkspaceAuth[] = "workspace_encrypted_auth";
constexpr char kWorkspaceBypass[] = "<-loopback>";
constexpr char16_t kInvalidProxy[] =
    u"General tab: use host:port or host:port:username:password.";
constexpr char16_t kEncryptionUnavailable[] =
    u"General tab: proxy password encryption is unavailable.";

std::string WorkspaceEndpoint(const base::DictValue& config) {
  const ProxyConfigDictionary proxy(config.Clone());
  ProxyPrefs::ProxyMode mode;
  std::string bypass;
  std::string endpoint;
  if (!proxy.GetMode(&mode) || mode != ProxyPrefs::MODE_FIXED_SERVERS ||
      !proxy.GetBypassList(&bypass) || bypass != kWorkspaceBypass ||
      !proxy.GetProxyServer(&endpoint)) {
    return {};
  }
  return endpoint;
}

const std::string* MatchingCiphertext(const Profile& profile,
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
  if (WorkspaceEndpoint(config) !=
      net::HostPortPair::FromSchemeHostPort(challenge.challenger).ToString()) {
    return nullptr;
  }
  return config.FindString(kWorkspaceAuth);
}

std::optional<std::string> Decrypt(const os_crypt_async::Encryptor& encryptor,
                                   const std::string& ciphertext) {
  auto bytes = base::Base64Decode(ciphertext);
  return bytes && !bytes->empty() ? encryptor.DecryptData(*bytes)
                                  : std::nullopt;
}

}  // namespace

std::u16string Parse(std::u16string_view text,
                     const os_crypt_async::Encryptor& encryptor,
                     base::DictValue* config) {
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

  std::optional<std::vector<uint8_t>> ciphertext;
  if (port_end != std::string_view::npos) {
    const auto auth = port_and_auth.substr(port_end + 1);
    const size_t separator = auth.find(':');
    if (separator == 0 || separator == std::string_view::npos ||
        separator + 1 == auth.size() ||
        std::ranges::any_of(
            auth, [](unsigned char c) { return c < 0x20 || c == 0x7f; })) {
      return kInvalidProxy;
    }
    if (!encryptor.IsEncryptionAvailable()) {
      return kEncryptionUnavailable;
    }
    if (config) {
      ciphertext = encryptor.EncryptString(std::string(auth));
      if (!ciphertext || ciphertext->empty()) {
        return kEncryptionUnavailable;
      }
    }
  }

  if (config) {
    // A single HTTP proxy, no DIRECT fallback and no implicit loopback bypass.
    *config = ProxyConfigDictionary::CreateFixedServers(
        server.host_port_pair().ToString(), kWorkspaceBypass);
    if (ciphertext) {
      config->Set(kWorkspaceAuth, base::Base64Encode(*ciphertext));
    }
  }
  return {};
}

bool Read(const PrefService& prefs,
          const os_crypt_async::Encryptor& encryptor,
          std::u16string& text) {
  const auto* user_value = prefs.GetUserPrefValue(proxy_config::prefs::kProxy);
  if (!user_value || !user_value->is_dict()) {
    return true;
  }
  const auto& config = user_value->GetDict();
  const auto endpoint = WorkspaceEndpoint(config);
  text = base::UTF8ToUTF16(endpoint);
  if (const auto* ciphertext = config.FindString(kWorkspaceAuth);
      !endpoint.empty() && ciphertext) {
    auto plaintext = Decrypt(encryptor, *ciphertext);
    if (!plaintext) {
      return false;
    }
    text += u":" + base::UTF8ToUTF16(*plaintext);
  }
  return true;
}

bool IsActive(const PrefService& prefs) {
  const auto* pref = prefs.FindPreference(proxy_config::prefs::kProxy);
  return pref && pref->IsUserControlled() &&
         !WorkspaceEndpoint(pref->GetValue()->GetDict()).empty();
}

void Save(Profile& profile, base::DictValue config) {
  PrefService& prefs = *profile.GetPrefs();
  const auto* previous = prefs.GetUserPrefValue(proxy_config::prefs::kProxy);
  if (previous && previous->is_dict() && previous->GetDict() != config) {
    const auto& previous_config = previous->GetDict();
    const auto endpoint = WorkspaceEndpoint(previous_config);
    if (!endpoint.empty() && previous_config.FindString(kWorkspaceAuth)) {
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
    content::LoginDelegate::LoginAuthRequiredCallback callback) {
  const auto* ciphertext = MatchingCiphertext(profile, challenge);
  if (!ciphertext) {
    return false;
  }
  if (!first_auth_attempt) {
    std::move(callback).Run(std::nullopt);
    return true;
  }
  g_browser_process->os_crypt_async()->GetInstance(base::BindOnce(
      [](base::WeakPtr<Profile> profile, net::AuthChallengeInfo challenge,
         std::string ciphertext,
         content::LoginDelegate::LoginAuthRequiredCallback callback,
         scoped_refptr<os_crypt_async::Encryptor> encryptor) {
        std::optional<net::AuthCredentials> credentials;
        const auto* current =
            profile ? MatchingCiphertext(*profile, challenge) : nullptr;
        if (current && *current == ciphertext) {
          if (auto auth = Decrypt(*encryptor, ciphertext)) {
            const size_t separator = auth->find(':');
            if (separator != std::string::npos) {
              credentials.emplace(
                  base::UTF8ToUTF16(auth->substr(0, separator)),
                  base::UTF8ToUTF16(auth->substr(separator + 1)));
            }
          }
        }
        std::move(callback).Run(credentials);
      },
      profile.GetWeakPtr(), challenge, *ciphertext, std::move(callback)));
  return true;
}

}  // namespace profile_http_proxy
