# Fork code

This fork keeps its own code in `fork/` directories and touches upstream
files only with small hooks that call into them. Each hook is marked, so a
rebase conflict shows at once which side is ours.

## Where the fork code lives

Chromium layering does not let one directory serve every layer, so there is
one `fork/` directory per layer:

| Directory | What it holds |
|---|---|
| `chrome/browser/fork/fingerprint/` | Fingerprint settings, renderer switches, UA override |
| `chrome/browser/fork/proxy/` | Per-profile proxy |
| `chrome/browser/fork/profile_dialog/` | Profile dialog, its data model and tests |
| `chrome/browser/fork/motion_ipc/` | MotionScript IPC, compiled into `//chrome/browser` on macOS via `sources.gni` |
| `content/public/browser/fork/` | Public content APIs: UA override, foreground rendering, default geolocation |
| `content/browser/fork/` | Their implementations, added to `//content/browser` via `sources.gni` |
| `components/content_settings/core/browser/fork/` | Fingerprint geolocation default |
| `services/network/fork/` | Local port blocking |
| `net/fork/` | SOCKS5 username and password login, added to `//net` via `sources.gni`; tests run in `net_unittests` |
| `third_party/blink/renderer/core/fork/` | Blink fingerprint helpers, added to core via `build.gni` |
| `tools/fork/` | `check_fork_markers.py` |

## Marking hooks in upstream files

- One line: end it with `// FORK(<feature>)` (`# FORK(<feature>)` in GN), or put
  that comment on its own line just above the change.
- Several lines: wrap them in `// FORK(<feature>) begin` and `// FORK(<feature>) end`.
- Features: `fingerprint`, `proxy`, `profile_dialog`, `motion_ipc`, `fix`.
- Add new code after the upstream code it overrides instead of rewriting
  upstream lines, and move anything longer than a few lines into a `fork/`
  directory.

Check that nothing is unmarked before pushing:

```
python3 tools/fork/check_fork_markers.py
```

It compares HEAD with its merge-base on `origin/main` (pass `--base <commit>`
to choose another) and lists every hunk in an upstream file that has no
marker.

## Profile picker white-window diagnostics

Rebuild Chromium (including the picker WebUI resources) after these source
changes; an existing binary will not emit the new diagnostics. No behavior fix
is included. For a manual reproduction, quit any previous disposable instance,
then run the built executable directly from a terminal, not through `open`:

```sh
PICKER_DATA=$(mktemp -d "${TMPDIR:-/tmp}/motion-picker.XXXXXX")
"/path/to/MotionBrowser.app/Contents/MacOS/MotionBrowser" \
  --user-data-dir="$PICKER_DATA" --enable-logging=stderr \
  2>&1 | tee /tmp/motion-picker-diagnostic.log
```

Substitute the actual app/executable path. Use only this fresh disposable data
directory, create dummy local profiles if needed, and open the profile picker
from the browser's profile menu (Manage profiles). Close/reopen the picker and
immediately click a card's ellipsis. Never substitute a real user-data directory
or copy real profiles. Nothing here launches the app automatically.
Delete the disposable data/log
manually when finished. Other Chromium log lines may contain private data;
review before sharing, and share only `[MotionBrowserPicker]` lines.

The prefix appears as browser `LOG(WARNING)` on stderr, including strictly
allowlisted main-frame console diagnostics from `chrome://profile-picker`:

- `display`, `finish-init`, `clear`, `window-closing`, `view-destroyed` show
  lifecycle (`state`: 0 not started, 1 initializing, 2 displayed, 3 closing).
- `primary-frame-live` maps renderer `child_id` to OS `pid` only after a live
  primary frame exists. `renderer-exited` records that mapping with numeric
  termination `status` and platform `exit_code`; `primary-renderer-gone` confirms
  loss of the primary renderer. Interpret statuses with `base/process/kill.h`.
- `navigation-finished` records only a fixed category (`webui`, `web`, `about`,
  `other`), commit/error flags and numeric network error, never the URL.
- `menu before-showAt` / `after-showAt` bracket the native-dialog/menu open
  call. `showAt-threw` means it threw (exception text is not logged or swallowed).
  `raf` and independent `timer-100ms` show subsequent renderer scheduling, not
  proof that pixels reached the screen. Missing callbacks alone do not prove a
  crash; correlate renderer exit and lifecycle logs. `anchor_ok` / `dialog_ok`
  mean finite coordinates and positive width/height; `dialog_open` and
  `connected` are booleans. No geometry values or profile identifiers are logged.
- `gpu-process-crashed` is a global GPU crash notification observed only while
  picker contents diagnostics exist. Timestamp proximity is correlation, not
  evidence that the picker caused the crash. It has no GPU PID or exit code.

Only fixed menu phases and four literal 0/1 fields, with an exact prefix and
length cap, are forwarded; arbitrary console text, sources, stacks, account
names, paths, seeds, tokens and command-line arguments are not forwarded.
Diagnostics are picker-scoped, not generic action-menu/per-frame tracing.

## Upstream files with hooks

### fingerprint

Fingerprint protection: per-profile seed, UA, language, screen, WebGL, audio, canvas, timezone, geolocation, local port blocking.

- `chrome/browser/BUILD.gn`
- `chrome/browser/chrome_content_browser_client.cc`
- `chrome/browser/content_settings/host_content_settings_map_unittest.cc`
- `chrome/browser/net/BUILD.gn`
- `chrome/browser/net/profile_network_context_service.cc`
- `chrome/browser/predictors/BUILD.gn`
- `chrome/browser/predictors/perform_network_context_prefetch.cc`
- `chrome/browser/preloading/BUILD.gn`
- `chrome/browser/preloading/prefetch/prefetch_service/BUILD.gn`
- `chrome/browser/preloading/prefetch/prefetch_service/chrome_prefetch_service_delegate.cc`
- `chrome/browser/preloading/prefetch/search_prefetch/search_prefetch_request.cc`
- `chrome/browser/preloading/preloading_utils.cc`
- `chrome/browser/profiles/BUILD.gn`
- `chrome/browser/profiles/profile.cc`
- `chrome/browser/profiles/profile_unittest.cc`
- `chrome/browser/reduce_accept_language/BUILD.gn`
- `chrome/browser/reduce_accept_language/reduce_accept_language_browsertest.cc`
- `chrome/browser/renderer_preferences_util.cc`
- `chrome/browser/ui/prefs/pref_watcher.cc`
- `net/BUILD.gn`
- `net/http/http_network_session.cc`
- `net/http/http_network_session.h`
- `net/socket/connect_job.h`
- `net/socket/socks_connect_job.cc`
- `services/network/network_context.cc`
- `services/network/network_context.h`
- `services/network/public/mojom/network_context.mojom`
- `services/network/test/test_network_context.h`
- `chrome/browser/universal_web_contents_observers.cc`
- `chrome/common/pref_names.h`
- `components/content_settings/core/browser/BUILD.gn`
- `components/content_settings/core/browser/content_settings_default_provider.cc`
- `components/content_settings/core/browser/content_settings_default_provider.h`
- `content/browser/BUILD.gn`
- `content/browser/client_hints/client_hints.cc`
- `content/browser/devtools/protocol/emulation_handler.cc`
- `content/browser/preloading/prefetch/prefetch_service.cc`
- `content/browser/renderer_host/navigation_request.cc`
- `content/browser/renderer_host/render_process_host_impl.cc`
- `content/browser/service_worker/service_worker_version.cc`
- `content/browser/web_contents/web_contents_impl.cc`
- `content/browser/worker_host/shared_worker_host.cc`
- `content/public/browser/BUILD.gn`
- `content/public/browser/content_browser_client.cc`
- `net/http/http_auth_ntlm_mechanism.cc`
- `services/network/BUILD.gn`
- `services/network/network_context.cc`
- `services/network/network_service_network_delegate.cc`
- `services/network/network_service_network_delegate.h`
- `services/network/public/mojom/network_context.mojom`
- `third_party/blink/renderer/core/BUILD.gn`
- `third_party/blink/renderer/core/css/media_values.cc`
- `third_party/blink/renderer/core/dom/element.cc`
- `third_party/blink/renderer/core/dom/range.cc`
- `third_party/blink/renderer/core/execution_context/navigator_base.cc`
- `third_party/blink/renderer/core/execution_context/navigator_base.h`
- `third_party/blink/renderer/core/frame/local_frame_client_impl.cc`
- `third_party/blink/renderer/core/frame/screen.cc`
- `third_party/blink/renderer/core/html/canvas/html_canvas_element.cc`
- `third_party/blink/renderer/core/inspector/dev_tools_emulator.h`
- `third_party/blink/renderer/core/offscreencanvas/offscreen_canvas.cc`
- `third_party/blink/renderer/core/timezone/timezone_controller.cc`
- `third_party/blink/renderer/core/timezone/timezone_controller.h`
- `third_party/blink/renderer/modules/canvas/canvas2d/base_rendering_context_2d.cc`
- `third_party/blink/renderer/modules/mediastream/media_devices.cc`
- `third_party/blink/renderer/modules/speech/speech_synthesis.cc`
- `third_party/blink/renderer/modules/webaudio/analyser_node.cc`
- `third_party/blink/renderer/modules/webaudio/offline_audio_context.cc`
- `third_party/blink/renderer/modules/webgl/webgl_rendering_context_base.cc`
- `third_party/blink/renderer/modules/webgpu/gpu.cc`

### proxy

Per-profile proxy list and proxy authentication.

- `chrome/browser/chrome_content_browser_client.cc`
- `chrome/browser/net/BUILD.gn`
- `chrome/browser/net/profile_network_context_service.cc`
- `chrome/browser/renderer_preferences_util.cc`
- `chrome/browser/ui/login/BUILD.gn`
- `chrome/browser/ui/login/http_auth_coordinator.cc`
- `chrome/browser/ui/login/http_auth_coordinator.h`
- `chrome/browser/ui/prefs/BUILD.gn`
- `chrome/browser/ui/prefs/pref_watcher.cc`

### profile_dialog

Native profile create and edit dialog on macOS.

- `chrome/browser/profiles/profile_manager.cc`
- `chrome/browser/profiles/profile_manager.h`
- `chrome/browser/resources/signin/profile_picker/manage_profiles_browser_proxy.ts`
- `chrome/browser/resources/signin/profile_picker/profile_picker_main_view.ts`
- `chrome/browser/ui/views/profiles/BUILD.gn`
- `chrome/browser/ui/views/profiles/profile_menu_view.cc`
- `chrome/browser/ui/views/profiles/profile_picker_view.cc`
- `chrome/browser/ui/webui/signin/profile_picker_handler.cc`
- `chrome/browser/ui/webui/signin/profile_picker_handler.h`
- `chrome/test/data/webui/signin/profile_picker_main_view_test.ts`
- `chrome/test/data/webui/signin/test_manage_profiles_browser_proxy.ts`

### motion_ipc

MotionScript native IPC and foreground rendering of hidden tabs.

- `chrome/app/chrome_main_delegate.cc`
- `chrome/browser/BUILD.gn`
- `chrome/browser/chrome_browser_main_mac.mm`
- `chrome/browser/download/download_request_limiter.cc`
- `chrome/browser/extensions/api/messaging/native_message_process_host.cc`
- `chrome/browser/performance_manager/policies/urgent_page_discarding_policy.cc`
- `chrome/browser/performance_manager/policies/urgent_page_discarding_policy.h`
- `chrome/browser/performance_manager/policies/urgent_page_discarding_policy_unittest.cc`
- `chrome/browser/resource_coordinator/tab_lifecycle_unit.cc`
- `chrome/browser/resource_coordinator/tab_lifecycle_unit_unittest.cc`
- `chrome/browser/ui/browser_web_contents_delegate/browser_web_contents_delegate.cc`
- `chrome/browser/ui/views/frame/browser_view.cc`
- `content/browser/BUILD.gn`
- `content/browser/web_contents/web_contents_impl.cc`
- `content/public/browser/BUILD.gn`

### fix

Bug fixes in upstream code that the fork needs.

- `chrome/browser/extensions/extension_tab_util.cc`
- `components/ui_devtools/views/BUILD.gn`
- `components/ui_devtools/views/dom_agent_mac.mm`
- `components/ui_devtools/views/view_element.cc`
- `ui/views/controls/menu/menu_controller.cc`
