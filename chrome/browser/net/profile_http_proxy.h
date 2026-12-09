// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_NET_PROFILE_HTTP_PROXY_H_
#define CHROME_BROWSER_NET_PROFILE_HTTP_PROXY_H_

#include <string>
#include <string_view>

#include "base/values.h"
#include "content/public/browser/login_delegate.h"

class PrefService;
class Profile;

namespace net {
class AuthChallengeInfo;
}

namespace os_crypt_async {
class Encryptor;
}

namespace profile_http_proxy {

// Returns a validation message, or an empty string on success. If `config` is
// supplied, also builds the proxy pref, encrypting any credentials with
// OSCrypt.
std::u16string Parse(std::u16string_view text,
                     const os_crypt_async::Encryptor& encryptor,
                     base::DictValue* config = nullptr);

// Reads the user's workspace setting, even when a higher-priority proxy is
// active. Returns false if the stored credentials cannot be decrypted.
bool Read(const PrefService& prefs,
          const os_crypt_async::Encryptor& encryptor,
          std::u16string& text);

// Returns whether the workspace HTTP proxy is the active baseline setting.
bool IsActive(const PrefService& prefs);

// Replaces the user setting and clears cached credentials for the old proxy.
void Save(Profile& profile, base::DictValue config);

// Returns true if the workspace handled this challenge (including a rejected
// retry). Otherwise leave authentication to the normal browser flow.
bool MaybeRespondToAuth(
    Profile& profile,
    const net::AuthChallengeInfo& challenge,
    bool first_auth_attempt,
    content::LoginDelegate::LoginAuthRequiredCallback callback);

}  // namespace profile_http_proxy

#endif  // CHROME_BROWSER_NET_PROFILE_HTTP_PROXY_H_
