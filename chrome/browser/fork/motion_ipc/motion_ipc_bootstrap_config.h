// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license in LICENSE.
#ifndef CHROME_BROWSER_FORK_MOTION_IPC_MOTION_IPC_BOOTSTRAP_CONFIG_H_
#define CHROME_BROWSER_FORK_MOTION_IPC_MOTION_IPC_BOOTSTRAP_CONFIG_H_
#include <optional>
#include "base/values.h"
#include "url/gurl.h"
namespace motion_ipc {
// Only fixed extension bootstrap failures may cross the native host boundary.
inline bool BootstrapFailure(const std::string& code) {
  return code == "worker-protocol-mismatch" || code == "worker-bootstrap-failed" ||
      code == "worker-anchor-missing" || code == "worker-workspace-recovery-failed" ||
      code == "worker-socket-open-timeout";
}
inline std::optional<std::string> BootstrapFailure(const base::DictValue& reply) {
  const auto* error = reply.FindString("error");
  if (reply.size() != 2 || reply.FindBool("ready") != false || !error || !BootstrapFailure(*error))
    return std::nullopt;
  return *error;
}
// Exact Node muse-socks-session capability shape, not a serialized token.
inline std::optional<base::DictValue> BootstrapConfig(const base::DictValue& p) {
  const auto* mode = p.FindString("mode");
  const auto* capability = p.FindDict("capability");
  if (!mode || (*mode != "anchor" && *mode != "login") || !capability ||
      capability->size() != 2) return std::nullopt;
  const auto* url = capability->FindString("url");
  const auto* token = capability->FindString("token");
  if (!url || !token || token->size() < 32 || token->size() > 256 ||
      token->find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-.") != std::string::npos)
    return std::nullopt;
  GURL socks(*url);
  if (!socks.is_valid() || !socks.SchemeIs("http") || socks.host() != "127.0.0.1" ||
      socks.EffectiveIntPort() < 1 || !socks.has_port() || socks.path() != "/muse-socks" ||
      socks.has_username() || socks.has_password() || socks.has_query() || socks.has_ref())
    return std::nullopt;
  auto config = base::DictValue().Set("mode", *mode).Set("capability", capability->Clone());
  const auto* bridge = p.FindString("bridgeUrl");
  if (*mode == "anchor" && !bridge) return std::nullopt;
  if (bridge) {
    GURL target(*bridge);
    if (!target.is_valid() || !target.SchemeIs("ws") || target.host() != "127.0.0.1" ||
        target.EffectiveIntPort() < 1 || !target.has_port() || target.has_username() ||
        target.has_password() || target.has_ref() || target.has_query() || target.path() != "/")
      return std::nullopt;
    config.Set("bridgeUrl", *bridge);
  }
  return config;
}
}  // namespace motion_ipc
#endif
