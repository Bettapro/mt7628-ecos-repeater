const fs = require('fs'), vm = require('vm'), assert = require('assert');
const page = fs.readFileSync(process.argv[2], 'utf8');
/* the page's code is in index.js next to index.html (loaded by <script src="/index.js"> at the end of body) */
const code = fs.readFileSync(require('path').join(require('path').dirname(process.argv[2]), 'index.js'), 'utf8');
const ids = [...page.matchAll(/id="([^"]+)"/g)].map(m => m[1]);
/* Cards are panes (<details class="pane" [open]><summary><h2 id>): from the markup, each pane
 * (open in the markup or not, its tab and h2) and for each id its innermost pane and its tab,
 * for a fake closest() */
function paneModel(html) {
  const panes = [], where = {}, stack = [];
  let tab = null;
  for (const [, close, tag, attrs] of html.matchAll(/<(\/?)([a-zA-Z0-9]+)([^>]*)>/g)) {
    const id = (/\sid="([^"]+)"/.exec(attrs) || [])[1];
    if (!close && tag === 'div' && /class="tab"/.test(attrs)) tab = id;
    if (tag === 'details' && close) { stack.pop(); continue; }
    if (tag === 'details') {
      const p = /class="pane"/.test(attrs) ? {i: panes.length, open: /\sopen\b/.test(attrs), tab, id, h2: null} : null;
      if (p) panes.push(p);
      stack.push(p);
    }
    const cur = stack.filter(Boolean).pop();
    if (!close && tag === 'h2' && cur && !cur.h2) cur.h2 = id;
    if (!close && id) where[id] = {pane: cur ? cur.i : -1, tab};
  }
  return {panes, where};
}
const model = paneModel(page);
function storage(init = {}) {
  const data = Object.assign({}, init);
  return {data, getItem(k) { return k in data ? data[k] : null; }, setItem(k, v) { data[k] = String(v); }};
}

/* Real driver output, trimmed: hex UTF-8 SSID, hidden network, duplicate SSID, WPA3. */
const survey = [
  'Ch  SSID                                                             BSSID               Security               Siganl(%)W-Mode  ExtCH  NT WPS DPID',
  '1   Vizinha                                                          c8:5d:38:96:5d:94   WPA2PSK/AES            13       11b/g/n NONE   In YES     ',
  '1   CasaTania_2g                                                     e8:20:e2:0d:be:3d   WPA1PSKWPA2PSK/TKIPAES 23       11b/g/n NONE   In YES     ',
  '1   #CLARO-WIFI                                                      ea:20:e2:0d:bf:3e   NONE                   24       11b/g/n NONE   In  NO     ',
  '2   0x53616CC3A36F2033C2B0                                           80:3f:5d:32:ff:de   WPA1PSKWPA2PSK/TKIPAES 5        11b/g/n ABOVE  In YES     ',
  '4                                                                    4e:06:17:cf:d0:19   WPA2PSK/AES            37       11b/g/n NONE   In  NO     ',
  '6   ALMEIDA                                                          b0:fc:88:fd:c9:2b   WPA2PSK/AES            76       11b/g/n NONE   In YES     ',
  '10  #CLARO-WIFI                                                      da:33:b7:53:ef:f2   NONE                   5        11b/g/n NONE   In  NO     ',
  '11  Corp                                                             08:c7:f5:06:71:cb   WPA3SAE/AES            40       11b/g/n NONE   In YES     ',
].join('\n');

function element(id) {
  const el = {id, value: '', textContent: '', hidden: false, disabled: false, checked: false, className: '', style: {}, tabIndex: -1,
    children: [], listeners: {}, focused: false,
    appendChild(c) { this.children.push(c); return c; },
    addEventListener(name, fn) { this.listeners[name] = fn; },
    focus() { this.focused = true; }};
  Object.defineProperty(el, 'textContent', {get() { return el._text || ''; }, set(v) { el._text = String(v); if (v === '') el.children = []; }});
  return el;
}

async function fixture(state, opts = {}) {
  const els = {};
  ids.forEach(id => els[id] = element(id));
  const radios = {cable: element('uplink-cable'), wifi: element('uplink-wifi')};
  radios.cable.value = 'cable'; radios.wifi.value = 'wifi';
  els['setup-form'].querySelector = sel => {
    if (sel === 'input[name=UPLINK]:checked') return ['cable', 'wifi'].map(k => radios[k]).find(r => r.checked) || null;
    const m = /value=(\w+)/.exec(sel); return radios[m[1]];
  };
  const paneEls = model.panes.map(p => {
    const d = p.id ? els[p.id] : element('');
    d.open = p.open; d.summary = element(''); d.parentNode = els[p.tab];
    d.querySelector = sel => sel === 'summary h2' ? els[p.h2] : sel === 'summary' ? d.summary : null;
    if (!p.id) d.closest = sel => sel === '.tab' ? els[p.tab] : /details/.test(sel) ? d : null;
    return d;
  });
  Object.keys(els).forEach(id => {
    const w = model.where[id];
    els[id].closest = sel => !w ? null : sel === '.tab' ? els[w.tab] || null : /details/.test(sel) && w.pane >= 0 ? paneEls[w.pane] : null;
  });
  const reg = c => { if (c.id) els[c.id] = c; if (!c.closest) c.closest = els['net-list'].closest; (c.children || []).forEach(reg); return c; };
  els['net-list'].appendChild = reg;
  els['acl-nets'].appendChild = c => { els['acl-nets'].children.push(c); return reg(c); };
  els['scan-table'].tBodies = [element('tbody')];
  const calls = [];
  let current = Object.assign({}, state), stateFails = opts.stateFails || 0;
  const context = {TextEncoder, TextDecoder, URLSearchParams, Uint8Array, AbortSignal, console, Promise, Object, Math, Date, JSON,
    setTimeout(fn) { fn(); }, setInterval() {},
    window: {confirm() { return opts.confirm !== false; }},
    location: {hash: opts.hash || ''}, history: {replaceState() {}},
    document: {hidden: false, body: {appendChild() {}}, getElementById(id) { return els[id]; }, createElement(tag) { return element(tag); }, createTextNode(t) { return {textContent: t}; },
      querySelectorAll(sel) { return sel === 'details.pane' ? paneEls : []; }},
    async fetch(url, options = {}) {
      calls.push({url, options});
      if (url.startsWith('/wifi_scan.html')) return {async json() { return {error: '', raw: survey}; }};
      if (url.startsWith('/log.html')) return {async text() { return opts.log(url); }};
      /* other JSON pages of a test (port forwarding, routes): opts.json[path] */
      const jsonPage = options.method !== 'POST' && Object.keys(opts.json || {}).find(k => url.startsWith(k));
      if (jsonPage) return {async json() { return opts.json[jsonPage]; }};
      if (options.method === 'POST') {
        return {async text() { return opts.reply || 'OK\n'; }};
      }
      if (url.startsWith('/wifi_state.html')) {
        if (opts.stateHang) return new Promise(() => {});
        if (stateFails > 0) { stateFails--; throw new Error('timeout'); }
      }
      return {async json() { return current; }};
    }};
  if (opts.storage) context.localStorage = opts.storage;
  vm.runInNewContext(code, context);
  /* the page reads the settings from /wifi_state.html after loading: let that finish */
  await new Promise(r => setImmediate(r));
  const pane = h => els[h].closest('details.pane');
  return {els, radios, calls, pane, posts: () => calls.filter(c => c.options.method === 'POST'),
    /* the user clicks the title of a pane: click (before), then the browser toggles it */
    toggle(h) { const d = pane(h); d.summary.listeners.click(); d.open = !d.open; if (d.listeners.toggle) d.listeners.toggle(); }};
}
const base = {busy: 0, revision: 3, error: 0, saved: 1, mode: 'ap', ssid: 'Extender-A03E9C1D0E54', uplink: 'ECOSAPClient', channel: 6,
  security: 'WPA2PSK', device_security: 'open', admin_user: 'admin', admin_password_set: 0, telnet: 0, chip: 'MT7628KN', version: '1.0', build: 1700000000, uptime: 3700};
const submit = f => f.els['setup-form'].listeners.submit({preventDefault() {}});

(async () => {
  /* Initial render: factory gateway (cable, network 1 NAT 192.168.11.1/24) */
  const fnets = [{id: 1, enabled: 1, ssid: 'Extender-A03E9C1D0E54', security: 'open', isolate: 0, type: 'nat', address: '192.168.11.1/24', reach: 'device', internet: 1, via: 'wan'}]
    .concat([2, 3, 4, 5, 6, 7].map(i => ({id: i, enabled: 0, ssid: '', security: 'open', isolate: 0, type: 'bridge', address: '', reach: '', internet: 1, via: 'wan'})));
  const fbase = Object.assign({}, base, {mode: 'gateway', uplink_type: 'cable', ethernet: 'wan', lan: {address: '192.168.11.1/24', dhcp: 1}, wan_address: '192.168.1.221', networks: fnets});
  let f = await fixture(fbase);
  assert(f.radios.cable.checked && f.els['uplink-fields'].hidden);
  assert.strictEqual(f.els.uplink.value, '', 'driver placeholder uplink is hidden');
  assert(!f.els['admin-banner'].hidden && f.els['current-field'].hidden);
  assert(f.els['st-telnet'].textContent.startsWith('Disabled'));
  assert.strictEqual(f.els['st-uptime'].textContent, '1 h 1 min');
  assert(f.els['st-mode'].textContent.includes('Ethernet cable (192.168.1.221)'));
  assert(f.els['st-nets'].textContent.includes('NAT 192.168.11.1/24'));
  assert.strictEqual(f.els['net-count'].value, '1'); assert(!f.els['net1-box'].hidden && f.els['net2-box'].hidden);
  assert.strictEqual(f.els['net1-type'].value, 'nat'); assert(!f.els['net1-nat'].hidden && f.els['net1-dhcp'].checked);
  assert(f.els['net1-reach-device'].checked && !f.els['net1-reach-net1'], 'a network does not list itself');

  /* Cable + open network 1 NAT: one request to setup_apply */
  await submit(f);
  let p = f.posts()[0].options.body;
  assert.strictEqual(f.posts()[0].url, '/setup_apply.html');
  assert.strictEqual(p.get('UPLINK'), 'cable'); assert.strictEqual(p.get('COUNT'), '1'); assert.strictEqual(p.get('TYPE1'), 'nat');
  assert.strictEqual(p.get('ADDRESS1'), '192.168.11.1/24'); assert.strictEqual(p.get('SECURITY1'), 'open'); assert.strictEqual(p.get('PASSWORD1'), '');
  assert.strictEqual(p.get('REACH1'), 'device'); assert.strictEqual(p.get('DHCP1'), '1'); assert(!p.has('UPLINK_SSID'));
  assert(f.els['setup-msg'].textContent.includes('Restarting'));

  /* WPA2 needs a password; UTF-8 length; NAT needs an address */
  f = await fixture(fbase); f.els['net1-security'].value = 'wpa2'; f.els['setup-form'].listeners.change();
  await submit(f); assert.strictEqual(f.posts().length, 0); assert(f.els['setup-msg'].textContent.includes('8–63'));
  f.els['net1-password'].value = 'short'; await submit(f); assert.strictEqual(f.posts().length, 0);
  f.els['net1-password'].value = '12345678'; await submit(f); assert.strictEqual(f.posts()[0].options.body.get('PASSWORD1'), '12345678');
  assert.strictEqual(f.els['net1-password'].value, '', 'password field cleared');
  f = await fixture(fbase); f.els['net1-ssid'].value = 'é'.repeat(17); await submit(f); assert.strictEqual(f.posts().length, 0);
  f = await fixture(fbase); f.els['net1-address'].value = '10.0.1.1'; await submit(f); assert.strictEqual(f.posts().length, 0); assert(f.els['setup-msg'].textContent.includes('address/prefix'));

  /* Wi-Fi uplink: scan, parse and choose */
  f = await fixture(fbase); f.radios.cable.checked = false; f.radios.wifi.checked = true; f.els['setup-form'].listeners.change();
  assert(!f.els['uplink-fields'].hidden && f.els.channel.disabled);
  await f.els.scan.listeners.click.call(f.els.scan);
  const rows = f.els['scan-table'].tBodies[0].children;
  const names = rows.map(r => r.children[0].textContent);
  assert.deepStrictEqual(names, ['ALMEIDA', 'Corp', '#CLARO-WIFI', 'CasaTania_2g', 'Vizinha', 'Salão 3°']);
  assert(!names.includes(''), 'hidden networks skipped');
  assert.strictEqual(rows[2].children[2].textContent, '1', 'duplicate SSID keeps the strongest entry');
  assert.strictEqual(rows[1].children[3].textContent, 'WPA3SAE/AES');
  rows[3].listeners.click();
  assert.strictEqual(f.els.uplink.value, 'CasaTania_2g'); assert.strictEqual(f.els['uplink-security'].value, 'mixed'); assert.strictEqual(f.els.channel.value, '1');
  assert(f.els['uplink-password'].focused);
  rows[1].listeners.click(); assert(f.els['scan-msg'].className.includes('bad'), 'WPA3 is unsupported');
  rows[2].listeners.click(); assert.strictEqual(f.els['uplink-security'].value, 'open'); assert(f.els['uplink-password'].disabled);

  /* Wi-Fi uplink apply: new uplink needs its password; network 2 as bridge */
  rows[0].listeners.click();
  await submit(f); assert.strictEqual(f.posts().length, 0); assert(f.els['setup-msg'].textContent.includes('uplink password'));
  f.els['uplink-password'].value = 'uplink-pass-1'; f.els['uplink-bssid'].value = 'bad'; await submit(f); assert.strictEqual(f.posts().length, 0);
  f.els['uplink-bssid'].value = '28:ee:52:37:d2:71';
  f.els['net-count'].value = '2'; f.els['setup-form'].listeners.change(); assert(!f.els['net2-box'].hidden);
  f.els['net2-ssid'].value = 'house'; f.els['net2-security'].value = 'open'; f.els['net2-type'].value = 'bridge'; f.els['setup-form'].listeners.change();
  assert(f.els['net2-nat'].hidden, 'bridge hides NAT settings');
  await submit(f); assert.strictEqual(f.posts().length, 0, 'Ethernet in network 1 with a bridged network is refused'); assert(f.els['setup-msg'].textContent.includes('Ethernet'));
  f.els.ethernet.value = 'internet'; await submit(f);
  p = f.posts()[0].options.body;
  assert.strictEqual(p.get('UPLINK'), 'wifi'); assert.strictEqual(p.get('UPLINK_SSID'), 'ALMEIDA'); assert.strictEqual(p.get('UPLINK_SECURITY'), 'wpa2');
  assert.strictEqual(p.get('UPLINK_PASSWORD'), 'uplink-pass-1'); assert.strictEqual(p.get('CHANNEL'), '6'); assert.strictEqual(p.get('UPLINK_BSSID'), '28:ee:52:37:d2:71');
  assert.strictEqual(p.get('ETHERNET'), 'internet'); assert.strictEqual(p.get('COUNT'), '2'); assert.strictEqual(p.get('TYPE2'), 'bridge'); assert(!p.has('ADDRESS2'));

  /* Same uplink: empty password keeps the stored one; uplink status */
  const wbase = Object.assign({}, fbase, {mode: 'router', uplink_type: 'wifi', ethernet: 'net1', uplink: 'Home', uplink_status: 'disconnected'});
  f = await fixture(wbase);
  assert(f.radios.wifi.checked && f.els['st-uplink'].className === 'bad' && f.els['st-uplink'].textContent.includes('not connected'));
  await submit(f); assert.strictEqual(f.posts().length, 1); assert.strictEqual(f.posts()[0].options.body.get('UPLINK_PASSWORD'), '');
  f = await fixture(Object.assign({}, wbase, {uplink_status: 'connected'}));
  assert.strictEqual(f.els['st-uplink'].className, 'ok');

  /* Administration */
  f = await fixture(base); const admin = f.els['admin-form'].listeners.submit;
  f.els['admin-user'].value = 'ad min'; await admin({preventDefault() {}}); assert.strictEqual(f.posts().length, 0);
  f.els['admin-user'].value = 'admin'; f.els['admin-password'].value = 'admin-pass-1'; f.els['admin-confirm'].value = 'other-pass-1';
  await admin({preventDefault() {}}); assert(f.els['admin-msg'].textContent.includes('do not match'));
  f.els['admin-confirm'].value = 'admin-pass-1'; await admin({preventDefault() {}});
  p = f.posts()[0]; assert.strictEqual(p.url, '/admin_apply.html');
  assert.strictEqual(p.options.body.get('USER'), 'admin'); assert.strictEqual(p.options.body.get('PASSWORD'), 'admin-pass-1');
  assert(f.els['admin-msg'].textContent.includes('sign in')); assert.strictEqual(f.els['admin-password'].value, '');
  f = await fixture(base, {reply: 'ERROR: current password is incorrect'});
  f.els['admin-user'].value = 'admin'; f.els['admin-password'].value = 'admin-pass-1'; f.els['admin-confirm'].value = 'admin-pass-1';
  await f.els['admin-form'].listeners.submit({preventDefault() {}}); assert.strictEqual(f.els['admin-msg'].textContent, 'current password is incorrect');

  /* WireGuard */
  const WGK = 'YrZ7dX/8XFcP54QatyBWLDXipzhGnLWtvf1iPwG9bCA=';
  const withWg = w => Object.assign({}, base, {admin_password_set: 1, wireguard: Object.assign({enabled: 0, address: '', peer_public_key: '', endpoint: '', port: 51820, keepalive: 25, preshared_key_set: 0, public_key: 'cfMO=', state: 'off', status: 'Disabled', handshake_age: -1, rx_bytes: 0, tx_bytes: 0}, w)});
  f = await fixture(withWg({}));
  assert.strictEqual(f.els['st-wg'].textContent, 'Off'); assert.strictEqual(f.els['wg-public'].textContent, 'cfMO='); assert.strictEqual(f.els['wg-port'].value, '51820'); assert.strictEqual(f.els['wg-keepalive'].value, '25');
  const wgSubmit = f.els['wg-form'].listeners.submit;
  f.els['wg-enabled'].checked = true; await wgSubmit({preventDefault() {}}); assert.strictEqual(f.posts().length, 0); assert(f.els['wg-msg'].textContent.includes('tunnel address'));
  f.els['wg-address'].value = '10.8.0.30'; f.els['wg-peer'].value = WGK; f.els['wg-endpoint'].value = 'br.example';
  await wgSubmit({preventDefault() {}}); assert.strictEqual(f.posts().length, 0); assert(f.els['wg-msg'].textContent.includes('IPv4/prefix'));
  f.els['wg-address'].value = '10.8.0.30/24'; f.els['wg-peer'].value = 'short'; await wgSubmit({preventDefault() {}}); assert.strictEqual(f.posts().length, 0);
  f.els['wg-peer'].value = WGK; await wgSubmit({preventDefault() {}});
  p = f.posts()[0]; assert.strictEqual(p.url, '/wg_apply.html');
  assert.strictEqual(p.options.body.get('ADDRESS'), '10.8.0.30/24'); assert.strictEqual(p.options.body.get('PEER_PUBLIC_KEY'), WGK); assert.strictEqual(p.options.body.get('PRESHARED_KEY'), ''); assert.strictEqual(p.options.body.get('KEEPALIVE'), '25'); assert.strictEqual(p.options.body.get('DNS'), '1.1.1.1');
  f = await fixture(withWg({preshared_key_set: 1, enabled: 1, address: '10.8.0.30/24', peer_public_key: WGK, endpoint: 'br.example'}));
  assert(f.els['wg-psk-hint'].textContent.includes('keep'));
  await f.els['wg-form'].listeners.submit({preventDefault() {}}); assert.strictEqual(f.posts()[0].options.body.get('PRESHARED_KEY'), 'keep');
  f = await fixture(Object.assign(withWg({}), {admin_password_set: 0}));
  f.els['wg-enabled'].checked = true; f.els['wg-address'].value = '10.8.0.30/24'; f.els['wg-peer'].value = WGK; f.els['wg-endpoint'].value = 'br.example';
  await f.els['wg-form'].listeners.submit({preventDefault() {}}); assert.strictEqual(f.posts().length, 0); assert(f.els['wg-msg'].textContent.includes('admin password'));
  f = await fixture(withWg({enabled: 1, state: 'connected', status: 'Connected to 164.163.10.88:51820', handshake_age: 12, rx_bytes: 2048, tx_bytes: 512}));
  assert.strictEqual(f.els['st-wg'].className, 'ok'); assert(f.els['st-wg'].textContent.includes('handshake 12 s ago')); assert(f.els['st-wg'].textContent.includes('2.0 KB'));

  /* Watchdog, device name, restore */
  f = await fixture(withWg({enabled: 1, address: '10.8.0.30/24', peer_public_key: WGK, endpoint: 'br.example', watchdog: 0}));
  assert.strictEqual(f.els['wg-watchdog'].value, '0');
  f.els['wg-watchdog'].value = '3'; await f.els['wg-form'].listeners.submit({preventDefault() {}}); assert.strictEqual(f.posts().length, 0); assert(f.els['wg-msg'].textContent.includes('Watchdog'));
  f.els['wg-watchdog'].value = '30'; await f.els['wg-form'].listeners.submit({preventDefault() {}}); assert.strictEqual(f.posts()[0].options.body.get('WATCHDOG'), '30');
  f = await fixture(Object.assign({}, base, {mdns_name: 'extender'}));
  assert.strictEqual(f.els['mdns-name'].value, 'extender');
  f.els['mdns-name'].value = '-bad'; await f.els['mdns-save'].listeners.click(); assert.strictEqual(f.posts().length, 0);
  f.els['mdns-name'].value = 'tomada'; await f.els['mdns-save'].listeners.click();
  p = f.posts()[0]; assert.strictEqual(p.url, '/system_apply.html'); assert.strictEqual(p.options.body.get('ACTION'), 'name'); assert.strictEqual(p.options.body.get('NAME'), 'tomada');
  f = await fixture(base); f.els['restore-file'].files = [{name: 'x.txt', size: 100}];
  await f.els.restore.listeners.click(); assert.strictEqual(f.posts().length, 0); assert(f.els['backup-msg'].textContent.includes('admin password'));

  /* Tabs: Status, Network, VPN, Maintenance, System (no Wireless, no Security tab). #<tab>
   * selects a tab, #<id of a pane> also opens that pane; nothing else is redirected */
  assert.deepStrictEqual([...page.matchAll(/data-tab="([^"]+)"/g)].map(m => m[1]), ['status', 'network', 'vpn', 'maintenance', 'system']);
  assert(!/id="tab-(wireless|access|firewall|system2)"/.test(page) && !page.includes('data-tab="security"') && !page.includes('data-tab="wireless"'), 'no Security or Wireless tab');
  f = await fixture(fbase);
  assert(!f.els['tab-status'].hidden && f.els['tab-network'].hidden && f.els['tab-system'].hidden && f.els['tab-vpn'].hidden && f.els['tab-maint'].hidden);
  f = await fixture(fbase, {hash: '#vpn'}); assert(!f.els['tab-vpn'].hidden && f.els['tab-status'].hidden);
  f = await fixture(fbase, {hash: '#network'}); assert(!f.els['tab-network'].hidden);
  f = await fixture(fbase, {hash: '#maintenance'}); assert(!f.els['tab-maint'].hidden && f.els['tab-system'].hidden);
  f = await fixture(fbase, {hash: '#uplink'}); assert(!f.els['tab-status'].hidden, 'an id that is not a pane selects nothing else');
  for (const [hash, tab, h] of [['#admin', 'tab-system', 'h-admin'], ['#networks', 'tab-network', 'h-networks'], ['#firewall', 'tab-network', 'h-fwr-rules'],
    ['#startup', 'tab-system', 'h-startup'], ['#wireguard', 'tab-vpn', 'h-wg'], ['#radio', 'tab-network', 'h-radio'], ['#clients', 'tab-network', 'h-clacc'], ['#settings', 'tab-maint', 'h-backup'], ['#autorestart', 'tab-maint', 'h-reboot-at'], ['#restart', 'tab-maint', 'h-system'],
    ['#portfwd', 'tab-network', 'h-pfwd'], ['#routes', 'tab-network', 'h-routes'], ['#leds', 'tab-system', 'h-led'], ['#buttons', 'tab-system', 'h-btn']]) {
    f = await fixture(fbase, {hash});
    assert(!f.els[tab].hidden && f.els['tab-status'].hidden && f.pane(h).open, hash);
  }
  /* the page's own links point at panes */
  for (const [, id] of page.matchAll(/<a href="#([^"]+)"/g)) assert(model.panes.some(p => p.id === id), '#' + id);
  /* where the cards are now (each once, inside its tab, in this order) */
  {
    const order = [...page.matchAll(/<div class="tab" id="([^"]+)"|<h2 id="([^"]+)"/g)].reduce((o, m) => { if (m[1]) o.push([m[1]]); else o[o.length - 1].push(m[2]); return o; }, []);
    assert.deepStrictEqual(order, [
      ['tab-status', 'h-status', 'h-uplink', 'h-device', 'h-clients', 'h-events'],
      ['tab-network', 'h-internet', 'h-networks', 'h-radio', 'h-address', 'h-dhcpres', 'h-fwr-rules', 'h-pfwd', 'h-routes', 'h-clacc'],
      ['tab-vpn', 'h-wg'], ['tab-maint', 'h-system', 'h-reboot-at', 'h-backup', 'h-firmware', 'h-diag'], ['tab-system', 'h-admin', 'h-telnet', 'h-name', 'h-led', 'h-btn', 'h-startup']]);
    /* every card is a pane whose summary holds its h2, except Overview and the connection to the
     * main router: plain cards, always open */
    assert.deepStrictEqual([...page.matchAll(/<section class="card" aria-labelledby="([^"]+)"/g)].map(m => m[1]), ['h-status', 'h-uplink']);
    assert.strictEqual((page.match(/<section/g) || []).length, 2);
    assert(['h-status', 'h-uplink'].every(h => model.where[h].pane < 0), 'plain cards are not in a pane');
    assert.strictEqual(model.panes.length, order.reduce((n, t) => n + t.length - 1, 0) - 2, 'one pane per other card');
    model.panes.forEach(p => assert(p.h2 && page.includes('<summary><h2 id="' + p.h2 + '"'), p.h2));
    /* Internet and Wi-Fi networks: one form, one submit, at the end of the networks */
    const fa = page.indexOf('<form id="setup-form"'), form = page.slice(fa, page.indexOf('</form>', fa));
    assert(form.includes('id="h-internet"') && form.includes('id="h-networks"') && form.includes('id="net-list"'));
    assert.strictEqual(form.match(/type="submit"/g).length, 1); assert(form.indexOf('type="submit"') > form.indexOf('id="net-list"'));
    assert(!page.includes('form="setup-form"') && !page.includes('wifi-form') && !page.includes('apply-internet'));
    /* minimum signal in the radio card, speed limits and blocked devices in Client access */
    const inPane = id => model.panes[model.where[id].pane].h2;
    assert.strictEqual(inPane('cl-rssi'), 'h-radio'); assert.strictEqual(inPane('cl-down'), 'h-clacc'); assert.strictEqual(inPane('blocked-list'), 'h-clacc');
    ['allowed-list', 'acl-nets', 'acl-save', 'acl-mac', 'acl-name', 'acl-allow', 'acl-block'].forEach(id => assert.strictEqual(inPane(id), 'h-clacc', id));
    assert.strictEqual(inPane('fwr-edit'), 'h-fwr-rules');
    /* every pane closed in the markup (only the two plain Status cards are always open) */
    assert.deepStrictEqual(model.panes.filter(p => p.open).map(p => p.h2), []);
  }

  /* CPU card: averages over 1, 5 and 15 minutes, each with its interval (tenths of a percent) */
  {
    const m = /function cpuAverages\(d\) \{[\s\S]*?\n\}\n/.exec(code.replace(/\r\n/g, '\n'));
    assert(m, 'cpuAverages in index.js');
    const g = {cpuAverages: new Function(m[0] + 'return cpuAverages;')()};
    assert.strictEqual(g.cpuAverages({cpu_10s: 5, cpu_1m: 72, cpu_5m: 41, cpu_15m: 18}), '1 min 7% · 5 min 4% · 15 min 2%');
    assert.strictEqual(g.cpuAverages({cpu_10s: 5}), '5% over 10 s', 'older firmware without averages');
  }

  /* Panes: defaults without storage; remembered per h2 id; storage that fails is ignored */
  const pw1 = Object.assign({}, base, {admin_password_set: 1});
  f = await fixture(pw1);
  assert(['h-internet', 'h-networks', 'h-radio', 'h-device', 'h-clients', 'h-admin', 'h-startup', 'h-wg'].every(h => !f.pane(h).open), 'all closed by default');
  let st = storage({panes: JSON.stringify({'h-device': 0, 'h-radio': 1, 'h-internet': 0})});
  f = await fixture(pw1, {storage: st});
  assert(!f.pane('h-device').open && f.pane('h-radio').open && !f.pane('h-internet').open && !f.pane('h-clients').open && !f.pane('h-networks').open);
  f.toggle('h-networks'); f.toggle('h-radio');
  assert.deepStrictEqual(JSON.parse(st.data.panes), {'h-device': 0, 'h-radio': 0, 'h-internet': 0, 'h-networks': 1});
  f = await fixture(pw1, {storage: st});
  assert(f.pane('h-networks').open && !f.pane('h-radio').open, 'state kept across loads');
  f = await fixture(base, {storage: {getItem() { throw new Error('denied'); }, setItem() { throw new Error('denied'); }}});
  assert(!f.pane('h-internet').open && !f.pane('h-networks').open); f.toggle('h-networks'); assert(f.pane('h-networks').open, 'works without storage');
  /* a pane opened by the page (link) is not remembered */
  st = storage({panes: JSON.stringify({'h-startup': 0})});
  f = await fixture(pw1, {hash: '#startup', storage: st}); assert(f.pane('h-startup').open && JSON.parse(st.data.panes)['h-startup'] === 0);
  /* cards that need attention open whatever was remembered: no admin password, a failed startup line */
  st = storage({panes: JSON.stringify({'h-admin': 0, 'h-startup': 0})});
  f = await fixture(Object.assign({}, base, {admin_password_set: 0, startup: [{command: 'bogus', result: 'unknown command'}]}), {storage: st});
  assert(f.pane('h-admin').open && f.pane('h-startup').open);
  f = await fixture(Object.assign({}, base, {admin_password_set: 1, startup: [{command: 'x', result: 'ok'}]}), {storage: st});
  assert(!f.pane('h-admin').open && !f.pane('h-startup').open);
  /* a change in Internet opens the networks (they hold the Save button) */
  f = await fixture(fbase); assert(!f.pane('h-networks').open);
  f.pane('h-internet').listeners.change(); assert(f.pane('h-networks').open);
  /* a validation error opens the closed pane of the field and focuses it */
  f = await fixture(fbase); f.pane('h-internet').open = false;
  f.radios.cable.checked = false; f.radios.wifi.checked = true; f.els['setup-form'].listeners.change(); f.els.uplink.value = '';
  await submit(f); assert.strictEqual(f.posts().length, 0);
  assert(f.pane('h-internet').open && f.els.uplink.focused && f.els['setup-msg'].textContent.startsWith('Internet:'));
  f = await fixture(fbase); f.pane('h-networks').open = false; f.els['net1-address'].value = 'x';
  await submit(f); assert(f.pane('h-networks').open && f.els['net1-address'].focused && f.els['setup-msg'].className.includes('bad'));
  f = await fixture(fbase); f.pane('h-clacc').open = false; f.els['cl-up'].value = '500';
  await f.els['climits-save'].listeners.click(); assert(f.posts().length === 0 && f.pane('h-clacc').open && f.els['cl-up'].focused);

  /* Client limits: one POST for the three values; each part sends the saved value of the others */
  const lbase = Object.assign({}, base, {rssi_min: -70, rate_down: 10, rate_up: 5});
  f = await fixture(lbase);
  assert.strictEqual(f.els['cl-down'].value, '10'); assert.strictEqual(f.els['cl-up'].value, '5');
  f.els['cl-down'].value = '20';	/* not saved yet: not sent by the radio card */
  f.els['cl-rssi'].value = '-85'; await f.els['rssi-save'].listeners.click();
  p = f.posts()[0].options.body;
  assert.deepStrictEqual([p.get('ACTION'), p.get('RSSI'), p.get('DOWN'), p.get('UP')], ['clientlimits', '-85', '10', '5']);
  assert(f.els['rssi-msg'].textContent.includes('-85') && f.els['climits-msg'].textContent === '');
  await f.els['climits-save'].listeners.click();
  p = f.posts()[1].options.body;
  assert.deepStrictEqual([p.get('RSSI'), p.get('DOWN'), p.get('UP')], ['-85', '20', '5'], 'the signal saved before is kept');
  assert(f.els['climits-msg'].textContent.includes('20 Mbps'));
  f = await fixture(lbase); f.els['cl-up'].value = '0'; await f.els['climits-save'].listeners.click();
  p = f.posts()[0].options.body; assert.deepStrictEqual([p.get('RSSI'), p.get('DOWN'), p.get('UP')], ['-70', '10', '0'], 'a signal not in the list is kept too');
  f = await fixture(base); await f.els['rssi-save'].listeners.click();
  p = f.posts()[0].options.body; assert.deepStrictEqual([p.get('RSSI'), p.get('DOWN'), p.get('UP')], ['0', '0', '0']);

  /* Mode: from the uplink and the types of the active networks, the same words in Status and
   * under the Internet choices (live) */
  assert(!page.includes('Admin password</dt>') && !ids.includes('st-admin'), 'no admin password row in the overview');
  {	/* Overview: Services (Mode first) on the left, stacked first on a phone; Network on the right */
    const ov = page.slice(page.indexOf('id="h-status"'), page.indexOf('</details>', page.indexOf('id="h-status"')));
    assert(ov.indexOf('<h3>Services</h3>') >= 0 && ov.indexOf('<h3>Services</h3>') < ov.indexOf('<h3>Network</h3>'));
    assert(/<h3>Services<\/h3>\s*<dl>\s*<dt>Mode<\/dt><dd id="st-opmode">/.test(ov));
  }
  assert(page.includes('<strong>Ethernet cable</strong>') && page.includes('<strong>Wi-Fi</strong>') && !page.includes('(repeater)</strong>'));
  const bnets = fnets.map(x => Object.assign({}, x, {type: 'bridge', address: ''}));
  const mnets = fnets.map(x => Object.assign({}, x)); mnets[1] = Object.assign({}, mnets[1], {enabled: 1, ssid: 'house'});
  for (const [st0, text] of [[fbase, 'router (gateway)'], [wbase, 'Wi-Fi router (WISP)'],
    [Object.assign({}, fbase, {mode: 'ap', networks: bnets}), 'access point'], [Object.assign({}, wbase, {mode: 'repeater', networks: bnets}), 'repeater'],
    [Object.assign({}, fbase, {networks: mnets}), 'mixed: access point for the bridged networks, router for the NAT ones'],
    [Object.assign({}, wbase, {networks: mnets}), 'mixed: repeater for the bridged networks, router for the NAT ones']]) {
    f = await fixture(st0);
    assert.strictEqual(f.els['st-opmode'].textContent, text.charAt(0).toUpperCase() + text.slice(1), text);
    assert.strictEqual(f.els['mode-line'].textContent, 'Mode: ' + text, text);
  }
  f = await fixture(fbase);
  f.els['net1-type'].value = 'bridge'; f.els['setup-form'].listeners.change(); assert.strictEqual(f.els['mode-line'].textContent, 'Mode: access point');
  f.radios.cable.checked = false; f.radios.wifi.checked = true; f.els['setup-form'].listeners.change(); assert.strictEqual(f.els['mode-line'].textContent, 'Mode: repeater');
  f.els['net-count'].value = '2'; f.els['net2-type'].value = 'nat'; f.els['setup-form'].listeners.change();
  assert.strictEqual(f.els['mode-line'].textContent, 'Mode: mixed: repeater for the bridged networks, router for the NAT ones');
  assert.strictEqual(f.els['st-opmode'].textContent, 'Router (gateway)', 'the overview shows the saved state');

  /* Several NAT networks: reach, Internet, WireGuard */
  const nets = fnets.map(x => Object.assign({}, x));
  nets[1] = {id: 2, enabled: 1, ssid: 'guest', security: 'open', isolate: 1, type: 'nat', address: '10.0.2.1/24', reach: '', internet: 1, via: 'wan'};
  f = await fixture(Object.assign({}, wbase, {networks: nets}));
  assert.strictEqual(f.els['net-count'].value, '2'); assert(!f.els['net2-box'].hidden && f.els['net3-box'].hidden);
  assert.strictEqual(f.els['net2-ssid'].value, 'guest'); assert(f.els['net2-type'].value === 'nat' && f.els['net2-isolate'].checked);
  assert(f.els['net2-reach-net1'] && !f.els['net2-reach-net1'].checked);
  assert(f.els['st-nets'].textContent.includes('guest (NAT 10.0.2.1/24)'));
  f.els['net-count'].value = '3'; f.els['setup-form'].listeners.change(); assert(!f.els['net3-box'].hidden);
  f.els['net3-ssid'].value = 'iot'; f.els['net3-security'].value = 'wpa2';
  await submit(f); assert.strictEqual(f.posts().length, 0); assert(f.els['setup-msg'].textContent.includes('Network 3'));
  f.els['net3-password'].value = 'iot-pass-123'; f.els['net3-type'].value = 'nat'; f.els['net3-address'].value = '10.0.3.1/24';
  f.els['net3-reach-net1'].checked = true; f.els['net3-reach-net2'].checked = true; f.els['net3-internet'].checked = false;
  f.els['net2-via-wg'].checked = true;
  await submit(f);
  const b = f.posts()[0].options.body;
  assert.strictEqual(b.get('COUNT'), '3'); assert.strictEqual(b.get('SSID2'), 'guest'); assert.strictEqual(b.get('ADDRESS2'), '10.0.2.1/24'); assert.strictEqual(b.get('ISOLATE2'), '1');
  assert.strictEqual(b.get('SECURITY3'), 'wpa2'); assert.strictEqual(b.get('PASSWORD3'), 'iot-pass-123'); assert.strictEqual(b.get('ADDRESS3'), '10.0.3.1/24');
  assert.strictEqual(b.get('REACH3'), 'net1,net2'); assert.strictEqual(b.get('INTERNET3'), '0'); assert(!b.has('SSID4'));
  assert.strictEqual(b.get('VIA2'), 'wg'); assert.strictEqual(b.get('VIA3'), 'wan'); assert.strictEqual(b.get('ETHERNET'), 'net1');

  /* VLAN per bridged network: cable uplink only, 3-4094, distinct */
  f = await fixture(fbase);
  f.els['net-count'].value = '3'; f.els['net2-ssid'].value = 'house'; f.els['net3-ssid'].value = 'iot'; f.els['setup-form'].listeners.change();
  assert(!f.els['net2-vlan-box'].hidden && !f.els['net3-vlan-box'].hidden && !f.els['net2-vlan'].disabled, 'cable + bridge: VLAN shown');
  assert(!f.els['net1-vlan'] && !f.els['net1-vlan-box'], 'network 1 has no VLAN');
  f.els['net2-vlan'].value = '10'; f.els['net3-vlan'].value = '10'; await submit(f);
  assert.strictEqual(f.posts().length, 0); assert(f.els['setup-msg'].textContent.includes('already used by network 2'));
  for (const bad of ['2', '1', '4095', '010', 'x']) { f.els['net3-vlan'].value = bad; await submit(f); assert.strictEqual(f.posts().length, 0, bad); assert(f.els['setup-msg'].textContent.includes('3–4094')); }
  f.els['net3-vlan'].value = ' 4094 '; await submit(f);
  p = f.posts()[0].options.body;
  assert.strictEqual(p.get('UPLINK'), 'cable'); assert.strictEqual(p.get('TYPE2'), 'bridge'); assert.strictEqual(p.get('VLAN2'), '10'); assert.strictEqual(p.get('VLAN3'), '4094'); assert(!p.has('VLAN1') && !p.has('VLAN4'));
  f = await fixture(fbase);
  f.els['net-count'].value = '2'; f.els['net2-ssid'].value = 'house'; f.els['net2-vlan'].value = '10'; f.els['net2-type'].value = 'nat'; f.els['net2-address'].value = '10.0.2.1/24'; f.els['setup-form'].listeners.change();
  assert(f.els['net2-vlan-box'].hidden && f.els['net2-vlan'].disabled, 'NAT: VLAN hidden');
  await submit(f); assert.strictEqual(f.posts()[0].options.body.get('VLAN2'), '', 'NAT network: no VLAN sent');
  const vnets = fnets.map(x => Object.assign({}, x));
  vnets[1] = Object.assign({}, vnets[1], {enabled: 1, ssid: 'house', vlan: '30'});
  f = await fixture(Object.assign({}, fbase, {networks: vnets}));
  assert.strictEqual(f.els['net2-vlan'].value, '30'); assert(!f.els['net2-vlan-box'].hidden); assert(f.els['st-nets'].textContent.includes('house (bridge, VLAN 30)'));
  f.radios.cable.checked = false; f.radios.wifi.checked = true; f.els.ethernet.value = 'internet'; f.els.uplink.value = 'Home'; f.els['uplink-password'].value = 'uplink-pass-1'; f.els['setup-form'].listeners.change();
  assert(f.els['net2-vlan-box'].hidden && f.els['net2-vlan'].disabled, 'Wi-Fi uplink: VLAN hidden');
  await submit(f); p = f.posts()[0].options.body; assert.strictEqual(p.get('UPLINK'), 'wifi'); assert.strictEqual(p.get('VLAN2'), '', 'Wi-Fi uplink: no VLAN sent');

  /* Startup script: one field, one command per line, results of the last boot */
  f = await fixture(Object.assign({}, base, {startup: [{command: 'net route add a b c', result: 'ok'}, {command: 'bogus', result: 'unknown command'}].concat(Array(14).fill({command: '', result: ''}))}));
  assert.strictEqual(f.els['startup-script'].value, 'net route add a b c\nbogus');
  assert(!f.els['startup-results-title'].hidden); assert.strictEqual(f.els['startup-results'].children.length, 2);
  assert.strictEqual(f.els['startup-results'].children[1].className, 'bad');
  const su = f.els['startup-form'].listeners.submit;
  f.els['startup-script'].value = 'net route add a b c\nreboot'; await su({preventDefault() {}}); assert.strictEqual(f.posts().length, 0); assert(f.els['startup-msg'].textContent.includes('reboot'));
  f.els['startup-script'].value = Array(17).fill('x').join('\n'); await su({preventDefault() {}}); assert.strictEqual(f.posts().length, 0); assert(f.els['startup-msg'].textContent.includes('16'));
  f.els['startup-script'].value = 'net route add a b c\r\n\n  cfg set SYS_NAME x  \n\n'; await su({preventDefault() {}});
  p = f.posts()[0]; assert.strictEqual(p.url, '/startup_apply.html'); assert.strictEqual(p.options.body.get('SCRIPT'), 'net route add a b c\n\ncfg set SYS_NAME x');
  assert(f.els['startup-msg'].textContent.includes('next boot'));

  /* Firmware update */
  f = await fixture(base);
  await f.els['fw-check'].listeners.click(); assert(f.els['fw-msg'].textContent.includes('admin password')); assert.strictEqual(f.posts().length, 0);
  f = await fixture(Object.assign({}, base, {admin_password_set: 1}));
  f.els['fw-file'].files = [];
  await f.els['fw-install'].listeners.click(); assert(f.els['fw-msg'].textContent.includes('Choose')); assert.strictEqual(f.posts().length, 0);
  f.els['fw-file'].files = [{name: 'x.img', size: 50}];
  await f.els['fw-check'].listeners.click(); assert(f.els['fw-msg'].textContent.includes('not a firmware')); assert.strictEqual(f.posts().length, 0);

  /* System actions need confirmation */
  f = await fixture(base, {confirm: false}); await f.els.factory.listeners.click(); assert.strictEqual(f.posts().length, 0);
  f = await fixture(base); await f.els.factory.listeners.click(); assert.strictEqual(f.posts()[0].options.body.get('ACTION'), 'factory');
  f = await fixture(base); await f.els.reboot.listeners.click(); assert.strictEqual(f.posts()[0].options.body.get('ACTION'), 'reboot');

  /* Static page: the settings come from /wifi_state.html; settings tabs inert until then, retried */
  assert(!page.includes('<%') && !ids.includes('wifi-state'), 'no state embedded in the page (cacheable)');
  f = await fixture(fbase);
  assert(f.calls[0].url.startsWith('/wifi_state.html'), 'state requested at load');
  assert(['tab-network', 'tab-vpn', 'tab-maint', 'tab-system'].every(t => !f.els[t].inert));
  f = await fixture(fbase, {stateHang: true});
  assert(['tab-network', 'tab-vpn', 'tab-maint', 'tab-system'].every(t => f.els[t].inert), 'settings tabs inert before the state');
  assert.strictEqual(f.els['net1-ssid'].value, '', 'forms not filled before the state');
  f = await fixture(fbase, {stateFails: 2});
  assert.strictEqual(f.calls.filter(c => c.url.startsWith('/wifi_state.html')).length, 3, 'state retried');
  assert(!f.els['tab-network'].inert && f.els['net1-ssid'].value === 'Extender-A03E9C1D0E54');

  /* Log: FROM=<position> returns "<start> <end>" and the text from start (64 characters of
   * overlap); the page appends, and reads it all after a wrap or a restart */
  let ring = 'line one\n'.repeat(20);
  const logServer = url => {
    const from = /[?&]FROM=(\d+)/.exec(url), end = ring.length, oldest = Math.max(0, end - 32768);
    let start = oldest;
    if (from && +from[1] >= oldest + 64 && +from[1] <= end) start = +from[1] - 64;
    return start + ' ' + end + '\n' + ring.slice(start) + '\r\n';	/* as the device: the template's line break */
  };
  f = await fixture(base, {log: logServer});
  const logCalls = () => f.calls.filter(c => c.url.startsWith('/log.html'));
  const logText = () => f.els['log-view'].textContent;
  await f.els['log-refresh'].listeners.click();
  assert(logCalls()[0].url.includes('FROM=0')); assert.strictEqual(logText(), ring.trim().split('\n').join('\n'));
  ring += 'line two\n';
  await f.els['log-refresh'].listeners.click();
  assert(logCalls()[1].url.includes('FROM=180'), 'next request from the previous end');
  assert(logText().endsWith('line one\nline two') && logText().split('\n').length === 21, 'appended once');
  ring = 'boot again\n'.repeat(30);	/* restart that already wrote past the old position */
  await f.els['log-refresh'].listeners.click();
  assert.strictEqual(logCalls().length, 4, 'overlap mismatch: read again from 0'); assert(logCalls()[3].url.includes('FROM=0'));
  assert(!logText().includes('line') && logText().split('\n').length === 30);
  ring = 'short\n';	/* restart, position past the new end: the whole ring */
  await f.els['log-refresh'].listeners.click();
  assert.strictEqual(logText(), 'short'); assert.strictEqual(logCalls().length, 5);

  const tick = () => new Promise(r => setImmediate(r));

  /* Channel occupancy (Wi-Fi radio card): every access point of the scan, hidden ones included;
   * a 40 MHz network (ExtCH ABOVE) also on its second channel; colour by the strongest signal;
   * current channel and the least used of 1, 6 and 11 marked; a text summary */
  f = await fixture(fbase);
  assert(/id="chan-chart"[^>]*\shidden/.test(page) && /id="chan-legend"[^>]*\shidden/.test(page), 'hidden until a scan');
  f.els['chan-chart'].hidden = f.els['chan-legend'].hidden = true;
  await f.els['chan-scan'].listeners.click.call(f.els['chan-scan']);
  {
    const cols = f.els['chan-chart'].children, count = c => cols[c - 1].children[0].textContent, level = c => cols[c - 1].children[1].className;
    assert.strictEqual(cols.length, 13); assert(!f.els['chan-chart'].hidden && !f.els['chan-legend'].hidden);
    assert.deepStrictEqual([1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13].map(count), ['3', '1', '', '1', '', '2', '', '', '', '1', '1', '', '']);
    assert.strictEqual(level(1), 'good'); assert.strictEqual(level(4), 'warn'); assert.strictEqual(level(6), 'bad', 'strongest 76%'); assert.strictEqual(level(3), '');
    assert.strictEqual(cols[0].children[1].style.height, '100%'); assert.strictEqual(cols[5].children[1].style.height, '67%');
    assert(cols[5].className.includes('cur') && cols[5].children[2].textContent === '▲6');
    assert(cols[10].className.includes('sug') && cols[10].children[2].textContent === '★11', 'channel 11 has the least overlap');
    assert(f.els['chan-summary'].textContent.startsWith('8 access points found. Current channel 6: 2 networks.'));
    assert(f.els['chan-summary'].textContent.includes('Least used of 1, 6 and 11: channel 11'));
    assert(f.els['chan-detail'].textContent.includes('6: 2 networks, strongest 76%') && f.els['chan-detail'].textContent.includes('2: 1 network, strongest 5%'));
  }
  /* a scan in the Internet card fills it too; already on the best channel */
  f = await fixture(Object.assign({}, wbase, {channel: 11}));
  await f.els.scan.listeners.click.call(f.els.scan);
  assert(!f.els['chan-chart'].hidden && f.els['chan-summary'].textContent.includes('already the least used'));
  {
    const m = /function surveyAll\(raw\) \{[\s\S]*?\nfunction chanUse[\s\S]*?\n\}\n/.exec(code.replace(/\r\n/g, '\n'));
    assert(m, 'surveyAll and chanUse in index.js');
    const g = new Function(m[0] + 'return {surveyAll, chanUse};')();
    const head = survey.split('\n')[0];
    const row = (ch, sig, ext) => (String(ch).padEnd(4) + 'x'.padEnd(65) + 'aa:bb:cc:dd:ee:ff'.padEnd(20) + 'WPA2PSK/AES'.padEnd(23) + String(sig).padEnd(9) + '11b/g/n'.padEnd(7) + (' ' + ext).padEnd(7) + ' In');
    assert.deepStrictEqual(g.surveyAll(head + '\n' + row(9, 50, 'BELOW')).map(a => a.segs), [[9, 5]], 'BELOW: 4 channels down');
    assert.strictEqual(g.chanUse([], 6).suggest, 6, 'nothing around: the current channel stays');
    assert.strictEqual(g.chanUse([], 3).suggest, 1);
    assert.strictEqual(g.surveyAll('no table').length, 0);
  }

  /* Port forwarding: read when its pane opens; rules with their status; add with checks; one save */
  const pfData = {max: 16, available: 1, address: '192.168.1.221', networks: [1, 2],
    rules: [{on: 1, name: 'NAS', proto: 'tcp', ext: '8080', ip: '10.0.2.50', int: '80', active: 1, status: 'applied'}]};
  const rtData = {max: 16, routes: [{on: 1, dest: '10.9.0.0/16', gateway: '192.168.1.2', status: 'active'}]};
  const json = {'/port_fwd.html': pfData, '/routes.html': rtData};
  f = await fixture(fbase, {json});
  assert(!f.calls.some(c => c.url.startsWith('/port_fwd.html') || c.url.startsWith('/routes.html')), 'read only when the pane opens');
  f.toggle('h-pfwd'); await tick();
  assert(f.els['pf-where'].textContent.includes('192.168.1.221') && f.els['pf-where'].textContent.includes('networks 1, 2'));
  {
    const items = () => f.els['pf-list'].children, add = () => f.els['pf-add'].listeners.click();
    assert.strictEqual(items().length, 1);
    assert.strictEqual(items()[0].children[0].textContent, 'NAS: TCP 8080 → 10.0.2.50:80 ');
    assert(items()[0].children[1].textContent === 'applied' && items()[0].children[1].className.includes('good'));
    f.els['pf-ext'].value = '70-90'; f.els['pf-ip'].value = '10.0.1.5'; add();
    assert(f.els['pf-msg'].textContent.includes('TCP 80') && items().length === 1);
    f.els['pf-ext'].value = '8080'; f.els['pf-proto'].value = 'tcpudp'; add();
    assert(f.els['pf-msg'].textContent.includes('already forwarded'));
    f.els['pf-proto'].value = 'udp'; f.els['pf-ext'].value = '6000-6009'; f.els['pf-ip'].value = '10.0.1.300'; add();
    assert(f.els['pf-msg'].textContent.startsWith('Device address'));
    f.els['pf-ip'].value = '10.0.1.30'; f.els['pf-int'].value = '65530'; add();
    assert(f.els['pf-msg'].textContent.startsWith('Device port'));
    f.els['pf-int'].value = '7000'; f.els['pf-name'].value = 'a;b'; add();
    assert(f.els['pf-msg'].textContent.startsWith('Name'));
    f.els['pf-name'].value = 'Game'; add();
    assert.strictEqual(items().length, 2); assert.strictEqual(f.els['pf-ext'].value, '', 'fields cleared');
    assert.strictEqual(items()[1].children[0].textContent, 'Game: UDP 6000-6009 → 10.0.1.30:7000-7009 ');
    assert.strictEqual(items()[1].children[1].textContent, 'not saved');
    items()[0].children[2].listeners.click();	/* turn NAS off */
    assert.strictEqual(items()[0].children[2].textContent, 'Turn on');
    await f.els['pf-save'].listeners.click();
    p = f.posts()[0];
    assert.strictEqual(p.url, '/port_fwd_apply.html');
    assert.strictEqual(p.options.body.get('RULES'), '0;NAS;tcp;8080;10.0.2.50;80\n1;Game;udp;6000-6009;10.0.1.30;7000');
    assert(f.els['pf-msg'].textContent.includes('2 rules'));
    items()[0].children[3].listeners.click(); assert.strictEqual(items()[0].textContent, 'None.');
  }
  f = await fixture(fbase, {json: {'/port_fwd.html': {max: 16, available: 0, address: '', networks: [], rules: []}}, reply: 'ERROR: rule 1: protocol must be tcp, udp or tcpudp'});
  f.toggle('h-pfwd'); await tick();
  assert(f.els['pf-where'].textContent.startsWith('Not available') && f.els['pf-list'].children[0].textContent === 'None.');
  await f.els['pf-save'].listeners.click();
  assert.strictEqual(f.posts()[0].options.body.get('RULES'), ''); assert.strictEqual(f.els['pf-msg'].textContent, 'rule 1: protocol must be tcp, udp or tcpudp');
  /* a pane left open is read at the start */
  f = await fixture(fbase, {json, storage: storage({panes: JSON.stringify({'h-pfwd': 1, 'h-routes': 1})})}); await tick();
  assert(f.calls.some(c => c.url.startsWith('/port_fwd.html')) && f.calls.some(c => c.url.startsWith('/routes.html')));
  assert.strictEqual(f.els['rt-list'].children.length, 1);

  /* Static routes */
  f = await fixture(fbase, {json});
  f.toggle('h-routes'); await tick();
  {
    const items = () => f.els['rt-list'].children, add = () => f.els['rt-add'].listeners.click();
    assert.strictEqual(items()[0].children[0].textContent, '10.9.0.0/16 via 192.168.1.2 ');
    assert(items()[0].children[1].className.includes('good'));
    f.els['rt-dest'].value = '10.9.0.0'; f.els['rt-gw'].value = '10.0.1.254'; add(); assert(f.els['rt-msg'].textContent.startsWith('Destination'));
    f.els['rt-dest'].value = '10.9.1.0/16'; add(); assert(f.els['rt-msg'].textContent.includes('already in the list'), 'the same network');
    f.els['rt-dest'].value = '172.16.5.9/24'; f.els['rt-gw'].value = 'gw'; add(); assert(f.els['rt-msg'].textContent.startsWith('Gateway'));
    f.els['rt-gw'].value = '10.0.1.254'; add();
    assert.strictEqual(items().length, 2); assert.strictEqual(items()[1].children[0].textContent, '172.16.5.0/24 via 10.0.1.254 ');
    await f.els['rt-save'].listeners.click();
    p = f.posts()[0];
    assert.strictEqual(p.url, '/routes_apply.html');
    assert.strictEqual(p.options.body.get('ROUTES'), '1;10.9.0.0/16;192.168.1.2\n1;172.16.5.0/24;10.0.1.254');
  }

  /* LEDs: on (empty), off, or off in a window; ACTION=led */
  f = await fixture(base);
  assert.strictEqual(f.els['led-mode'].value, 'on'); assert(f.els['led-night'].hidden);
  await f.els['led-save'].listeners.click();
  assert.deepStrictEqual([f.posts()[0].options.body.get('ACTION'), f.posts()[0].options.body.get('LED')], ['led', 'on']);
  f = await fixture(Object.assign({}, base, {led: '22:30-07:00', led_off: 1}));
  assert.strictEqual(f.els['led-mode'].value, 'night'); assert(!f.els['led-night'].hidden);
  assert.strictEqual(f.els['led-from'].value, '22:30'); assert.strictEqual(f.els['led-to'].value, '07:00'); assert.strictEqual(f.els['led-msg'].textContent, 'Now: off.');
  await f.els['led-save'].listeners.click();
  assert.strictEqual(f.posts()[0].options.body.get('LED'), '22:30-07:00'); assert(f.els['led-msg'].textContent.includes('22:30 to 07:00'));
  f.els['led-to'].value = '22:30'; await f.els['led-save'].listeners.click(); assert.strictEqual(f.posts().length, 1); assert(f.els['led-msg'].className.includes('bad'));
  f.els['led-mode'].value = 'off'; f.els['led-mode'].listeners.change(); assert(f.els['led-night'].hidden);
  await f.els['led-save'].listeners.click(); assert.strictEqual(f.posts()[1].options.body.get('LED'), 'off');
  f = await fixture(Object.assign({}, base, {led: 'off'})); assert.strictEqual(f.els['led-mode'].value, 'off');

  /* LED functions: only the configured LEDs are shown (compacted, order kept), Add LED up to
   * five, Remove moves the rows below up; Save sends LED1..LED5 compacted, the rest empty */
  const rowsShown = f => [1, 2, 3, 4, 5].filter(n => !f.els['led' + n + '-row'].hidden).length;
  const ledPost = f => ['LED1', 'LED2', 'LED3', 'LED4', 'LED5'].map(k => f.posts()[f.posts().length - 1].options.body.get(k));
  f = await fixture(base);
  assert.strictEqual(rowsShown(f), 0, 'no LED configured: no rows'); assert(!f.els['led-add'].disabled);
  await f.els['led-save'].listeners.click();
  assert.deepStrictEqual(ledPost(f), ['', '', '', '', '']);
  const nul = {pin: null, level: 'high', function: 'hardware'};
  f = await fixture(Object.assign({}, base, {led_pins: [37, 39, 40, 41, 42, 43, 44],
    leds: [{pin: 44, level: 'low', function: 'activity'}, nul, {pin: 11, level: 'high', function: 'uplink'}, nul, {pin: 39, level: 'high', function: 'on'}]}));
  assert.strictEqual(rowsShown(f), 3); assert(!f.els['led3-row'].hidden && f.els['led4-row'].hidden);
  assert.deepStrictEqual(f.els['led1-pin'].children.map(o => o.value), ['', '37', '39', '40', '41', '42', '43', '44', '11']);
  assert.strictEqual(f.els['led1-pin'].children[7].textContent, 'GPIO44 (Wi-Fi LED)');
  assert(f.els['led1-pin'].children[8].textContent.includes('not usable now'), 'a saved pin that is not usable stays visible');
  assert.deepStrictEqual([f.els['led1-pin'].value, f.els['led1-level'].value, f.els['led1-func'].value], ['44', 'low', 'activity']);
  assert.deepStrictEqual([f.els['led2-pin'].value, f.els['led2-func'].value], ['11', 'uplink'], 'gaps of the saved list are closed');
  assert.deepStrictEqual([f.els['led3-pin'].value, f.els['led3-func'].value], ['39', 'on']);
  await f.els['led-save'].listeners.click();
  assert.deepStrictEqual(ledPost(f), ['44;low;activity', '11;high;uplink', '39;high;on', '', '']);
  /* remove the first: the others move up, in order; the removed pin is sent as empty */
  f.els['led1-remove'].listeners.click();
  assert.strictEqual(rowsShown(f), 2); assert.deepStrictEqual([f.els['led1-pin'].value, f.els['led2-pin'].value], ['11', '39']);
  await f.els['led-save'].listeners.click();
  assert.deepStrictEqual(ledPost(f), ['11;high;uplink', '39;high;on', '', '', '']);
  /* add: a new empty row needs a pin; one pin per LED; at most five */
  f.els['led-add'].listeners.click();
  assert.strictEqual(rowsShown(f), 3); assert.deepStrictEqual([f.els['led3-pin'].value, f.els['led3-level'].value, f.els['led3-func'].value], ['', 'high', 'hardware']);
  let n0 = f.posts().length;
  await f.els['led-save'].listeners.click(); assert.strictEqual(f.posts().length, n0); assert(f.els['led-msg'].textContent.includes('LED 3: choose a GPIO pin'));
  f.els['led3-pin'].value = '39'; await f.els['led-save'].listeners.click();
  assert.strictEqual(f.posts().length, n0, 'one pin per LED'); assert(f.els['led-msg'].textContent.includes('already used by LED 2'));
  f.els['led3-pin'].value = '37'; f.els['led3-level'].value = 'low'; f.els['led3-func'].value = 'signal';
  f.els['led-add'].listeners.click(); f.els['led4-pin'].value = '40';
  f.els['led-add'].listeners.click(); f.els['led5-pin'].value = '41';
  assert.strictEqual(rowsShown(f), 5); assert(f.els['led-add'].disabled, 'Add LED is disabled at five');
  f.els['led-add'].listeners.click(); assert.strictEqual(rowsShown(f), 5);
  await f.els['led-save'].listeners.click(); assert(f.els['led-msg'].className.includes('good'));
  assert.deepStrictEqual(ledPost(f), ['11;high;uplink', '39;high;on', '37;low;signal', '40;high;hardware', '41;high;hardware']);
  /* remove in the middle: order kept, Add LED enabled again; remove all: everything empty */
  f.els['led3-remove'].listeners.click();
  assert.deepStrictEqual([1, 2, 3, 4].map(n => f.els['led' + n + '-pin'].value), ['11', '39', '40', '41']); assert(!f.els['led-add'].disabled);
  [4, 3, 2, 1].forEach(n => f.els['led' + n + '-remove'].listeners.click());
  assert.strictEqual(rowsShown(f), 0);
  await f.els['led-save'].listeners.click(); assert.deepStrictEqual(ledPost(f), ['', '', '', '', '']);
  f = await fixture(Object.assign({}, base, {led_pins: [39], leds: [nul, nul, nul, nul, nul]}), {reply: 'ERROR: LED 1: GPIO 39 cannot be used (x)'});
  assert.strictEqual(rowsShown(f), 0);
  f.els['led-add'].listeners.click();
  assert.deepStrictEqual(f.els['led1-pin'].children.map(o => o.value), ['', '39']);
  f.els['led1-pin'].value = '39'; f.els['led1-func'].value = 'on'; await f.els['led-save'].listeners.click();
  assert.strictEqual(f.posts()[0].options.body.get('LED1'), '39;high;on'); assert(f.els['led-msg'].className.includes('bad'));

  /* Wi-Fi access lists (Client access): policy per active network, lists with Remove, manual add */
  {
    const anets = [{id: 1, enabled: 1, ssid: 'Home'}, {id: 2, enabled: 1, ssid: 'Guests'}, {id: 3, enabled: 0, ssid: 'Off'}];
    const acl = {networks: anets, blocked: [{mac: 'aa:bb:cc:dd:ee:01', name: ''}], allowed: [{mac: 'aa:bb:cc:dd:ee:02', name: 'TV'}], allow_nets: [2, 3]};
    const items = ul => ul.children.map(li => li.children.length ? li.children[0].textContent : li.textContent);
    f = await fixture(Object.assign({}, base, acl));
    assert.deepStrictEqual(f.els['acl-nets'].children.map(d => d.children[0].textContent), ['Network 1 (Home)', 'Network 2 (Guests)'], 'only the active networks');
    assert.deepStrictEqual([f.els['acl-net1'].value, f.els['acl-net2'].value], ['all', 'allowed']);
    assert.deepStrictEqual(items(f.els['allowed-list']), ['TV · aa:bb:cc:dd:ee:02']); assert.deepStrictEqual(items(f.els['blocked-list']), ['aa:bb:cc:dd:ee:01']);
    /* save: the shown choices, plus the saved choice of a network not active (3) */
    f.els['acl-net1'].value = 'allowed'; await f.els['acl-save'].listeners.click();
    let b = f.posts()[0].options.body;
    assert.deepStrictEqual([b.get('ACTION'), b.get('ALLOW_NETS')], ['wifiaccess', '1,2,3']); assert(f.els['acl-msg'].className.includes('good'));
    f.els['acl-net1'].value = 'all'; f.els['acl-net2'].value = 'all'; await f.els['acl-save'].listeners.click();
    assert.strictEqual(f.posts()[1].options.body.get('ALLOW_NETS'), '3');
    /* manual add: MAC checked, name optional (absent keeps the saved one), up to 16 bytes, no ; or = */
    let n0 = f.posts().length;
    f.els['acl-mac'].value = 'aa:bb:cc:dd:ee'; await f.els['acl-allow'].listeners.click();
    assert.strictEqual(f.posts().length, n0); assert(f.els['acl-add-msg'].textContent.includes('aa:bb:cc:dd:ee:ff'));
    f.els['acl-mac'].value = 'AA-BB-CC-DD-EE-01'; f.els['acl-name'].value = 'a;b'; await f.els['acl-allow'].listeners.click();
    assert.strictEqual(f.posts().length, n0);
    f.els['acl-name'].value = 'é'.repeat(9); await f.els['acl-allow'].listeners.click(); assert.strictEqual(f.posts().length, n0, '18 bytes');
    f.els['acl-name'].value = 'Phone'; await f.els['acl-allow'].listeners.click();
    b = f.posts()[n0].options.body;
    assert.deepStrictEqual([b.get('ACTION'), b.get('OP'), b.get('MAC'), b.get('NAME')], ['client', 'allow', 'aa:bb:cc:dd:ee:01', 'Phone']);
    assert.deepStrictEqual(items(f.els['allowed-list']), ['TV · aa:bb:cc:dd:ee:02', 'Phone · aa:bb:cc:dd:ee:01']);
    assert.deepStrictEqual(items(f.els['blocked-list']), ['None.'], 'allowing unblocks');
    assert.strictEqual(f.els['acl-mac'].value, '');
    f.els['acl-mac'].value = 'aa:bb:cc:dd:ee:02'; await f.els['acl-block'].listeners.click();
    b = f.posts()[n0 + 1].options.body; assert.strictEqual(b.get('OP'), 'block'); assert.strictEqual(b.get('NAME'), null, 'no name typed: the saved one is kept');
    assert.deepStrictEqual(items(f.els['blocked-list']), ['TV · aa:bb:cc:dd:ee:02']); assert.deepStrictEqual(items(f.els['allowed-list']), ['Phone · aa:bb:cc:dd:ee:01']);
    /* Remove */
    await f.els['blocked-list'].children[0].children[1].listeners.click();
    b = f.posts()[n0 + 2].options.body; assert.deepStrictEqual([b.get('OP'), b.get('MAC')], ['remove', 'aa:bb:cc:dd:ee:02']);
    assert.deepStrictEqual(items(f.els['blocked-list']), ['None.']);
    /* a network limited to the allowed devices needs one allowed device */
    f = await fixture(Object.assign({}, base, acl, {allowed: [], allow_nets: []}));
    f.els['acl-net2'].value = 'allowed'; await f.els['acl-save'].listeners.click();
    assert.strictEqual(f.posts().length, 0); assert(f.els['acl-msg'].textContent.includes('Allow at least one device'));
    /* firmware refusal shown, lists unchanged */
    f = await fixture(Object.assign({}, base, acl), {reply: 'ERROR: this device (aa:bb:cc:dd:ee:02) is connected to network 2 and is not allowed'});
    await f.els['allowed-list'].children[0].children[1].listeners.click();
    assert(f.els['allowed-msg'].className.includes('bad') && f.els['allowed-msg'].textContent.includes('connected to network 2'));
    assert.deepStrictEqual(items(f.els['allowed-list']), ['TV · aa:bb:cc:dd:ee:02']);
    /* name cleaned for the firmware */
    const clean = /function aclCleanName\(name\) \{[\s\S]*?\n\}\n/.exec(code.replace(/\r\n/g, '\n'))[0];
    const aclClean = vm.runInNewContext(clean + 'aclCleanName', {TextEncoder, Array, String, ACL_NAME_BYTES: 16});
    assert.strictEqual(aclClean(' Jo;hn=s iPhone 15 Pro '), 'Johns iPhone 15 ');
    assert.strictEqual(new TextEncoder().encode(aclClean('è'.repeat(12))).length, 16);
  }
  console.log('PASS: Wi-Fi access lists (policy per network, allowed and blocked devices, manual add, refusals)');

  console.log('PASS: channel occupancy, port forwarding, static routes and LED cards (night setting, LED functions)');
  console.log('PASS: status rendering, mode, scan parsing and selection, tabs and collapsible panes (defaults, remembered state, links, attention, validation), client limits, Internet (cable/Wi-Fi) and networks (NAT/bridge) setup, admin, WireGuard and startup script validation, POST fields, system actions');
})().catch(e => { console.error(e); process.exitCode = 1; });
