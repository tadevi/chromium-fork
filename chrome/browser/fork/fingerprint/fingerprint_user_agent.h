// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_FORK_FINGERPRINT_FINGERPRINT_USER_AGENT_H_
#define CHROME_BROWSER_FORK_FINGERPRINT_FINGERPRINT_USER_AGENT_H_

#include "base/functional/callback_forward.h"

class PrefService;

namespace content {
class BrowserContext;
}  // namespace content

namespace fingerprint_settings {

// Makes |browser_context| report the User-Agent saved in its fingerprint
// settings. The value is resolved once, the first time it is read after
// |get_prefs| returns initialized prefs, and stays fixed for the lifetime of
// the context so that renderers and network contexts never disagree.
void InstallUserAgentOverride(
    content::BrowserContext* browser_context,
    base::RepeatingCallback<const PrefService*()> get_prefs);

}  // namespace fingerprint_settings

#endif  // CHROME_BROWSER_FORK_FINGERPRINT_FINGERPRINT_USER_AGENT_H_
