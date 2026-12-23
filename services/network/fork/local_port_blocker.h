// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_NETWORK_FORK_LOCAL_PORT_BLOCKER_H_
#define SERVICES_NETWORK_FORK_LOCAL_PORT_BLOCKER_H_

#include <optional>
#include <vector>

#include "net/base/host_port_pair.h"

class GURL;

namespace url {
class Origin;
}  // namespace url

namespace network {

// Returns true if a web request from a non-local origin to localhost, a .local
// name or a local IP literal must be blocked before any connection is made.
// An exception with an empty host matches any local host at that port.
bool ShouldBlockLocalPortRequest(
    const std::vector<net::HostPortPair>& exceptions,
    const GURL& url,
    const std::optional<url::Origin>& initiator);

}  // namespace network

#endif  // SERVICES_NETWORK_FORK_LOCAL_PORT_BLOCKER_H_
