// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/fork/socks5_logins.h"

#include "base/strings/utf_string_conversions.h"
#include "net/base/host_port_pair.h"

namespace net::fork {
namespace {

bool FitsInOneByte(const std::u16string& text) {
  const size_t size = base::UTF16ToUTF8(text).size();
  return size > 0 && size <= 255;
}

}  // namespace

Socks5Logins::Socks5Logins() = default;
Socks5Logins::~Socks5Logins() = default;

void Socks5Logins::Set(
    const base::flat_map<std::string, AuthCredentials>& logins) {
  logins_.clear();
  for (const auto& [key, credentials] : logins) {
    const HostPortPair proxy = HostPortPair::FromString(key);
    if (proxy.host().empty() || proxy.port() == 0 ||
        !FitsInOneByte(credentials.username()) ||
        !FitsInOneByte(credentials.password())) {
      continue;
    }
    logins_.insert_or_assign(proxy.ToString(), credentials);
  }
}

const AuthCredentials* Socks5Logins::Find(const HostPortPair& proxy) const {
  const auto it = logins_.find(proxy.ToString());
  return it == logins_.end() ? nullptr : &it->second;
}

}  // namespace net::fork
