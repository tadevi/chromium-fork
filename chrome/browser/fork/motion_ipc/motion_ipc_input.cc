// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license in LICENSE.
#include "chrome/browser/fork/motion_ipc/motion_ipc_input.h"
#include <cmath>
#include "base/strings/utf_string_conversions.h"
#include "base/strings/string_util.h"
#include "base/time/time.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/input/render_widget_host_input_event_router.h"
#include "content/browser/renderer_host/render_widget_host_impl.h"
#include "content/browser/renderer_host/render_widget_host_view_base.h"
#include "content/public/browser/render_frame_host.h"
#include "third_party/blink/public/common/input/web_mouse_wheel_event.h"
#include "ui/events/keycodes/dom/keycode_converter.h"
#include "ui/events/keycodes/dom/dom_key.h"
#include "ui/gfx/range/range.h"
#include "ui/latency/latency_info.h"

namespace motion_ipc {
namespace {
using Event = blink::WebInputEvent;
int Modifiers(const base::DictValue& p) {
  int m = p.FindInt("modifiers").value_or(0);
  return ((m & 1) ? Event::kAltKey : 0) |
         ((m & 2) ? Event::kControlKey : 0) |
         ((m & 4) ? Event::kMetaKey : 0) |
         ((m & 8) ? Event::kShiftKey : 0);
}
content::RenderWidgetHostImpl* Focused(content::WebContents* contents) {
  auto* frame = contents->GetFocusedFrame();
  if (!frame) frame = contents->GetPrimaryMainFrame();
  return frame ? static_cast<content::RenderWidgetHostImpl*>(frame->GetRenderWidgetHost()) : nullptr;
}
int ButtonModifier(int buttons) {
  return ((buttons & 1) ? Event::kLeftButtonDown : 0) |
         ((buttons & 2) ? Event::kRightButtonDown : 0) |
         ((buttons & 4) ? Event::kMiddleButtonDown : 0);
}
}
Input::Input(content::WebContents* contents) : contents_(contents->GetWeakPtr()) {}
Input::~Input() { Reset(); }
void Input::Reset() {
  for (auto& [key, pressed] : keys_) {
    if (!pressed.target) continue;
    pressed.event.SetType(Event::Type::kKeyUp);
    pressed.event.SetModifiers(0);
    pressed.target->ForwardKeyboardEvent(input::NativeWebKeyboardEvent(pressed.event, gfx::NativeView()));
  }
  keys_.clear();
  auto* contents = contents_.get();
  if (!contents) { buttons_ = 0; return; }
  if (auto* host = Focused(contents)) host->ImeCancelComposition();
  if (buttons_) {
    // Send releases through the same root router, including its captured OOPIF.
    for (auto [bit, name] : {std::pair{1, "left"}, {2, "right"}, {4, "middle"}}) {
      if (!(buttons_ & bit)) continue;
      Dispatch("input.mouse", base::DictValue().Set("type", "mouseReleased")
          .Set("button", name).Set("buttons", buttons_ & ~bit)
          .Set("x", x_).Set("y", y_));
    }
  }
  buttons_ = 0;
}
std::string Input::Dispatch(const std::string& method, const base::DictValue& p) {
  auto* contents = contents_.get();
  if (!contents || contents->IsCrashed()) return "No live tab";
  if (method == "input.reset") { Reset(); return {}; }
  auto* host = Focused(contents);
  if (!host) return "No focused render widget";
  if (method == "input.text" || method == "input.composition") {
    const auto* text = p.FindString("text");
    const auto* action = p.FindString("action");
    if (method == "input.composition" && action && *action == "cancel") {
      host->ImeCancelComposition(); return {};
    }
    if (!text || text->size() > 65536 || !base::IsStringUTF8(*text)) return "Invalid text";
    auto unicode = base::UTF8ToUTF16(*text);
    if (method == "input.text" || (action && *action == "commit")) {
      host->ImeCommitText(unicode, {}, gfx::Range::InvalidRange(), 0); return {};
    }
    if (action && *action != "set") return "Unsupported composition action";
    int start = p.FindInt("selectionStart").value_or(unicode.size());
    int end = p.FindInt("selectionEnd").value_or(start);
    if (start < 0 || end < start || static_cast<size_t>(end) > unicode.size())
      return "Invalid composition selection";
    host->ImeSetComposition(unicode, {}, gfx::Range::InvalidRange(), start, end);
    return {};
  }
  const auto* type = p.FindString("type");
  if (method == "input.key") {
    return Key(host, p, Modifiers(p));
  }
  auto* view = static_cast<content::RenderWidgetHostViewBase*>(contents->GetRenderWidgetHostView());
  if (!view) return "No live render view";
  auto* root = static_cast<content::RenderWidgetHostImpl*>(view->GetRenderWidgetHost());
  auto* router = root->GetInputEventRouter();
  if (!router) return "Input router unavailable";
  double x = p.FindDouble("x").value_or(-1), y = p.FindDouble("y").value_or(-1);
  if (!std::isfinite(x) || !std::isfinite(y) || x < 0 || y < 0 || x > 4096 || y > 4096)
    return "Invalid pointer coordinates";
  x_ = x; y_ = y;
  if (method == "input.wheel") {
    double dx = p.FindDouble("deltaX").value_or(0), dy = p.FindDouble("deltaY").value_or(0);
    if (!std::isfinite(dx) || !std::isfinite(dy) || std::abs(dx) > 10000 || std::abs(dy) > 10000)
      return "Invalid wheel delta";
    blink::WebMouseWheelEvent event(Event::Type::kMouseWheel, Modifiers(p), base::TimeTicks::Now());
    event.SetPositionInWidget(x, y);
    event.SetPositionInScreen(x, y);
    // App deltas use DOM wheel signs; Chromium's input path uses scroll signs.
    event.delta_x = -dx; event.delta_y = -dy;
    event.wheel_ticks_x = -dx / 120; event.wheel_ticks_y = -dy / 120;
    event.phase = blink::WebMouseWheelEvent::kPhaseBegan;
    router->RouteMouseWheelEvent(view, &event, ui::LatencyInfo());
    event.delta_x = event.delta_y = event.wheel_ticks_x = event.wheel_ticks_y = 0;
    event.phase = blink::WebMouseWheelEvent::kPhaseEnded;
    router->RouteMouseWheelEvent(view, &event, ui::LatencyInfo());
    return {};
  }
  if (method != "input.mouse" || !type) return "Unsupported input method";
  Event::Type event_type;
  if (*type == "mousePressed") event_type = Event::Type::kMouseDown;
  else if (*type == "mouseReleased") event_type = Event::Type::kMouseUp;
  else if (*type == "mouseMoved") event_type = Event::Type::kMouseMove;
  else return "Unsupported pointer type";
  const auto* button = p.FindString("button");
  auto which = blink::WebPointerProperties::Button::kNoButton;
  if (button && *button == "left") which = blink::WebPointerProperties::Button::kLeft;
  else if (button && *button == "right") which = blink::WebPointerProperties::Button::kRight;
  else if (button && *button == "middle") which = blink::WebPointerProperties::Button::kMiddle;
  else if (event_type != Event::Type::kMouseMove) return "Unsupported mouse button";
  buttons_ = p.FindInt("buttons").value_or(0);
  if (buttons_ < 0 || buttons_ > 7) return "Invalid buttons";
  blink::WebMouseEvent event(event_type, Modifiers(p) | ButtonModifier(buttons_), base::TimeTicks::Now());
  event.button = which;
  event.click_count = p.FindInt("clickCount").value_or(event_type == Event::Type::kMouseMove ? 0 : 1);
  if (event.click_count < 0 || event.click_count > 3) return "Invalid click count";
  event.SetPositionInWidget(x, y); event.SetPositionInScreen(x, y);
  router->RouteMouseEvent(view, &event, ui::LatencyInfo());
  return {};
}
}  // namespace motion_ipc
