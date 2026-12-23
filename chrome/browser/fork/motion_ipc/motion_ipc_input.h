// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license in LICENSE.
#ifndef CHROME_BROWSER_FORK_MOTION_IPC_MOTION_IPC_INPUT_H_
#define CHROME_BROWSER_FORK_MOTION_IPC_MOTION_IPC_INPUT_H_
#include <map>
#include <string>
#include "base/memory/weak_ptr.h"
#include "base/values.h"
#include "content/public/browser/web_contents.h"
#include "third_party/blink/public/common/input/web_keyboard_event.h"
namespace content { class RenderWidgetHostImpl; }
namespace motion_ipc {
class Input {
 public:
  explicit Input(content::WebContents* contents);
  ~Input();
  std::string Dispatch(const std::string& method, const base::DictValue& params);
  void Reset();
 private:
  std::string Key(content::RenderWidgetHostImpl* host,
                  const base::DictValue& params, int modifiers);
  base::WeakPtr<content::WebContents> contents_;
  struct PressedKey {
    base::WeakPtr<content::RenderWidgetHostImpl> target;
    blink::WebKeyboardEvent event;
  };
  std::map<int, PressedKey> keys_;
  int buttons_ = 0;
  float x_ = 0;
  float y_ = 0;
};
}  // namespace motion_ipc
#endif
