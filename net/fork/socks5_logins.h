// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_FORK_SOCKS5_LOGINS_H_
#define NET_FORK_SOCKS5_LOGINS_H_

#include <string>

#include "base/containers/flat_map.h"
#include "base/memory/ref_counted.h"
#include "net/base/auth.h"
#include "net/base/net_export.h"

namespace net {

class HostPortPair;

namespace fork {

// Username/password logins (RFC 1929) for the SOCKS5 proxies of one network
// context, keyed by the proxy's host:port as HostPortPair::ToString() spells
// it. The context's HTTP sessions share one instance through
// HttpNetworkSessionParams, so a change reaches new connections at once. Use
// on the network thread only.
class NET_EXPORT Socks5Logins : public base::RefCountedThreadSafe<Socks5Logins> {
 public:
  Socks5Logins();
  Socks5Logins(const Socks5Logins&) = delete;
  Socks5Logins& operator=(const Socks5Logins&) = delete;

  // Replaces every login. Drops entries whose key is not host:port, or whose
  // username or password is empty or longer than 255 bytes in UTF-8, since
  // RFC 1929 cannot send those.
  void Set(const base::flat_map<std::string, AuthCredentials>& logins);

  // Returns the login for `proxy`, or null if it has none.
  const AuthCredentials* Find(const HostPortPair& proxy) const;

 private:
  friend class base::RefCountedThreadSafe<Socks5Logins>;
  ~Socks5Logins();

  base::flat_map<std::string, AuthCredentials> logins_;
};

}  // namespace fork
}  // namespace net

#endif  // NET_FORK_SOCKS5_LOGINS_H_
