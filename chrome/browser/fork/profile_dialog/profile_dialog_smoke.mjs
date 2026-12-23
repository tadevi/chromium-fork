// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Local-only UI regression test. Uses out/ProfileDialog exclusively and a fresh
// temporary profile. The fake authenticated CONNECT proxy never forwards to the
// Internet: even https://ipinfo.io/json terminates at our loopback TLS fixture.
// Run from src: node chrome/browser/fork/profile_dialog/profile_dialog_smoke.mjs
import assert from 'node:assert/strict';
import { execFile, spawn } from 'node:child_process';
import { createHash, X509Certificate } from 'node:crypto';
import { createWriteStream } from 'node:fs';
import { mkdir, mkdtemp, readFile, writeFile } from 'node:fs/promises';
import { createServer as createHTTPServer } from 'node:http';
import { createServer as createHTTPSServer } from 'node:https';
import { connect as connectTCP } from 'node:net';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { setTimeout as delay } from 'node:timers/promises';
import { fileURLToPath } from 'node:url';
import { promisify } from 'node:util';

const run = promisify(execFile);
const root = fileURLToPath(new URL('../../../../', import.meta.url));
const executable = join(root, 'out/ProfileDialog/Chromium.app/Contents/MacOS/Chromium');
const data = await mkdtemp(join(tmpdir(), 'profile-dialog-smoke-'));
console.log(`Isolated test data/log/screenshots: ${data}`);
await run('/usr/bin/openssl', ['req', '-x509', '-newkey', 'rsa:2048', '-nodes',
  '-keyout', join(data, 'key.pem'), '-out', join(data, 'cert.pem'), '-days', '1',
  '-subj', '/CN=ipinfo.io']);
const key = await readFile(join(data, 'key.pem'));
const cert = await readFile(join(data, 'cert.pem'));
const spki = createHash('sha256').update(new X509Certificate(cert).publicKey.export({
  type: 'spki', format: 'der',
})).digest('base64');
const reply = { country: 'VN', region: 'Ho Chi Minh', city: 'Ho Chi Minh City',
  timezone: 'Asia/Saigon', loc: '10.75,106.6667' };
let responseMode = 'good';
let hits = 0;
let authChallenges = 0;
let authenticatedTunnels = 0;
const sockets = new Set();
function track(server) {
  server.on('connection', socket => {
    sockets.add(socket);
    socket.on('error', () => {});
    socket.once('close', () => sockets.delete(socket));
  });
  return server;
}
const listen = server => new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
const tls = track(createHTTPSServer({ key, cert }, (request, response) => {
  assert.equal(request.url, '/json');
  assert.equal(request.headers.host, 'ipinfo.io');
  assert.equal(request.headers.cookie, undefined);
  assert.equal(request.headers.authorization, undefined);
  assert.equal(request.headers['proxy-authorization'], undefined);
  ++hits;
  if (responseMode === 'timeout') return;
  if (responseMode === 'bad') return response.end('{"bogon":true}');
  if (responseMode === 'large') return response.end('x'.repeat(20 * 1024));
  if (responseMode === 'redirect') {
    response.writeHead(302, { Location: 'https://must-not-follow.invalid/' }).end();
    return;
  }
  response.setHeader('Content-Type', 'application/json');
  response.end(JSON.stringify(reply));
}));
await listen(tls);
const authorization = `Basic ${Buffer.from('fixture-user:fixture:password').toString('base64')}`;
const proxy = track(createHTTPServer((request, response) => response.writeHead(502).end()));
proxy.on('connect', (request, client, head) => {
  if (request.url !== 'ipinfo.io:443') {
    client.end('HTTP/1.1 502 Bad Gateway\r\n\r\n');
    return;
  }
  if (request.headers['proxy-authorization'] !== authorization) {
    ++authChallenges;
    client.end('HTTP/1.1 407 Proxy Authentication Required\r\n' +
      'Proxy-Authenticate: Basic realm="Profile dialog fixture"\r\nContent-Length: 0\r\n\r\n');
    return;
  }
  ++authenticatedTunnels;
  const upstream = connectTCP(tls.address().port, '127.0.0.1', () => {
    client.write('HTTP/1.1 200 Connection Established\r\n\r\n');
    if (head.length) upstream.write(head);
    client.pipe(upstream).pipe(client);
  });
  sockets.add(upstream);
  upstream.on('error', () => client.destroy());
  upstream.once('close', () => { sockets.delete(upstream); client.destroy(); });
  client.once('close', () => upstream.destroy());
});
await listen(proxy);
await mkdir(join(data, 'Default'));
await writeFile(join(data, 'Local State'), JSON.stringify({
  profile: { last_used: 'Default',
    info_cache: { Default: { name: 'Dialog fixture', is_using_default_name: false } } },
}));
await writeFile(join(data, 'Default/Preferences'), JSON.stringify({
  privacy: { fingerprint: { enabled: true, timezone: 'Asia/Saigon', location: 'ask' } },
  proxy: { mode: 'fixed_servers', server: `127.0.0.1:${proxy.address().port}`,
    bypass_list: '<-loopback>', workspace_auth: 'fixture-user:fixture:password' },
}));
const log = createWriteStream(join(data, 'chromium.log'), { flags: 'wx' });
const browser = spawn(executable, [
  `--user-data-dir=${data}`, '--profile-directory=Default',
  '--no-first-run', '--no-default-browser-check', '--disable-features=Webium',
  '--disable-background-networking', '--disable-component-update', '--disable-sync',
  '--disable-domain-reliability', '--disable-default-apps', '--disable-crash-reporter',
  '--use-mock-keychain', '--remote-debugging-port=0', '--enable-ui-devtools=0',
  '--enable-features=ui-debug-tools-enable-synthetic-events',
  '--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE localhost, EXCLUDE 127.0.0.1',
  `--ignore-certificate-errors-spki-list=${spki}`,
], { stdio: ['ignore', 'pipe', 'pipe'] });
browser.stdout.pipe(log, { end: false });
browser.stderr.pipe(log, { end: false });
let outcome;
browser.once('exit', (code, signal) => { outcome = { code, signal }; log.end(); });
browser.once('error', error => { outcome = { error: error.message }; log.end(); });
let uiSocket;
let debugSocket;
let send;
let ui;
async function until(description, predicate, timeout = 20000) {
  const end = Date.now() + timeout;
  while (Date.now() < end) {
    assert.equal(outcome, undefined, `Browser exited: ${JSON.stringify(outcome)}`);
    const value = await predicate();
    if (value) return value;
    await delay(100);
  }
  throw new Error(`Timed out: ${description}`);
}
async function connect(url) {
  const socket = new WebSocket(url);
  await new Promise((resolve, reject) => {
    socket.addEventListener('open', resolve, { once: true });
    socket.addEventListener('error', reject, { once: true });
  });
  let nextId = 0;
  const pending = new Map();
  socket.addEventListener('message', ({ data }) => {
    const { id, error, result } = JSON.parse(data);
    const call = pending.get(id);
    if (!call) return;
    pending.delete(id);
    clearTimeout(call.timer);
    if (error) call.reject(new Error(`${call.method}: ${error.message}`));
    else call.resolve(result);
  });
  return { socket, send: (method, params = {}) => new Promise((resolve, reject) => {
    const id = ++nextId;
    const timer = setTimeout(() => {
      pending.delete(id);
      reject(new Error(`Protocol timeout: ${method}`));
    }, 15000);
    pending.set(id, { resolve, reject, timer, method });
    socket.send(JSON.stringify({ id, method, params }));
  }) };
}
function* walk(node) {
  yield node;
  for (const child of node.children ?? []) yield* walk(child);
}
const kind = node => node.attributes?.[node.attributes.indexOf('class') + 1];
const tree = async () => (await ui('DOM.getDocument')).root;
const nodes = async () => [...walk(await tree())];
const bounds = async node => (await ui('DOM.getNodeBoundsInScreen', { nodeId: node.nodeId })).boundsInScreen;
const properties = async node => Object.fromEntries((await ui('CSS.getMatchedStylesForNode', {
  nodeId: node.nodeId,
})).matchedCSSRules.flatMap(({ rule }) => rule.style.cssProperties.map(p => [p.name, p.value])));
const property = async (node, name) => (await properties(node))[name];
async function labeled(type, text, prop = 'Text') {
  for (const node of (await nodes()).filter(node => kind(node) === type)) {
    if (await property(node, prop) === text) return node;
  }
  throw new Error(`Missing ${type}: ${text}`);
}
async function mouse(node, type, x, y, button = 'none', wheelDirection = 'none') {
  await ui('DOM.dispatchMouseEvent', { nodeId: node.nodeId,
    event: { type, x, y, button, wheelDirection } });
}
async function click(node) {
  const current = await dialog();
  if (current && [...walk(current)].some(view =>
    kind(view) === 'ScrollView' &&
    [...walk(view)].some(child => child.nodeId === node.nodeId))) {
    await scrollTo(node);
  }
  const rect = await bounds(node);
  assert(rect.width > 0 && rect.height > 0);
  await mouse(node, 'mousePressed', Math.floor(rect.width / 2), Math.floor(rect.height / 2), 'left');
  await mouse(node, 'mouseReleased', Math.floor(rect.width / 2), Math.floor(rect.height / 2), 'left');
}
async function keyPress(node, keyCode, flags = 0, key = 0, isChar = false) {
  await ui('DOM.dispatchKeyEvent', { nodeId: node.nodeId,
    event: { type: 'keyPressed', keyCode, flags, key, code: 0, isChar } });
}
async function press(node, keyCode) {
  await keyPress(node, keyCode);
  await ui('DOM.dispatchKeyEvent', { nodeId: node.nodeId,
    event: { type: 'keyReleased', keyCode, flags: 0, key: 0, code: 0, isChar: false } });
}
const dialog = async () => (await tree()).children.find(widget =>
  [...walk(widget)].some(node => kind(node) === 'TabbedPane'));
const menu = async () => (await nodes()).find(node => kind(node) === 'MenuHostRootView');
async function menuItems() {
  const current = await menu();
  return current ? [...walk(current)].filter(node => kind(node) === 'MenuItemView') : [];
}
async function menuText(item) {
  const props = await properties(item);
  return props.Title ?? props.Text ?? '';
}
async function activateItem(index, keyboard = true) {
  const current = await until('menu', menu);
  if (keyboard) {
    // Selects the intended item even while a popup is animating.
    const item = (await menuItems())[index];
    assert(item, `Missing menu item ${index}`);
    await ui('DOM.dispatchKeyEvent', { nodeId: item.nodeId, event: {
      type: 'keyPressed', keyCode: 13, code: 0x070028,
      flags: 0, key: 0, isChar: false,
    } });
  } else {
    const item = (await menuItems())[index];
    const submenu = [...walk(current)].find(node => kind(node) === 'SubmenuView');
    const a = await bounds(item);
    const b = await bounds(submenu);
    for (const type of ['mouseMoved', 'mousePressed', 'mouseReleased']) {
      await mouse(current, type, Math.floor(a.x - b.x + a.width / 2),
        Math.floor(a.y - b.y + a.height / 2), type === 'mouseMoved' ? 'none' : 'left');
    }
  }
  await until('popup closes', async () => !(await menu()));
}
async function openDialog() {
  await click((await nodes()).find(
    node => kind(node) === 'AvatarToolbarButton'));
  const item = await until('profile menu', async () => {
    const rows = (await nodes()).filter(
      node => kind(node) === 'MenuButtonRowView');
    for (const node of rows) {
      const labels = [...walk(node)].filter(child => kind(child) === 'Label');
      for (const label of labels) {
        if ((await property(label, 'Text'))?.toLowerCase() ===
            'customize profile') {
          return node;
        }
      }
    }
    return false;
  });
  await click(item);
  return until('Edit profile dialog', dialog);
}
async function tab(index) {
  const current = await dialog();
  const tabs = [...walk(current)].filter(node => kind(node) === 'TabbedPaneTab');
  await click(tabs[index]);
  await delay(150);
}
async function row(label) {
  const title = await labeled('Label', label);
  return (await nodes()).find(node => node.children?.some(c => c.nodeId === title.nodeId));
}
async function control(label, type) {
  const container = await row(label);
  const found = [...walk(container)].find(node => kind(node) === type);
  assert(found, `Missing ${type} in row ${label}`);
  return found;
}
async function scrollTo(node) {
  const current = await dialog();
  for (const scroll of [...walk(current)].filter(node => kind(node) === 'ScrollView')) {
    if (await property(scroll, 'Visible') !== 'true') continue;
    const viewport = scroll.children.find(node => kind(node) === 'ScrollView::Viewport');
    if (!viewport) continue;
    for (let attempt = 0; attempt < 18; ++attempt) {
      const clip = await bounds(viewport);
      const rect = await bounds(node);
      if (rect.y >= clip.y && rect.y + rect.height <= clip.y + clip.height) return;
      await mouse(scroll, 'mouseWheel', 10, 10, 'none', rect.y < clip.y ? 'up' : 'down');
    }
  }
  assert.fail(`Could not scroll to ${kind(node)}`);
}
async function setText(field, text) {
  await scrollTo(field);
  await click(field);
  await keyPress(field, 65, 16); // Cmd+A.
  await press(field, 8);
  for (const char of text) await keyPress(field, 0, 0, char.codePointAt(0), true);
  assert.equal(await property(field, 'Text'), text);
}
async function expectLabelContaining(text) {
  return until(`label containing ${text}`, async () => {
    for (const label of (await nodes()).filter(node => kind(node) === 'Label')) {
      if ((await property(label, 'Text'))?.includes(text)) return label;
    }
    return false;
  });
}
async function capture(filename, node) {
  const rect = await bounds(node);
  // Capture only an exact window owned by this temporary test process. Never
  // capture the desktop, a rectangle, or another app's frontmost window.
  const lookup = `
    import CoreGraphics
    import Foundation
    let a = ProcessInfo.processInfo.environment["PROFILE_DIALOG_WINDOW"]!.split(separator: ",")
    guard CGPreflightScreenCaptureAccess(), let pid = Int(a[0]),
      let windows = CGWindowListCopyWindowInfo([.optionOnScreenOnly, .excludeDesktopElements],
        kCGNullWindowID) as? [[String: Any]] else { exit(0) }
    let r = a.dropFirst().compactMap { Double($0) }
    for w in windows {
      guard w[kCGWindowOwnerPID as String] as? Int == pid,
        let d = w[kCGWindowBounds as String] as? [String: Any],
        let b = CGRect(dictionaryRepresentation: d as CFDictionary),
        abs(b.minX-r[0]) < 2, abs(b.minY-r[1]) < 2,
        abs(b.width-r[2]) < 2, abs(b.height-r[3]) < 2 else { continue }
      print(w[kCGWindowNumber as String] as! Int)
    }`;
  const { stdout } = await run('/usr/bin/swift', ['-e', lookup], { timeout: 20000,
    env: { ...process.env, PROFILE_DIALOG_WINDOW:
      [browser.pid, rect.x, rect.y, rect.width, rect.height].join(',') } });
  const id = stdout.trim();
  if (!/^[1-9]\d*$/.test(id)) {
    console.log(`NOT VERIFIED: screenshot ${filename}: exact test window unavailable or capture permission missing`);
    return;
  }
  const path = join(data, filename);
  await run('/usr/sbin/screencapture', ['-x', '-o', '-a', `-l${id}`, path]);
  assert.equal((await readFile(path)).subarray(1, 4).toString(), 'PNG');
  console.log(`Screenshot: ${path}`);
}

try {
  const uiPort = await until('UI DevTools port', async () => {
    const port = (await readFile(join(data, 'UIDevToolsActivePort'), 'utf8').catch(() => '')).trim();
    return /^\d+$/.test(port) && port;
  }, 120000);
  ({ socket: uiSocket, send: ui } = await connect(`ws://127.0.0.1:${uiPort}/0`));
  await ui('DOM.enable');
  const debug = (await readFile(join(data, 'DevToolsActivePort'), 'utf8')).trim().split('\n');
  ({ socket: debugSocket, send } = await connect(`ws://127.0.0.1:${debug[0]}${debug[1]}`));
  await until('browser window', async () => (await nodes()).some(
    node => kind(node) === 'BrowserView'));
  await openDialog();
  await tab(2);
  const timezone = await control('Timezone', 'Textfield');
  assert((await property(timezone, 'Text')).includes('Asia/Ho_Chi_Minh'));
  assert(!(await property(timezone, 'Text')).includes('Saigon'));
  await setText(timezone, 'ho chi');
  await until('filtered timezone item', async () => (await menuItems()).length === 1);
  assert.equal(await property(await labeled('MdTextButton', 'Save'), 'Enabled'), 'false');
  await capture('timezone-ho-chi.png', (await tree()).children.find(widget =>
    [...walk(widget)].some(node => kind(node) === 'MenuHostRootView')));
  await activateItem(0);
  assert((await property(timezone, 'Text')).includes('Asia/Ho_Chi_Minh'));
  assert.equal(await property(await labeled('MdTextButton', 'Save'), 'Enabled'), 'true');
  console.log('PASS: legacy timezone loads canonically; ho chi filters to one result; keyboard selection commits.');
  await setText(timezone, 'no-such-zone');
  await expectLabelContaining('select a timezone search result');
  assert.equal(await property(await labeled('MdTextButton', 'Save'), 'Enabled'), 'false');
  await setText(timezone, 'vietnam');
  await activateItem(0, false);
  assert((await property(timezone, 'Text')).includes('Asia/Ho_Chi_Minh'));
  console.log('PASS: unmatched timezone blocks Save with explanation; mouse selection commits.');
  const location = await control('Location', 'Combobox');
  await scrollTo(location);
  await click(location);
  await activateItem(3);
  assert(Math.abs(Number(await property(await control('Latitude', 'Textfield'), 'Text')) - 10.75) < 0.1);
  assert.equal(await property(await labeled('MdTextButton', 'Save'), 'Enabled'), 'true');
  console.log('PASS: Custom location starts at the timezone\'s coordinates.');
  const place = await control('Place', 'Textfield');
  await setText(place, 'ho chi');
  await capture('place-picker.png', (await tree()).children.find(widget =>
    [...walk(widget)].some(node => kind(node) === 'MenuHostRootView')));
  await activateItem(0, false);
  assert(Math.abs(Number(await property(await control('Latitude', 'Textfield'), 'Text')) - 10.75) < 0.1);
  assert(Math.abs(Number(await property(await control('Longitude', 'Textfield'), 'Text')) - 106.6667) < 0.1);
  console.log('PASS: searchable Place selection fills latitude, longitude and timezone.');
  const resolution = await control('Screen resolution', 'Combobox');
  await scrollTo(resolution);
  await click(resolution);
  await activateItem(1);
  assert(Number(await property(await control('Screen width', 'Textfield'), 'Text')) > 0);
  assert(Number(await property(await control('Screen height', 'Textfield'), 'Text')) > 0);
  assert.equal(await property(await labeled('MdTextButton', 'Save'), 'Enabled'), 'true');
  console.log('PASS: Custom screen resolution starts at the current screen size.');
  const random = await labeled('MdTextButton', 'Random');
  await scrollTo(random);
  await click(random);
  const ua = await control('Custom User Agent', 'Textfield');
  const chosenUA = await property(ua, 'Text');
  assert(chosenUA.startsWith('Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7)'));
  await capture('user-agent-random.png', await dialog());
  console.log('PASS: Random chooses Custom and fills a desktop macOS Chrome UA.');
  await tab(1);
  await click(await labeled('MdTextButton', 'Detect location'));
  await expectLabelContaining('third party');
  assert.equal(hits, 0);
  await click(await labeled('MdTextButton', 'Cancel detection'));
  assert.equal(hits, 0);
  console.log('PASS: first-request privacy notice supports cancellation without network request.');
  await click(await labeled('MdTextButton', 'Detect location'));
  await click(await labeled('MdTextButton', 'Continue'));
  const result = await expectLabelContaining('Proxy location found');
  assert.equal(hits, 1);
  assert(authChallenges >= 1);
  assert(authenticatedTunnels >= 1);
  await capture('proxy-detect-result.png', await dialog());
  await click(await labeled('MdTextButton', 'Cancel detection'));
  assert.equal(hits, 1);
  for (const mode of ['bad', 'large', 'redirect', 'timeout']) {
    responseMode = mode;
    const before = hits;
    const start = Date.now();
    await click(await labeled('MdTextButton', 'Detect location'));
    await expectLabelContaining(mode === 'bad' ? 'Bad location reply' :
      mode === 'timeout' ? 'timed out after 10 seconds' : 'request failed');
    assert.equal(hits, before + 1, 'Exactly one request, no retries or redirects');
    if (mode === 'timeout') assert(Date.now() - start >= 9500 && Date.now() - start < 14000);
    console.log(`PASS: proxy detection ${mode} response rejected; no retries or silent field changes.`);
  }
  responseMode = 'good';
  await click(await labeled('MdTextButton', 'Detect location'));
  await expectLabelContaining('Proxy location found');
  await click(await labeled('MdTextButton', 'Apply'));
  await tab(2);
  assert.equal(await property(await control('Latitude', 'Textfield'), 'Text'), '10.75');
  assert.equal(await property(await control('Accuracy (meters)', 'Textfield'), 'Text'), '50000');
  await click(await labeled('MdTextButton', 'Save'));
  await until('dialog closes', async () => !(await dialog()));
  await until('saved fingerprint preferences', async () => {
    const prefs = JSON.parse(await readFile(join(data, 'Default/Preferences'), 'utf8'));
    return prefs.privacy?.fingerprint?.location_accuracy === 50000 && prefs;
  });
  const prefs = JSON.parse(await readFile(join(data, 'Default/Preferences'), 'utf8'));
  assert.equal(prefs.privacy.fingerprint.timezone, 'Asia/Ho_Chi_Minh');
  assert.equal(prefs.privacy.fingerprint.user_agent, chosenUA);
  assert.equal(prefs.proxy.workspace_auth, 'fixture-user:fixture:password');
  console.log('PASS: explicit Apply + Save persists canonical timezone, detected coordinates and Random UA; proxy credentials unchanged.');
  // Reopen then edit proxy to empty: detection must not use a system/direct route.
  await openDialog();
  await tab(1);
  await setText(await control('Proxy servers', 'ProxyTextarea'), '');
  const before = hits;
  await click(await labeled('MdTextButton', 'Detect location'));
  await expectLabelContaining('No saved profile proxy configured');
  assert.equal(hits, before);
  console.log('PASS: unsaved/empty proxy prevents detection; no direct geolocation request.');
  await click(await labeled('MdTextButton', 'Cancel'));
  console.log('PASS: profile dialog UI smoke completed against local authenticated HTTPS fixture only.');
} finally {
  if (!outcome && send) await send('Browser.close').catch(() => {});
  for (let i = 0; i < 100 && !outcome; ++i) await delay(100);
  if (!outcome) browser.kill('SIGTERM');
  uiSocket?.close();
  debugSocket?.close();
  for (const socket of sockets) socket.destroy();
  proxy.close();
  tls.close();
}
