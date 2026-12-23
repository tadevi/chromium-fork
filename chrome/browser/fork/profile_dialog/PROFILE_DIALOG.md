# Profile dialog pickers and proxy location

On macOS, each profile has its own ordinary Chrome window. Any **Add profile**
entry opens the creation dialog, including the profile picker's Add card and the
macOS menu bar. Choose **Customize profile** in the toolbar profile menu to edit
the current profile. With no window open, creation uses a centered, non-modal
dialog. Chrome's own theme-color page remains available through the app menu's
profile entry or Settings.

The General tab edits the name and built-in avatar icon. The icon grid supports
mouse and keyboard selection; saving without picking an icon keeps the current
avatar, including a Google account photo. Fingerprint controls edit the existing
`privacy.fingerprint` preferences. Choosing Custom fills the new fields with
current values: Chrome's own user agent, this screen's size, this Mac's GPU
strings, and coordinates for the selected (or system) timezone. Restart Chromium
after saving to apply all fingerprint changes to existing renderers.

The Proxy tab takes one `[scheme://]host:port[:username:password]` per line:

| Scheme | Without a login | With a login |
| --- | --- | --- |
| `http://` (default) | Yes | Yes |
| `https://` | Yes | Yes |
| `socks5://` | Yes | No, Chrome has no SOCKS5 login |

Chrome uses the first proxy and moves down only when it cannot connect. A
rejected login or an error page from the proxy does not move to the next line,
and there is never a direct fallback. Failed proxies are skipped for a few
minutes. The same proxy cannot be listed twice, even with different logins.

## Timezone and Custom location

- **Timezone** is an editable, searchable Views picker. Search a city, country,
  IANA ID, or offset: `ho chi`, `vietnam`, `Asia/Ho_Chi_Minh`, and `+7` all find
  Ho Chi Minh City. Select a result with the mouse or keyboard to commit it.
  Incomplete or unmatched timezone text disables Save with an explanation; it is
  not stored as an arbitrary timezone or silently replaced by System.
- **System (default)** remains first. ICU canonical LOCATION zones provide the
  list; IANA canonical spellings remove legacy links such as `Asia/Saigon`.
  Labels show standard UTC offsets, sorted by offset then city/country name.
  Actual daylight-saving rules still apply. `Etc/*` and offset-only zones do not
  appear. Saved location aliases are mapped to their canonical spelling. A saved
  offset-only/unsupported ID is visibly invalid until an explicit choice is made.
- **Location** still offers Ask, Allow, Block, and Custom. Custom adds **Place**,
  a searchable list of representative timezone locations, not a complete city
  database. Selecting a place fills latitude and longitude. **Also set timezone**
  defaults on; clear it to leave Timezone unchanged. Empty accuracy is initialized
  to 1000 meters on place selection, otherwise the existing accuracy is retained.
  This is a representative-city coordinate, not a claim of device GPS accuracy.
- Manual latitude (−90 to 90), longitude (−180 to 180), and nonnegative finite
  accuracy remain available. Manually editing either coordinate clears the Place
  selection. Place itself is not persisted; the existing coordinate fields are.

The offline table `profile_dialog_places.inc` is generated from the public-domain
IANA system `zone.tab`. Runtime never reads `/usr/share` or uses a network service
for place search. To update it deliberately:

```sh
python3 -I chrome/browser/fork/profile_dialog/generate_profile_dialog_places.py \
  /usr/share/zoneinfo/zone.tab \
  chrome/browser/fork/profile_dialog/profile_dialog_places.inc
python3 -I chrome/browser/fork/profile_dialog/generate_profile_dialog_places_unittest.py
```

## User Agent

**Random**, next to Default/Custom, chooses one of 27 built-in desktop Chrome UA
formats and selects Custom. Every entry uses the build's `CHROME_VERSION_MAJOR`;
only build/patch numbers vary. They are plausible formats, not a release catalog.

The fork suppresses UA metadata and User-Agent Client Hints for custom UA, but
leaves `navigator.platform` as `MacIntel` on macOS (including Apple Silicon).
Consequently every preset retains Chrome's stock reduced macOS/Intel token;
Windows/Linux/mobile UA strings would not be consistent with that platform.

## Detect location from proxy

**Proxy → Detect location** uses only the first saved proxy, with the profile's
default StoragePartition/network context and saved proxy credentials, just like
browser requests. It does not temporarily save edits, use a system context, or
fall back to another proxy's answer or a direct request. New profiles and unsaved
proxy changes must be saved, then the dialog reopened before detection. The
effective route is checked before HTTP.

Before the first request in a dialog session, a notice requires **Continue** and
explains that the third party learns the proxy exit IP and ordinary HTTP/TLS
metadata. Cancel sends nothing. The one endpoint is `kProxyGeolocationEndpoint`,
currently `https://ipinfo.io/json` (documented at
<https://ipinfo.io/developers/responses>). No cookies, profile name, existing
coordinates, or proxy credentials are sent to that service. Proxy authentication
is handled by the normal network stack, not an origin Authorization header.

There are no retries or redirects. The entire lookup/download has a 10-second
limit and a 16 KiB body cap. Proxy errors, invalid replies, size violations,
unsupported routes, and timeout are displayed in the dialog. Closing the dialog,
editing its proxy, or destroying/changing the profile cancels pending detection.

A successful reply shows country, region, city, canonical timezone, latitude, and
longitude. **Apply** explicitly selects Custom location, enables fingerprint
protection, fills those coordinates, assigns a conservative 50000-meter accuracy,
and sets timezone. **Cancel detection** discards the result. **Save** is still
needed to persist applied fields; canceling the profile dialog persists nothing.
IP geolocation is approximate and the free service can rate-limit or fail.

## Isolated validation

Never build into `out/Prototype`: `/Applications/Chromium.app` points there.
Check at least 80 GB free on `/System/Volumes/Data` before cloning/building.

```sh
cp -cRp out/Prototype out/ProfileDialog  # Only if ProfileDialog does not exist.
autoninja -C out/ProfileDialog chrome/browser/fork/profile_dialog:profile_dialog_unittests
out/ProfileDialog/profile_dialog_unittests
autoninja -C out/ProfileDialog \
  chrome/browser/fork/profile_dialog:fingerprint_profile_dialog chrome
node chrome/browser/fork/profile_dialog/profile_dialog_smoke.mjs
```

The UI smoke test uses a fresh temporary user-data directory, no real accounts,
blackholed external DNS, and a fake authenticated CONNECT proxy that routes only
`ipinfo.io:443` to its own loopback HTTPS fixture. The test certificate is accepted
only by its ephemeral public-key fingerprint. No request is forwarded externally.
It checks keyboard/mouse picker commits, invalid timezone Save gating, Random,
notice cancellation, authenticated detection, explicit Apply/Save, malformed and
oversized replies, refused redirects, and the fixed timeout. It attempts four
window-only screenshots; missing screen-capture permission is reported as NOT
VERIFIED, never replaced by a desktop or another application's screenshot.
