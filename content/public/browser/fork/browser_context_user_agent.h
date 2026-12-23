// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_PUBLIC_BROWSER_FORK_BROWSER_CONTEXT_USER_AGENT_H_
#define CONTENT_PUBLIC_BROWSER_FORK_BROWSER_CONTEXT_USER_AGENT_H_

#include <optional>
#include <string>

#include "base/functional/callback_forward.h"
#include "content/common/content_export.h"

namespace blink {
struct UserAgentMetadata;
}  // namespace blink

namespace content {

class BrowserContext;

// Registers a provider for a context's custom default user agent. The provider
// must keep the resolved value stable for existing renderers and network
// contexts, and is only called on the context's owning sequence.
CONTENT_EXPORT void SetBrowserContextUserAgentOverrideProvider(
    BrowserContext* browser_context,
    base::RepeatingCallback<std::optional<std::string>()> provider);

CONTENT_EXPORT std::optional<std::string> GetBrowserContextUserAgentOverride(
    BrowserContext* browser_context);

// Falls back to the embedder's default if there is no custom user agent.
CONTENT_EXPORT std::string GetBrowserContextUserAgent(
    BrowserContext* browser_context);

// Returns blank metadata for a custom user agent, otherwise the embedder's
// default metadata. Callers emitting headers should omit default UA hints
// entirely if GetBrowserContextUserAgentOverride() returns a value.
CONTENT_EXPORT blink::UserAgentMetadata GetBrowserContextUserAgentMetadata(
    BrowserContext* browser_context);

}  // namespace content

#endif  // CONTENT_PUBLIC_BROWSER_FORK_BROWSER_CONTEXT_USER_AGENT_H_
