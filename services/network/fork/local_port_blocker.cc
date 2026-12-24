// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/network/fork/local_port_blocker.h"

#include <algorithm>

#include "net/base/ip_address.h"
#include "net/base/url_util.h"
#include "services/network/public/cpp/ip_address_space_util.h"
#include "services/network/public/mojom/ip_address_space.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/scheme_host_port.h"

namespace network {

namespace {

bool IsKnownLocalUrl(const GURL& url) {
  if (net::IsLocalhost(url) || url.DomainIs("local")) {
    return true;
  }
  net::IPAddress address;
  if (!address.AssignFromIPLiteral(url.HostNoBracketsPiece())) {
    return false;
  }
  const auto space = IPAddressToIPAddressSpace(address);
  return space == mojom::IPAddressSpace::kLocal ||
         space == mojom::IPAddressSpace::kLoopback;
}

bool IsNonLocalWebInitiator(const std::optional<url::Origin>& origin) {
  if (!origin) {
    // Browser-initiated requests (including typing a URL) have no initiator.
    return false;
  }
  const auto& tuple = origin->GetTupleOrPrecursorTupleIfOpaque();
  if (!tuple.IsValid()) {
    return true;
  }
  const GURL url = tuple.GetURL();
  return url.SchemeIsHTTPOrHTTPS() && !IsKnownLocalUrl(url);
}

}  // namespace

bool ShouldBlockLocalPortRequest(
    const std::vector<net::HostPortPair>& exceptions,
    const GURL& url,
    const std::optional<url::Origin>& initiator) {
  if (!(url.SchemeIsHTTPOrHTTPS() || url.SchemeIsWSOrWSS()) ||
      !IsNonLocalWebInitiator(initiator) || !IsKnownLocalUrl(url)) {
    return false;
  }
  const auto destination = net::HostPortPair::FromURL(url);
  return !std::ranges::any_of(exceptions, [&](const auto& rule) {
    return rule.port() == destination.port() &&
           (rule.host().empty() || rule.host() == destination.host());
  });
}

}  // namespace network
