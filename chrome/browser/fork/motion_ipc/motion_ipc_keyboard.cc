// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license in LICENSE.
#include "chrome/browser/fork/motion_ipc/motion_ipc_input.h"
#include <algorithm>
#include <set>
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "components/input/native_web_keyboard_event.h"
#include "content/browser/renderer_host/render_widget_host_impl.h"
#include "third_party/blink/public/mojom/input/input_handler.mojom.h"
#include "ui/events/keycodes/dom/dom_key.h"
#include "ui/events/keycodes/dom/keycode_converter.h"
#include "ui/latency/latency_info.h"
namespace motion_ipc {
std::string Input::Key(content::RenderWidgetHostImpl* host,
                       const base::DictValue& p, int modifiers) {
  using Event = blink::WebInputEvent;
  const auto* type = p.FindString("type");
  const auto* key = p.FindString("key");
  const auto* code = p.FindString("code");
  if (!type || (*type != "keyDown" && *type != "rawKeyDown" && *type != "keyUp"))
    return "Unsupported key type";
  if (!key || !code || key->size() > 128 || code->size() > 128) return "Invalid key";
  int location = p.FindInt("location").value_or(0);
  if (location < 0 || location > 3) return "Invalid key location";
  if (location == 1) modifiers |= Event::kIsLeft;
  if (location == 2) modifiers |= Event::kIsRight;
  if (location == 3 || p.FindBool("isKeypad").value_or(false)) modifiers |= Event::kIsKeyPad;
  if (p.FindBool("autoRepeat").value_or(false)) modifiers |= Event::kIsAutoRepeat;
  bool up = *type == "keyUp";
  blink::WebKeyboardEvent event(up ? Event::Type::kKeyUp : Event::Type::kRawKeyDown,
                                modifiers, base::TimeTicks::Now());
  event.windows_key_code = p.FindInt("windowsVirtualKeyCode").value_or(0);
  event.native_key_code = p.FindInt("nativeVirtualKeyCode").value_or(0);
  event.dom_code = static_cast<int>(ui::KeycodeConverter::CodeStringToDomCode(*code));
  event.dom_key = ui::KeycodeConverter::KeyStringToDomKey(*key);
  const auto* text = p.FindString("text");
  std::u16string unicode;
  if (text) {
    if (!base::IsStringUTF8(*text)) return "Invalid key text";
    unicode = base::UTF8ToUTF16(*text);
    if (unicode.size() > event.text.size()) return "Use input.text for long committed text";
    std::ranges::copy(unicode, event.text.begin());
    std::ranges::copy(unicode, event.unmodified_text.begin());
  }
  std::vector<blink::mojom::EditCommandPtr> commands;
  if (const auto* list = p.FindList("commands")) {
    if (list->size() > 4 || up) return "Invalid editing commands";
    for (const auto& item : *list) {
      if (!item.is_string()) return "Invalid editing command";
      std::string command = base::ToLowerASCII(item.GetString());
      if (command != "selectall" && command != "copy" && command != "paste" &&
          command != "cut" && command != "undo" && command != "redo")
        return "Unsupported editing command";
      commands.push_back(blink::mojom::EditCommand::New(item.GetString(), ""));
    }
  }
  if (!up) {
    if (keys_.size() >= 64 && !keys_.contains(event.dom_code)) return "Too many held keys";
    keys_.insert_or_assign(event.dom_code, PressedKey{host->GetWeakPtr(), event});
  } else {
    auto previous = keys_.find(event.dom_code);
    if (previous != keys_.end() && previous->second.target) host = previous->second.target.get();
    keys_.erase(event.dom_code);
  }
  input::NativeWebKeyboardEvent native(event, gfx::NativeView());
  native.skip_if_unhandled = true;
  auto target = host->GetWeakPtr();
  host->ForwardKeyboardEventWithCommands(native, ui::LatencyInfo(), std::move(commands));
  if (!up && !unicode.empty() && target) {
    // Match Chromium keyDown semantics: RawKeyDown then Char (Enter included).
    event.SetType(Event::Type::kChar);
    input::NativeWebKeyboardEvent character(event, gfx::NativeView());
    character.skip_if_unhandled = true;
    target->ForwardKeyboardEvent(character);
  }
  return {};
}
}  // namespace motion_ipc
