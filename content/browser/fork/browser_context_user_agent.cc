// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/public/browser/fork/browser_context_user_agent.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/callback.h"
#include "base/supports_user_data.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/common/content_client.h"
#include "third_party/blink/public/common/user_agent/user_agent_metadata.h"

namespace content {

namespace {

constexpr int kUserAgentOverrideProviderKey = 0;

class UserAgentOverrideProviderData : public base::SupportsUserData::Data {
 public:
  explicit UserAgentOverrideProviderData(
      base::RepeatingCallback<std::optional<std::string>()> callback)
      : callback(std::move(callback)) {}

  const base::RepeatingCallback<std::optional<std::string>()> callback;
};

}  // namespace

void SetBrowserContextUserAgentOverrideProvider(
    BrowserContext* browser_context,
    base::RepeatingCallback<std::optional<std::string>()> provider) {
  browser_context->SetUserData(
      &kUserAgentOverrideProviderKey,
      std::make_unique<UserAgentOverrideProviderData>(std::move(provider)));
}

std::optional<std::string> GetBrowserContextUserAgentOverride(
    BrowserContext* browser_context) {
  if (!browser_context) {
    return std::nullopt;
  }
  auto* data = static_cast<UserAgentOverrideProviderData*>(
      browser_context->GetUserData(&kUserAgentOverrideProviderKey));
  return data ? data->callback.Run() : std::nullopt;
}

std::string GetBrowserContextUserAgent(BrowserContext* browser_context) {
  if (auto override = GetBrowserContextUserAgentOverride(browser_context)) {
    return std::move(*override);
  }
  return GetContentClient()->browser()->GetUserAgent();
}

blink::UserAgentMetadata GetBrowserContextUserAgentMetadata(
    BrowserContext* browser_context) {
  if (GetBrowserContextUserAgentOverride(browser_context)) {
    return blink::UserAgentMetadata();
  }
  return GetContentClient()->browser()->GetUserAgentMetadata();
}

}  // namespace content
