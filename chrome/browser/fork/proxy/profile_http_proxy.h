// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_FORK_PROXY_PROFILE_HTTP_PROXY_H_
#define CHROME_BROWSER_FORK_PROXY_PROFILE_HTTP_PROXY_H_

#include <string>
#include <string_view>

#include "base/containers/flat_map.h"
#include "base/values.h"
#include "content/public/browser/login_delegate.h"
#include "net/base/auth.h"

class PrefService;
class Profile;

namespace net {
class AuthChallengeInfo;
}

namespace profile_http_proxy {

// Parses one [scheme://]host:port[:username:password] proxy per line, in
// fallback order. The scheme is http (default), https or socks5. Each may have
// a login; a SOCKS5 username and password are at most 255 bytes each.
// Returns a validation message, or an empty string on success. If `config` is
// supplied, also builds the proxy pref with any credentials in plain text.
std::u16string Parse(std::u16string_view text,
                     base::DictValue* config = nullptr);

// Reads the user's own proxy setting in the format Parse() accepts, even when a
// higher-priority proxy is active.
std::u16string Read(const PrefService& prefs);

// The SOCKS5 logins of the user's proxy setting, keyed by the proxy's
// host:port, for NetworkContextParams::fork_socks5_logins. Empty when the
// setting is not the user's.
base::flat_map<std::string, net::AuthCredentials> Socks5Logins(
    const PrefService& prefs);

// Returns whether the profile proxy list is the active baseline setting.
bool IsActive(const PrefService& prefs);

// Replaces the user setting and clears cached credentials for the old proxies.
void Save(Profile& profile, base::DictValue config);

// Runs `callback` synchronously and returns true if the profile proxy handles
// this challenge (including a rejected retry). Otherwise leaves `callback`
// intact.
bool MaybeRespondToAuth(
    Profile& profile,
    const net::AuthChallengeInfo& challenge,
    bool first_auth_attempt,
    content::LoginDelegate::LoginAuthRequiredCallback& callback);

}  // namespace profile_http_proxy

#endif  // CHROME_BROWSER_FORK_PROXY_PROFILE_HTTP_PROXY_H_
