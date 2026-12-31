const fs = require('fs'), vm = require('vm'), assert = require('assert');
/* the devices limit comes from the firmware's one definition (DEV_MAX in wifi_acl.h), not from a number of this test */
const DEVICES_MAX = +fs.readFileSync(require('path').join(__dirname, '../ra305x_ap_adv/ra305x_router/include/wifi_acl.h'), 'utf8').match(/#define DEV_MAX\s+(\d+)/)[1];
const page = fs.readFileSync(process.argv[2], 'utf8');
/* the page's code is in index.js next to index.html (loaded by <script src="/index.js"> at the end of body) */
const code = fs.readFileSync(require('path').join(require('path').dirname(process.argv[2]), 'index.js'), 'utf8');
/* the Group tab's code, loaded by index.js when the tab is shown (run in the page's context) */
const groupCode = fs.readFileSync(require('path').join(require('path').dirname(process.argv[2]), 'group.js'), 'utf8');
/* the tab modules, loaded by index.js the first time their tab is shown (run in the page's context) */
const modSrc = {};
['network', 'vpn', 'system', 'maint'].forEach(n => { modSrc['/' + n + '.js'] = fs.readFileSync(require('path').join(require('path').dirname(process.argv[2]), n + '.js'), 'utf8'); });
const qrCode = fs.readFileSync(require('path').join(require('path').dirname(process.argv[2]), 'qr.js'), 'utf8');
const qrRead = require('./qr_test.js').decode;
/* text assertions and extractions by regex look in all the page's code: where a function lives is not what they test */
const allCode = code + Object.values(modSrc).join('\n');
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

/* attributes of the control with this id, from the markup */
const tagOf = id => (new RegExp('<(?:input|select|textarea|small|p)\\b[^>]*\\sid="' + id + '"[^>]*>').exec(page) || [''])[0];
const attrOf = (id, a) => (new RegExp('\\s' + a + '="([^"]*)"').exec(tagOf(id)) || [])[1];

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
    attrs: {}, setAttribute(k, v) { this.attrs[k] = String(v); }, getAttribute(k) { return k in this.attrs ? this.attrs[k] : null; }, removeAttribute(k) { delete this.attrs[k]; }, select() {}, remove() {},
    /* contains(): itself or a descendant */
    contains(n) { const has = e => e === n || (e.children || []).some(has); return has(el); },
    focus() { this.focused = true; }};
  Object.defineProperty(el, 'textContent', {get() { return el._text || ''; }, set(v) { el._text = String(v); if (v === '') el.children = []; }});
  return el;
}

/* the parts of the n-th card of the Group tab */
function card(f, n) {
  const c = f.els['grp-peers'].children[n], [head, seen, dl, acts, result, det, note] = c.children, v = i => dl.children[i].children[1];
  const [open, identify, sync, restart] = acts.children, more = det.children[1].children, dd = {};
  ['ip', 'channel', 'cpu', 'mem', 'accept'].forEach((k, i) => { dd[k] = more[2 * i + 1]; });
  return {el: c, name: head.children[0], role: head.children[1], badge: head.children[2], seen, uplink: v(0), clients: v(1), fw: v(2), up: v(3), acts, open, btns: {identify, sync, restart}, result, det, dd, note};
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
  /* the "Advanced" box around the BSSID field (not a pane) */
  const uplinkAdv = element(''), bssidClosest = els['uplink-bssid'].closest;
  els['uplink-bssid'].closest = sel => sel === 'details.adv' ? uplinkAdv : bssidClosest(sel);
  const reg = c => { if (c.id) els[c.id] = c; if (!c.closest) c.closest = els['net-list'].closest; (c.children || []).forEach(reg); return c; };
  els['net-list'].appendChild = reg;
  ['acl-nets', 'dv-list', 'dv-new'].forEach(id => { els[id].appendChild = c => { els[id].children.push(c); return reg(c); }; });
  els['scan-table'].tBodies = [element('tbody')];
  const calls = [], loc = {hash: opts.hash || '', hostname: opts.hostname || '', reloads: 0, reload() { loc.reloads++; }}, copied = [], scripts = [];
  /* scripts index.js appends to the body: group.js and the tab modules, run in the page's context.
   * opts.loadFail: {url: n}, the first n loads of url fail (onerror); opts.loadHold: [url], onload is
   * held until f.release(url); opts.modPatch: {url: fn}, rewrites the source of a module */
  const scriptSrc = Object.assign({'/group.js': groupCode, '/qr.js': qrCode}, modSrc), stateAt = [], held = {}, failLeft = Object.assign({}, opts.loadFail);
  let stateOk = 0;
  const docL = {}, winL = {}, timers = [];
  const navTabs = ['status', 'network', 'vpn', 'group', 'maintenance', 'system'].map(n => {
    const b = element('button'); b.setAttribute('data-tab', n); b.getAttribute = k => k in b.attrs ? b.attrs[k] : null; return b;
  });
  const runScript = s => { const patch = opts.modPatch && opts.modPatch[s.src]; vm.runInContext(patch ? patch(scriptSrc[s.src]) : scriptSrc[s.src], context); s.onload(); };
  const body = {children: [],
    appendChild(s) {
      if (!s || !(s.src in scriptSrc)) return s;
      scripts.push(s.src); stateAt.push(stateOk); s.parentNode = body; body.children.push(s);
      if (failLeft[s.src] > 0) { failLeft[s.src]--; if (s.onerror) s.onerror(); return s; }
      if ((opts.loadHold || []).includes(s.src)) { held[s.src] = () => runScript(s); return s; }
      runScript(s); return s;
    },
    removeChild(s) { body.children = body.children.filter(x => x !== s); s.parentNode = null; return s; }};
  let current = Object.assign({}, state), stateFails = opts.stateFails || 0;
  const context = {TextEncoder, TextDecoder, URLSearchParams, Uint8Array, AbortSignal: opts.noTimeout ? {} : AbortSignal, AbortController, navigator: opts.navigator || {}, FormData: class { append(k, v) { this[k] = v; } }, console, Promise, Object, Math, Date, JSON,
    setTimeout(fn, ms) { if (opts.manualTimers && ms >= 400) { timers.push({fn, ms}); return timers.length; } fn(); }, clearTimeout(id) { if (timers[id - 1]) timers[id - 1].dead = true; }, setInterval(fn) { if (opts.intervals) opts.intervals.push(fn); }, clearInterval() {},
    window: {addEventListener(type, fn) { winL[type] = fn; }, confirm(q) { if (opts.confirms) opts.confirms.push(q); return opts.confirm !== false; }, prompt(q, d) { if (opts.prompts) opts.prompts.push([q, d]); return opts.promptReply === undefined ? null : opts.promptReply; }, getSelection: opts.getSelection},
    location: loc, history: {replaceState() {}},
    document: {hidden: false, body, addEventListener(type, fn) { (docL[type] = docL[type] || []).push(fn); }, execCommand(c) { copied.push(c); return opts.copyOk !== false; }, getElementById(id) { return els[id]; }, createElement(tag) { return element(tag); }, createTextNode(t) { return {textContent: t}; },
      querySelectorAll(sel) { return sel === 'details.pane' ? paneEls : sel === 'nav.tabs button' ? navTabs : []; }},
    async fetch(url, options = {}) {
      if (opts.web && url.startsWith('https:')) return opts.web(url, options);	/* another site */
      calls.push({url, options});
      if (url.startsWith('/wifi_scan.html')) { assert.strictEqual(options.method, 'POST', 'the scan is a POST'); return {async json() { return {error: '', raw: opts.survey || survey}; }}; }
      if (url.startsWith('/log.html')) return {async text() { return opts.log(url); }};
      /* other JSON pages of a test (port forwarding, routes): opts.json[path] */
      const jsonPage = options.method !== 'POST' && Object.keys(opts.json || {}).find(k => url.startsWith(k));
      if (jsonPage) { const v = opts.json[jsonPage]; return {async json() { return typeof v === 'function' ? v(url) : v; }}; }
      if (options.method === 'POST') {
        if (url === '/wifi_key.html') {
          const n = options.body.get('NET'), t = opts.key ? await opts.key(+n) : JSON.stringify({net: +n, hidden: 0, password: 'saved-key-' + n, ssid: current.networks[n - 1].ssid});
          return {ok: true, status: 200, async text() { return t; }};
        }
        /* opts.postFail(url): the network error to throw instead of an answer; opts.status: HTTP status of the reply */
        const fail = opts.postFail && opts.postFail(url);
        if (fail) throw fail;
        return {ok: !opts.status || opts.status < 400, status: opts.status || 200, async text() { return (typeof opts.reply === 'function' ? opts.reply(url, options) : opts.reply) || 'OK\n'; }};
      }
      if (url.startsWith('/wifi_state.html')) {
        if (opts.stateHang) return new Promise(() => {});
        if (stateFails > 0) { stateFails--; throw new Error('timeout'); }
        stateOk++;
      }
      return {async json() { return current; }};
    }};
  if (opts.storage) context.localStorage = opts.storage;
  vm.runInNewContext(code, context);
  /* the page reads the settings from /wifi_state.html after loading: let that finish */
  await new Promise(r => setImmediate(r));
  const pane = h => els[h].closest('details.pane');
  const settle = () => new Promise(r => setImmediate(r));
  const fx = {timers: opts.intervals, ctx: context, els, radios, calls, pane, loc, copied, scripts, stateAt, body, doc: context.document, posts: () => calls.filter(c => c.options.method === 'POST' && !/^\/wifi_(scan|key)\.html/.test(c.url)),
    /* the user clicks the title of a pane: click (before), then the browser toggles it */
    toggle(h) { const d = pane(h); d.summary.listeners.click(); d.open = !d.open; if (d.listeners.toggle) d.listeners.toggle(); },
    fireDoc(type, target) { (docL[type] || []).forEach(fn => fn({type, target})); },
    /* a reload or close of the tab: true when the browser would ask before leaving */
    warns() { let asked = false; if (winL.beforeunload) winL.beforeunload({preventDefault() { asked = true; }}); return asked; },
    /* the user clicks a tab button (the page shows the tab, and loads its module the first time) */
    async tab(name) { navTabs.find(b => b.attrs['data-tab'] === name).listeners.click(); await settle(); await settle(); },
    /* a submit event as the browser sends it: the capture listeners of the document first (the page's guard),
     * then the listener of the form; {prevented, handled (a listener of the form ran), done (its result)} */
    submit(id) {
      const ev = {target: els[id], defaultPrevented: false, stopped: false, preventDefault() { ev.defaultPrevented = true; }, stopImmediatePropagation() { ev.stopped = true; }};
      (docL.submit || []).forEach(fn => { if (!ev.stopped) fn(ev); });
      const r = {handled: false, done: null};
      if (!ev.stopped && els[id].listeners.submit) { r.handled = true; r.done = els[id].listeners.submit(ev); }
      r.prevented = ev.defaultPrevented; return r;
    },
    /* the timers of 400 ms or more, when opts.manualTimers: not run until fire(), which may stop at the delay max */
    fire(max) { timers.filter(t => !t.dead && !(t.ms > max)).forEach(t => { t.dead = true; t.fn(); }); },
    delays() { return timers.filter(t => !t.dead).map(t => t.ms); },
    /* a held module finishes loading (opts.loadHold) */
    async release(url) { const r = held[url]; delete held[url]; r(); await settle(); await settle(); }};
  /* Unless the test is about the lazy loading (opts.lazy) or opens a tab with the address (opts.hash):
   * every tab module is already loaded, as the tests of each tab expect (the tab module is part of
   * the page): visit the tabs and go back to Status. The loads are not in f.scripts. */
  if (!opts.lazy && !opts.hash && !opts.stateHang) {
    for (const n of ['network', 'system', 'maintenance', 'vpn', 'status']) await fx.tab(n);
    scripts.splice(0, scripts.length, ...scripts.filter(u => !(u in modSrc)));
    stateAt.length = scripts.length;
  }
  return fx;
}
const base = {busy: 0, revision: 3, error: 0, saved: 1, mode: 'ap', ssid: 'Extender-A03E9C1D0E54', uplink: 'ECOSAPClient', channel: 6,
  security: 'WPA2PSK', device_security: 'open', admin_user: 'admin', admin_password_set: 0, telnet: 0, chip: 'MT7628KN', version: '1.0', build: 1700000000, uptime: 3700, last_restart: 'scheduled'};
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
  /* conflicts with the main router's network: what to do, on the Status tab */
  assert.strictEqual(f.els['st-apply'].textContent, '');
  {
    const w = await fixture(Object.assign({}, fbase, {cable_loop: 1, net_overlap: 1}));
    assert(/cable is connected to the same network as the Wi-Fi uplink\. Unplug it or set the uplink to Ethernet\./.test(w.els['st-apply'].textContent) && w.els['st-apply'].className.includes('bad'));
    assert(/Network 1 \(Extender-A03E9C1D0E54\) uses the same addresses as the main router.*choose another address range/.test(w.els['st-apply'].textContent));
  }
  /* refused restarts: each incomplete case names its own remedy */
  {
    const fw = c => Object.assign({}, fbase, {firmware: {busy: 0, state: 'failed', error: 'x', incomplete: 1, cal_incomplete: c}});
    const c = await fixture(fw(1)), i = await fixture(fw(0));
    assert(/calibration restore did not complete.*ramboot cal-restore/.test(c.els['st-apply'].textContent) && c.els['st-apply'].className.includes('bad'));
    assert(!/installed again/.test(c.els['st-apply'].textContent));
    assert(/firmware install did not complete.*installed again/.test(i.els['st-apply'].textContent) && !/cal-restore/.test(i.els['st-apply'].textContent));
  }
  assert(!f.els['admin-open-warn'].hidden && /download the settings backup/.test(page) && /Wi-Fi, uplink and admin passwords/.test(page), 'no admin password: warning in Access about the backup');
  assert(f.els['st-telnet'].textContent.startsWith('Disabled'));
  assert.strictEqual(f.els['st-uptime'].textContent, '1 h 1 min');
  assert.strictEqual(f.els['st-lastrestart'].textContent, 'Scheduled restart', 'Last restart: the reason read at boot');
  { const g = await fixture(Object.assign({}, fbase, {last_restart: 'power_on'})), h = await fixture(Object.assign({}, fbase, {last_restart: 'new_reason'})), n = await fixture(Object.assign({}, fbase, {last_restart: undefined}));
    assert(/^Power on/.test(g.els['st-lastrestart'].textContent) && h.els['st-lastrestart'].textContent === 'new_reason' && n.els['st-lastrestart'].textContent === '–', 'Last restart: known, unknown and missing reason'); }
  assert(f.els['st-mode'].textContent.includes('Ethernet cable (192.168.1.221)'));
  assert(f.els['st-nets'].textContent.includes('NAT 192.168.11.1/24'));
  assert.strictEqual(f.els['net-count'].value, '1'); assert(!f.els['net1-box'].hidden && f.els['net2-box'].hidden);
  assert.strictEqual(f.els['net1-type'].value, 'nat'); assert(!f.els['net1-nat'].hidden && f.els['net1-dhcp'].checked);
  /* Type: two radio buttons of one group (keyboard: arrow keys), Bridge first; the group answers .value */
  {
    const box = f.els['net2-type'], radios = box.children.map(l => l.children[0]), was = box.value;
    assert.strictEqual(box.className, 'seg'); assert.strictEqual(box.attrs.role, 'radiogroup'); assert.strictEqual(box.attrs['aria-labelledby'], 'net2-type-label');
    assert.deepStrictEqual(radios.map(r => [r.type, r.name, r.value]), [['radio', 'net2-type', 'bridge'], ['radio', 'net2-type', 'nat']]);
    assert.deepStrictEqual(box.children.map(l => l.children[1].textContent), ['Bridge', 'Separate network (NAT)']);
    assert(radios.every(r => !r.disabled));
    radios[0].checked = true; radios[1].checked = false; assert.strictEqual(box.value, 'bridge', 'a click on Bridge');
    box.value = 'nat'; assert.deepStrictEqual(radios.map(r => r.checked), [false, true]);
    box.value = was;
  }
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

  /* a full scan table: 64 networks with 32-character names */
  {
    const full = [survey.split('\n')[0]].concat(Array.from({length: 64}, (_, i) => String(1 + i % 13).padEnd(4) + ('n' + String(i).padStart(2, '0')).padEnd(32, 'x').padEnd(65) +
      '02:00:00:00:00:' + (i + 16).toString(16) + '   ' + 'WPA1PSKWPA2PSK/TKIPAES'.padEnd(23) + '50'.padEnd(9) + '11b/g/n NONE   In')).join('\n') + '\n';
    f = await fixture(fbase, {survey: full});
    await f.els.scan.listeners.click.call(f.els.scan);
    assert(f.els['scan-msg'].textContent.startsWith('64 networks found'), f.els['scan-msg'].textContent);
  }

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

  /* a router offering only WPA1 or only TKIP cannot be joined: listed as such, security left alone */
  for (const sec of ['WPA1PSK/TKIP', 'WPAPSK/TKIP', 'WPAPSK/AES', 'WPA2PSK/TKIP']) {
    const f1 = await fixture(fbase, {survey: [survey.split('\n')[0], '6   OldRouter                                                        b0:fc:88:fd:c9:2b   ' + sec.padEnd(23) + '76       11b/g   NONE   In  NO     '].join('\n')});
    await f1.els.scan.listeners.click.call(f1.els.scan);
    const old = f1.els['scan-table'].tBodies[0].children[0], was = f1.els['uplink-security'].value;
    assert.strictEqual(old.children[3].textContent, sec);
    old.listeners.click();
    assert(f1.els['scan-msg'].className.includes('bad') && f1.els['scan-msg'].textContent.includes('unsupported'), sec);
    assert.strictEqual(f1.els['uplink-security'].value, was, sec);
  }

  /* names the page cannot rebuild are listed but never filled in; leading spaces are kept */
  {
    const row = (name, last) => '6   ' + name.padEnd(65) + '02:00:00:00:00:' + last + '   ' + 'WPA2PSK/AES'.padEnd(23) + String(90 - last).padEnd(9) + '11b/g/n NONE   In';
    const latin1 = '0x436166E9', long = '0x' + 'C3A9'.repeat(15) + '41';
    const f3 = await fixture(fbase, {survey: [survey.split('\n')[0], row(latin1, 10), row(long, 11), row('  Lead', 12), row('0x4142', 13)].join('\n')});
    await f3.els.scan.listeners.click.call(f3.els.scan);
    const r3 = f3.els['scan-table'].tBodies[0].children, was = f3.els.uplink.value;
    assert.deepStrictEqual(r3.map(r => r.children[0].textContent), [latin1 + ' (name not supported)', long + ' (name not supported)', '  Lead', '0x4142']); /* printable bytes: the name itself */
    for (const i of [0, 1]) {
      r3[i].listeners.click();
      assert.strictEqual(f3.els.uplink.value, was);
      assert(f3.els['scan-msg'].textContent.startsWith('Name not supported') && f3.els['scan-msg'].className.includes('bad'));
    }
    r3[2].listeners.click(); assert.strictEqual(f3.els.uplink.value, '  Lead');
  }
  console.log('PASS: scanned names that cannot be rebuilt are not filled in, leading spaces kept');

  /* traceroute: Stop and a new run while a hop is in flight; the old run writes and sends nothing more */
  {
    const hops = [];
    const f4 = await fixture(fbase, {reply: () => new Promise(resolve => hops.push(resolve))});
    const click = () => f4.els['trace-run'].listeners.click.call(f4.els['trace-run']);
    const tick = () => new Promise(r => setImmediate(r));
    f4.els['diag-host'].value = 'old.example'; click(); await tick();
    click();
    f4.els['diag-host'].value = 'new.example'; click(); await tick();
    assert.strictEqual(hops.length, 2);
    hops[0]('OK\n10.0.0.1\n1 10.9.9.9 10 0'); await tick(); await tick();
    assert(!f4.els['diag-out'].textContent.includes('10.9.9.9'), f4.els['diag-out'].textContent);
    assert.strictEqual(hops.length, 2, 'no further request from the old run');
    assert.strictEqual(f4.els['trace-run'].textContent, 'Stop');
    hops[1]('OK\n10.0.0.2\n1 10.0.0.2 10 1'); await tick(); await tick();
    assert(f4.els['diag-out'].textContent.includes('new.example') && f4.els['diag-out'].textContent.includes('Reached in 1 hop.'));
    assert.strictEqual(f4.els['trace-run'].textContent, 'Traceroute');
  }
  console.log('PASS: a stopped traceroute does not mix with the next one');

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
  f = await fixture(Object.assign({}, wbase, {uplink_status: 'authenticating'}));
  assert(f.els['st-uplink'].className === 'bad' && f.els['st-uplink'].textContent === 'Home — associated, not authenticated: wrong password?');

  /* Pinned access point: load -> save keeps it; emptying the field or another uplink name clears it */
  const pin = '28:ee:52:37:d2:71', pbase = Object.assign({}, wbase, {uplink_bssid: pin});
  const sentPin = async () => { await submit(f); assert.strictEqual(f.posts().length, 1); return f.posts()[0].options.body.get('UPLINK_BSSID'); };
  const typeIn = (id, v) => { f.els[id].value = v; f.els[id].listeners.input(); };
  const adv = x => x.els['uplink-bssid'].closest('details.adv');
  f = await fixture(wbase); assert(!adv(f).open, 'no pin: Advanced stays closed');
  f = await fixture(pbase); assert(adv(f).open, 'pinned: Advanced opened');
  f = await fixture(pbase); assert.strictEqual(f.els['uplink-bssid'].value, pin); assert.strictEqual(await sentPin(), pin);
  f = await fixture(pbase); typeIn('uplink-bssid', ''); assert.strictEqual(await sentPin(), '');
  /* reconnection for lost broadcasts: on unless the unit has it off, sent with a Wi-Fi uplink */
  for (const [saved, on] of [[undefined, true], [1, true], [0, false]]) {
    f = await fixture(Object.assign({}, pbase, {uplink_rejoin: saved}));
    assert.strictEqual(f.els['uplink-rejoin'].checked, on, 'saved ' + saved);
    await submit(f); assert.strictEqual(f.posts()[0].options.body.get('UPLINK_REJOIN'), on ? '1' : '0');
    f = await fixture(Object.assign({}, pbase, {uplink_rejoin: saved})); f.els['uplink-rejoin'].checked = !on;
    await submit(f); assert.strictEqual(f.posts()[0].options.body.get('UPLINK_REJOIN'), on ? '0' : '1');
  }
  assert(/<input type="checkbox" id="uplink-rejoin"[^>]*> Reconnect if broadcasts stop arriving<\/label>/.test(page));
  assert(page.indexOf('id="uplink-fields"') < page.indexOf('id="uplink-rejoin"') && page.indexOf('id="uplink-rejoin"') < page.indexOf('id="ethernet"'), 'with the uplink settings');
  f = await fixture(pbase); f.els['uplink-password'].value = 'uplink-pass-1';
  typeIn('uplink', 'Other'); assert.strictEqual(f.els['uplink-bssid'].value, '');
  typeIn('uplink', 'Home'); assert.strictEqual(f.els['uplink-bssid'].value, pin, 'back to the saved name');
  typeIn('uplink', 'Other'); assert.strictEqual(await sentPin(), '');
  f = await fixture(pbase); f.els['uplink-password'].value = 'uplink-pass-1';
  typeIn('uplink', 'Other'); typeIn('uplink-bssid', '00:11:22:33:44:55'); assert.strictEqual(await sentPin(), '00:11:22:33:44:55');
  typeIn('uplink', 'Third'); assert.strictEqual(f.els['uplink-bssid'].value, '', 'typed for another name');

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
  /* removing a saved preshared key: offered only when there is one */
  assert(!f.els['wg-psk-remove-box'].hidden && !f.els['wg-psk-remove'].checked && !f.els['wg-psk'].disabled);
  f = await fixture(withWg({preshared_key_set: 1, enabled: 1, address: '10.8.0.30/24', peer_public_key: WGK, endpoint: 'br.example'}));
  f.els['wg-psk'].value = 'half a key'; f.els['wg-psk-remove'].checked = true; f.els['wg-psk-remove'].listeners.change.call(f.els['wg-psk-remove']);
  assert(f.els['wg-psk'].disabled);
  await f.els['wg-form'].listeners.submit({preventDefault() {}}); assert.strictEqual(f.posts()[0].options.body.get('PRESHARED_KEY'), '');
  f.els['wg-psk-remove'].checked = false; f.els['wg-psk-remove'].listeners.change.call(f.els['wg-psk-remove']); assert(!f.els['wg-psk'].disabled);
  f = await fixture(withWg({})); assert(f.els['wg-psk-remove-box'].hidden);
  f = await fixture(Object.assign(withWg({}), {admin_password_set: 0}));
  f.els['wg-enabled'].checked = true; f.els['wg-address'].value = '10.8.0.30/24'; f.els['wg-peer'].value = WGK; f.els['wg-endpoint'].value = 'br.example';
  await f.els['wg-form'].listeners.submit({preventDefault() {}}); assert.strictEqual(f.posts().length, 0); assert(f.els['wg-msg'].textContent.includes('admin password'));
  f = await fixture(withWg({enabled: 1, state: 'connected', status: 'Connected to 164.163.10.88:51820', handshake_age: 12, rx_bytes: 2048, tx_bytes: 512}));
  assert.strictEqual(f.els['st-wg'].className, 'ok'); assert(f.els['st-wg'].textContent.includes('handshake 12 s ago')); assert(f.els['st-wg'].textContent.includes('2.0 KB'));
  /* totals past 4 GB come in the pair fields, the 32-bit ones are the fallback above */
  f = await fixture(withWg({enabled: 1, state: 'connected', status: 'Connected', handshake_age: 12, rx_bytes: 2048, tx_bytes: 512, rx_total: [1, 2048], tx_total: [2, 512]}));
  assert(f.els['st-wg'].textContent.includes('↓ 4.0 GB ↑ 8.0 GB'), f.els['st-wg'].textContent);

  /* Watchdog, device name, restore */
  f = await fixture(withWg({enabled: 1, address: '10.8.0.30/24', peer_public_key: WGK, endpoint: 'br.example', watchdog: 0}));
  assert.strictEqual(f.els['wg-watchdog'].value, '0');
  f.els['wg-watchdog'].value = '3'; await f.els['wg-form'].listeners.submit({preventDefault() {}}); assert.strictEqual(f.posts().length, 0); assert(f.els['wg-msg'].textContent.includes('Watchdog'));
  f.els['wg-watchdog'].value = '30'; await f.els['wg-form'].listeners.submit({preventDefault() {}}); assert.strictEqual(f.posts()[0].options.body.get('WATCHDOG'), '30');
  f = await fixture(Object.assign({}, base, {device_name: 'extender'}));
  assert.strictEqual(f.els['device-name'].value, 'extender');
  assert.strictEqual(f.els['hdr-name'].textContent, 'extender', 'device name in the header'); assert.strictEqual(f.doc.title, 'extender', 'device name in the tab title');
  for (const bad of ['-bad', 'bad-', '', 'a b', 'a_b', 'a.b', 'café', 'a'.repeat(64)]) { f.els['device-name'].value = bad; await f.els['mdns-save'].listeners.click(); assert.strictEqual(f.posts().length, 0, 'refused: ' + bad); }
  const h = await fixture(Object.assign({}, base, {device_name: 'x'}));
  for (const ok of ['a', '9lives', 'a-b', 'a'.repeat(63)]) { h.els['device-name'].value = ok; await h.els['mdns-save'].listeners.click(); assert.strictEqual(h.posts().pop().options.body.get('NAME'), ok, 'accepted: ' + ok); }
  for (const none of [{}, {device_name: ''}, {device_name: '-x-'}]) { const g = await fixture(Object.assign({}, base, none)); assert.strictEqual(g.els['hdr-name'].textContent, 'MT7628KN Wi-Fi Extender', 'default header'); assert.strictEqual(g.doc.title, 'MT7628KN Wi-Fi Extender', 'default title'); }
  f.els['device-name'].value = '-bad'; await f.els['mdns-save'].listeners.click();
  f.els['device-name'].value = 'tomada'; await f.els['mdns-save'].listeners.click();
  p = f.posts()[0]; assert.strictEqual(p.url, '/system_apply.html'); assert.strictEqual(p.options.body.get('ACTION'), 'name'); assert.strictEqual(p.options.body.get('NAME'), 'tomada');
  /* the name restarts the device: same wait and reload as the other saves that restart it */
  {
    let up = 0;
    const json = {'/device_state.html': () => ({uptime: ++up === 1 ? 5000 : 3})};
    const n = await fixture(base, {fast: true, json});
    n.els['device-name'].value = 'tomada'; await n.els['mdns-save'].listeners.click();
    assert.strictEqual(n.loc.reloads, 1, 'device name: page reloaded after the restart'); assert(n.els['mdns-msg'].textContent.includes('restarted'));
    const o = await fixture(base, {fast: true, json, hostname: 'oldname.local'});
    o.els['device-name'].value = 'newname'; await o.els['mdns-save'].listeners.click();
    assert.strictEqual(o.loc.reloads, 0, 'opened by the old .local name: no reload'); assert(o.els['mdns-msg'].textContent.includes('http://newname.local/'));
  }
  f = await fixture(base); f.els['restore-file'].files = [{name: 'x.txt', size: 100}];
  await f.els.restore.listeners.click(); assert.strictEqual(f.posts().length, 0); assert(f.els['backup-msg'].textContent.includes('admin password'));
  /* backup without an admin password: the reason, nothing asked or saved */
  f = await fixture(base); await f.els.backup.listeners.click();
  assert(!f.calls.some(c => c.url.startsWith('/config_backup.html')) && f.els['backup-msg'].textContent.includes('Set an admin password first'), 'backup without password');
  /* backup: saved only when the closing line "#END <n>" arrived whole */
  for (const [text, saved] of [['#PROFILE\n#VER_2_1\nA=1\n#END 1\n', 1], ['#PROFILE\n#VER_2_1\nA=1\n#END 1\n\n', 1], ['#PROFILE\n#VER_2_1\nA=1\n', 0],
    ['#PROFILE\n#VER_2_1\nA=1\n#END 1', 0], ['#PROFILE\n#VER_2_1\nA=1\n#EN', 0], ['ERROR: set an admin password before downloading the settings', -1]]) {
    const b = await fixture(Object.assign({}, base, {admin_password_set: 1})), blobs = [];
    b.ctx.fetch = async () => ({async text() { return text; }});
    b.ctx.Blob = class { constructor(parts) { blobs.push(parts.join('')); } };
    b.ctx.URL = {createObjectURL: () => 'blob:x'};
    b.doc.createElement = tag => Object.assign(element(tag), {click() {}});
    await b.els.backup.listeners.click();
    assert.deepStrictEqual(blobs, saved > 0 ? [text] : [], 'backup saved: ' + JSON.stringify(text));
    assert(b.els['backup-msg'].textContent.includes(saved > 0 ? 'Settings downloaded' : saved ? 'set an admin password before downloading' : 'incomplete: nothing was saved'), b.els['backup-msg'].textContent);
  }

  /* Tabs: Status, Network, VPN, Group, Maintenance, System (no Wireless, no Security tab). #<tab>
   * selects a tab, #<id of a pane> also opens that pane; nothing else is redirected */
  assert.deepStrictEqual([...page.matchAll(/data-tab="([^"]+)"/g)].map(m => m[1]), ['status', 'network', 'vpn', 'group', 'maintenance', 'system']);
  assert(!/id="tab-(wireless|access|firewall|system2)"/.test(page) && !page.includes('data-tab="security"') && !page.includes('data-tab="wireless"'), 'no Security or Wireless tab');
  f = await fixture(fbase);
  assert(!f.els['tab-status'].hidden && f.els['tab-network'].hidden && f.els['tab-system'].hidden && f.els['tab-vpn'].hidden && f.els['tab-group'].hidden && f.els['tab-maint'].hidden);
  f = await fixture(fbase, {hash: '#vpn'}); assert(!f.els['tab-vpn'].hidden && f.els['tab-status'].hidden);
  f = await fixture(fbase, {hash: '#group'}); assert(!f.els['tab-group'].hidden && f.els['tab-status'].hidden);
  f = await fixture(fbase, {hash: '#network'}); assert(!f.els['tab-network'].hidden);
  f = await fixture(fbase, {hash: '#maintenance'}); assert(!f.els['tab-maint'].hidden && f.els['tab-system'].hidden);
  f = await fixture(fbase, {hash: '#uplink'}); assert(!f.els['tab-status'].hidden, 'an id that is not a pane selects nothing else');
  for (const [hash, tab, h] of [['#admin', 'tab-system', 'h-admin'], ['#networks', 'tab-network', 'h-networks'], ['#firewall', 'tab-network', 'h-fwr-rules'],
    ['#startup', 'tab-system', 'h-startup'], ['#wireguard', 'tab-vpn', 'h-wg'], ['#radio', 'tab-network', 'h-radio'], ['#clients', 'tab-network', 'h-devices'], ['#devices', 'tab-network', 'h-devices'], ['#settings', 'tab-maint', 'h-backup'], ['#autorestart', 'tab-maint', 'h-reboot-at'], ['#restart', 'tab-maint', 'h-system'],
    ['#portfwd', 'tab-network', 'h-pfwd'], ['#routes', 'tab-network', 'h-routes'], ['#leds', 'tab-system', 'h-led'], ['#buttons', 'tab-system', 'h-btn'], ['#group-role', 'tab-group', 'h-group'], ['#group-devices', 'tab-group', 'h-grp-peers']]) {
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
      ['tab-network', 'h-networks', 'h-radio', 'h-address', 'h-devices', 'h-fwr-rules', 'h-pfwd', 'h-routes'],
      ['tab-vpn', 'h-wg'], ['tab-group', 'h-grp-peers', 'h-grp-share', 'h-group'], ['tab-maint', 'h-system', 'h-reboot-at', 'h-backup', 'h-firmware', 'h-diag'], ['tab-system', 'h-admin', 'h-token', 'h-telnet', 'h-name', 'h-led', 'h-btn', 'h-startup']]);
    /* every card is a pane whose summary holds its h2; only Overview, the connection to the
     * main router and the devices of the group start open, and they close like the others */
    assert(!page.includes('<section'), 'no plain cards');
    assert.deepStrictEqual(model.panes.filter(p => p.open).map(p => p.h2), ['h-status', 'h-uplink', 'h-grp-peers']);
    assert.strictEqual(model.panes.length, order.reduce((n, t) => n + t.length - 1, 0), 'one pane per card');
    model.panes.forEach(p => assert(p.h2 && page.includes('<summary><h2 id="' + p.h2 + '"'), p.h2));
    /* Uplink and Wi-Fi networks: one form, one submit, at the end of the networks */
    const fa = page.indexOf('<form id="setup-form"'), form = page.slice(fa, page.indexOf('</form>', fa));
    assert(form.includes('id="h-networks"') && form.includes('<h3>Uplink</h3>') && form.includes('<h3>Wi-Fi networks</h3>') && !page.includes('h-internet') && form.indexOf('type="submit"') > form.indexOf('id="net-list"') && form.includes('id="net-list"'));
    assert.strictEqual(form.match(/type="submit"/g).length, 1); assert(form.indexOf('type="submit"') > form.indexOf('id="net-list"'));
    assert(!page.includes('form="setup-form"') && !page.includes('wifi-form') && !page.includes('apply-internet'));
    /* minimum signal in the networks; who may connect, the device list and the speed limit per client in one card, Devices */
    const inPane = id => model.panes[model.where[id].pane].h2;
    assert.strictEqual(inPane('net-list'), 'h-networks'); assert(!ids.includes('cl-rssi-list') && !ids.includes('rssi-save') && !ids.includes('h-rssi'), 'no list of menus in the radio card'); ['cl-down', 'cl-up', 'climits-save', 'climits-msg', 'grp-m-clients', 'grp-e-clients'].forEach(id => assert.strictEqual(inPane(id), 'h-devices', id));
    assert(!form.includes('cl-down') && page.indexOf('id="dv-table"') < page.indexOf('<h3>Speed limit per client</h3>'), 'the speed limit is below the device list, outside the networks form');
    assert(/same for every client and cannot be set for a single device/.test(page));
    assert.strictEqual(inPane('grp-m-rssi'), 'h-networks');
    ['acl-nets', 'acl-save', 'acl-msg', 'grp-m-devices'].forEach(id => assert.strictEqual(inPane(id), 'h-devices', id));
    assert(page.indexOf('id="acl-nets"') < page.indexOf('id="dv-table"'), 'who may connect above the table');
    assert(!ids.includes('h-clacc') && !ids.includes('clients'), 'one card for the devices');
    ['dv-list', 'dv-mac', 'dv-name', 'dv-ip', 'dv-access', 'dv-use', 'dv-add', 'dv-save', 'dv-msg'].forEach(id => assert.strictEqual(inPane(id), 'h-devices', id));
    ['allowed-list', 'blocked-list', 'acl-mac', 'acl-allow', 'res-list', 'res-save', 'h-dhcpres'].forEach(id => assert(!ids.includes(id), 'removed: ' + id));
    assert.strictEqual(inPane('fwr-edit'), 'h-fwr-rules');
    /* every pane closed in the markup except the three checked above */
    assert.strictEqual(model.panes.filter(p => p.open).length, 3);
  }

  /* CPU card: averages over 1, 5 and 15 minutes, each with its interval (tenths of a percent) */
  {
    const m = /function cpuAverages\(d\) \{[\s\S]*?\n\}\n/.exec(allCode.replace(/\r\n/g, '\n'));
    assert(m, 'cpuAverages in index.js');
    const g = {cpuAverages: new Function(m[0] + 'return cpuAverages;')()};
    assert.strictEqual(g.cpuAverages({cpu_10s: 5, cpu_1m: 72, cpu_5m: 41, cpu_15m: 18}), '1 min 7% · 5 min 4% · 15 min 2%');
    assert.strictEqual(g.cpuAverages({cpu_10s: 5}), '5% over 10 s', 'older firmware without averages');
  }

  /* Panes: defaults without storage; remembered per h2 id; storage that fails is ignored */
  const pw1 = Object.assign({}, base, {admin_password_set: 1});
  f = await fixture(pw1);
  assert(['h-networks', 'h-radio', 'h-device', 'h-devices', 'h-clients', 'h-admin', 'h-startup', 'h-wg'].every(h => !f.pane(h).open), 'all closed by default');
  let st = storage({panes: JSON.stringify({'h-device': 0, 'h-radio': 1, 'h-address': 0})});
  f = await fixture(pw1, {storage: st});
  assert(!f.pane('h-device').open && f.pane('h-radio').open && !f.pane('h-address').open && !f.pane('h-clients').open && !f.pane('h-networks').open);
  f.toggle('h-networks'); f.toggle('h-radio');
  assert.deepStrictEqual(JSON.parse(st.data.panes), {'h-device': 0, 'h-radio': 0, 'h-address': 0, 'h-networks': 1});
  f = await fixture(pw1, {storage: st});
  assert(f.pane('h-networks').open && !f.pane('h-radio').open, 'state kept across loads');
  f = await fixture(base, {storage: {getItem() { throw new Error('denied'); }, setItem() { throw new Error('denied'); }}});
  assert(!f.pane('h-devices').open && !f.pane('h-networks').open); f.toggle('h-networks'); assert(f.pane('h-networks').open, 'works without storage');
  /* a pane opened by the page (link) is not remembered */
  st = storage({panes: JSON.stringify({'h-startup': 0})});
  f = await fixture(pw1, {hash: '#startup', storage: st}); assert(f.pane('h-startup').open && JSON.parse(st.data.panes)['h-startup'] === 0);
  /* cards that need attention open whatever was remembered: no admin password, a failed startup line */
  st = storage({panes: JSON.stringify({'h-admin': 0, 'h-startup': 0})});
  f = await fixture(Object.assign({}, base, {admin_password_set: 0, startup: [{command: 'bogus', result: 'unknown command'}]}), {storage: st});
  assert(f.pane('h-admin').open && f.pane('h-startup').open);
  f = await fixture(Object.assign({}, base, {admin_password_set: 1, startup: [{command: 'x', result: 'ok'}]}), {storage: st});
  assert(!f.pane('h-admin').open && !f.pane('h-startup').open);
  /* a validation error opens the closed pane of the field and focuses it */
  f = await fixture(fbase); f.pane('h-networks').open = false;
  f.radios.cable.checked = false; f.radios.wifi.checked = true; f.els['setup-form'].listeners.change(); f.els.uplink.value = '';
  await submit(f); assert.strictEqual(f.posts().length, 0);
  assert(f.pane('h-networks').open && f.els.uplink.focused && f.els['setup-msg'].textContent.startsWith('Uplink:'));
  f = await fixture(fbase); f.pane('h-networks').open = false; f.els['net1-address'].value = 'x';
  await submit(f); assert(f.pane('h-networks').open && f.els['net1-address'].focused && f.els['setup-msg'].className.includes('bad'));
  f = await fixture(fbase); f.pane('h-devices').open = false; f.els['cl-up'].value = '500';
  await f.els['climits-save'].listeners.click(); assert(f.posts().length === 0 && f.pane('h-devices').open && f.els['cl-up'].focused);
  /* Enter in a field of the speed limit saves it */
  {
    let stopped = 0, clicked = 0;
    f.els['climits-save'].click = () => { clicked++; };
    for (const id of ['cl-down', 'cl-up']) f.els[id].listeners.keydown({key: 'Enter', preventDefault() { stopped++; }});
    f.els['cl-up'].listeners.keydown({key: '5', preventDefault() { stopped++; }});
    assert.deepStrictEqual([stopped, clicked], [2, 2]);
  }
  /* the saved state of the former Client access card goes to Devices */
  for (const [saved, open] of [[{'h-clacc': 1}, true], [{'h-clacc': 1, 'h-devices': 0}, true], [{'h-clacc': 0, 'h-devices': 1}, true], [{'h-clacc': 0}, false]]) {
    const st = storage({panes: JSON.stringify(saved)});
    f = await fixture(fbase, {storage: st});
    assert.strictEqual(f.pane('h-devices').open, open, JSON.stringify(saved));
    assert(!('h-clacc' in JSON.parse(st.data.panes)));
  }

  /* the former Uplink card is part of the networks one: its saved state and link go there */
  for (const [saved, open] of [[{'h-internet': 1}, true], [{'h-internet': 1, 'h-networks': 0}, true], [{'h-internet': 0, 'h-networks': 1}, true], [{'h-internet': 0}, false]]) {
    const st = storage({panes: JSON.stringify(saved)});
    f = await fixture(fbase, {storage: st});
    assert.strictEqual(f.pane('h-networks').open, open, JSON.stringify(saved));
    assert(!('h-internet' in JSON.parse(st.data.panes)));
  }
  f = await fixture(fbase, {hash: '#internet'}); assert(!f.els['tab-network'].hidden && f.pane('h-networks').open);

  /* Minimum signal: a menu in the editor of each network, saved with the networks (RSSI<n>); the speed-limit save
   * sends the list as read, so no network loses its value */
  const lbase = Object.assign({}, fbase, {rssi_net: [-70, 0, -77, 0, 0, 0, 0], rate_down: 10, rate_up: 5});
  const menu = (fx, n) => fx.els['net' + n + '-rssi'];
  f = await fixture(lbase);
  assert.strictEqual(f.els['cl-down'].value, '10'); assert.strictEqual(f.els['cl-up'].value, '5');
  assert.deepStrictEqual([1, 2, 3, 4].map(n => menu(f, n).value), ['-70', '0', '-77', '0']);
  assert.deepStrictEqual(menu(f, 2).children.map(o => o.value), ['0', '-60', '-65', '-70', '-75', '-80', '-85', '-90']);
  assert(menu(f, 3).children.map(o => o.value).includes('-77'), 'a value saved from the older global key stays selectable');
  assert(f.els['net2-box'].hidden && f.els['net3-box'].hidden, 'a network that is not active hides its menu with its editor');
  assert(!f.els['net1-box'].hidden, 'an active network shows it');
  f.els['net-count'].value = '2'; f.els['setup-form'].listeners.change();
  assert(!f.els['net2-box'].hidden && f.els['net3-box'].hidden);
  f.els['net2-ssid'].value = 'house'; f.els['net2-security'].value = 'open'; f.els['net2-type'].value = 'bridge'; f.els['setup-form'].listeners.change();
  menu(f, 2).value = '-85'; await submit(f);
  p = f.posts()[0].options.body;
  assert.strictEqual(p.get('RSSI1'), '-70'); assert.strictEqual(p.get('RSSI2'), '-85'); assert.strictEqual(p.get('RSSI3'), null, 'inactive networks send nothing');
  f = await fixture(lbase);
  f.els['cl-down'].value = '20'; menu(f, 2).value = '-85';	/* not saved yet: not sent by the speed-limit button */
  await f.els['climits-save'].listeners.click();
  p = f.posts()[0].options.body;
  assert.deepStrictEqual([p.get('ACTION'), p.get('RSSI'), p.get('DOWN'), p.get('UP')], ['clientlimits', '-70;0;-77;0;0;0;0', '20', '5'], 'the saved signals are kept');
  assert(f.els['climits-msg'].textContent.includes('20 Mbps'));
  f = await fixture(lbase); f.els['cl-up'].value = '0'; await f.els['climits-save'].listeners.click();
  p = f.posts()[0].options.body; assert.deepStrictEqual([p.get('RSSI'), p.get('DOWN'), p.get('UP')], ['-70;0;-77;0;0;0;0', '10', '0']);
  f = await fixture(base); await f.els['climits-save'].listeners.click();
  p = f.posts()[0].options.body; assert.deepStrictEqual([p.get('RSSI'), p.get('DOWN'), p.get('UP')], ['0;0;0;0;0;0;0', '0', '0']);

  /* One button for the whole card: it says whether saving restarts the device */
  {
    const vnets = fnets.map(x => Object.assign({}, x));
    vnets[1] = {id: 2, enabled: 1, ssid: 'guest', security: 'wpa2', isolate: 0, hidden: 0, type: 'nat', address: '10.0.2.1/24', reach: '', internet: 1, via: 'wan', dns: '9.9.9.9', schedule: ''};
    const sbase = () => Object.assign({}, lbase, {networks: vnets.map(x => Object.assign({}, x))});
    const NOW = 'Save (no restart)', REBOOT = 'Save & restart';
    const button = fx => fx.els.apply, message = fx => fx.els['setup-msg'];
    const change = fx => fx.els['setup-form'].listeners.change();
    const typed = fx => fx.els['setup-form'].listeners.input();
    const set = (fx, id, v) => { const el = fx.els[id]; if (typeof v === 'boolean') el.checked = v; else el.value = v; change(fx); };
    const is = (fx, label, off, what) => assert.deepStrictEqual([button(fx).textContent, button(fx).disabled], [label, !!off], what);
    f = await fixture(sbase());
    is(f, REBOOT, true, 'nothing changed');
    assert(!page.includes('saves this whole card') && !ids.includes('net1-rssi-apply') && !allCode.includes('rssiApply'), 'one button, no text under it');
    /* every live field alone, then back to its value */
    for (const [id, v, was, key, sent] of [['net1-rssi', '-85', '-70', 'RSSI1', '-85'], ['net2-sched', '08:00-22:00', '', 'SCHED2', '08:00-22:00'],
      ['net2-hidden', true, false, 'HIDDEN2', '1'], ['net2-isolate', true, false, 'ISOLATE2', '1'], ['net2-inet', 'none', 'wan', 'INTERNET2', '0'],
      ['net2-reach-device', true, false, 'REACH2', 'device']]) {
      f = await fixture(sbase());
      set(f, id, v); is(f, NOW, false, id);
      set(f, id, was); is(f, REBOOT, true, id + ' back');
      set(f, id, v); await submit(f);
      const q = f.posts()[0].options.body;
      assert.strictEqual(f.posts().length, 1, id);
      assert.deepStrictEqual([f.posts()[0].url, q.get('LIVE'), q.get(key), q.get('SSID2')], ['/setup_apply.html', '1', sent, 'guest'], id);
      assert.strictEqual(message(f).textContent, 'Saved, no restart needed.', id);
      is(f, REBOOT, true, id + ' saved');
      assert(f.loc.reloads === 0 && f.els[id][typeof v === 'boolean' ? 'checked' : 'value'] === v, id + ': the form is not filled again');
    }
    /* the new values are the saved ones: the speed-limit save and the next change start from them */
    f = await fixture(sbase(), {confirms: []});
    set(f, 'net1-rssi', '-85'); await submit(f);
    await f.els['climits-save'].listeners.click();
    assert.strictEqual(f.posts()[1].options.body.get('RSSI'), '-85;0;-77;0;0;0;0');
    set(f, 'net1-rssi', '-70'); is(f, NOW, false, 'the former value is now a change');
    set(f, 'net1-rssi', '-85'); is(f, REBOOT, true);
    f = await fixture(sbase()); set(f, 'net2-hidden', true); await submit(f);
    set(f, 'net2-hidden', false); is(f, NOW);
    /* any other field restarts, alone or with a live one: asked first, no LIVE */
    for (const [id, v] of [['net1-ssid', 'renamed'], ['net2-address', '10.0.9.1/24'], ['net2-pool', '10.0.2.10-10.0.2.20'], ['net1-dhcp', false], ['net2-inet', 'wg'], ['net-count', '3'], ['net2-dns', '1.1.1.1'], ['net2-dns', '']]) {
      const asked = [];
      f = await fixture(sbase(), {confirms: asked});
      set(f, id, v); is(f, REBOOT, false, id);
      set(f, 'net1-rssi', '-85'); is(f, REBOOT, false, id + ' with a live field');
    }
    const asked = [];
    f = await fixture(sbase(), {confirms: asked, confirm: false});
    set(f, 'net1-ssid', 'renamed'); set(f, 'net1-rssi', '-85'); await submit(f);
    assert(asked.length === 1 && /restarts/.test(asked[0]) && f.posts().length === 0);
    f = await fixture(sbase()); set(f, 'net1-ssid', 'renamed'); await submit(f);
    assert(!f.posts()[0].options.body.has('LIVE'));
    f = await fixture(sbase(), {confirms: asked}); set(f, 'net1-rssi', '-85'); const n0 = asked.length; await submit(f);
    assert.strictEqual(asked.length, n0, 'no question for a live save');
    /* open through network 2: asked only when the save can cut the page off */
    const own = () => { const s = sbase(); s.networks[1].reach = 'device'; return s; };
    for (const [id, v, host, q] of [['net2-reach-device', false, '10.0.2.1', 1], ['net2-sched', '08:00-22:00', '10.0.2.1', 1],
      ['net2-hidden', true, '10.0.2.1', 0], ['net2-reach-device', false, '192.168.11.1', 0], ['net2-sched', '08:00-22:00', '', 0]]) {
      for (const yes of [true, false]) {
        const cq = [];
        f = await fixture(own(), {hostname: host, confirms: cq, confirm: yes});
        set(f, id, v); await submit(f);
        assert.deepStrictEqual([cq.length, f.posts().length], [q, q && !yes ? 0 : 1], id + ' from ' + host);
        if (q) assert(/open through network 2 and may stop answering/.test(cq[0]), cq[0]);
        if (f.posts().length) assert.strictEqual(f.posts()[0].options.body.get('LIVE'), '1');
      }
    }
    assert(!allCode.includes('Apply now'), 'no hint names a button that is not there');
    /* number of networks back */
    f = await fixture(sbase()); set(f, 'net-count', '1'); is(f, REBOOT); set(f, 'net-count', '2'); is(f, REBOOT, true);
    /* a password typed, then erased */
    f = await fixture(sbase());
    f.els['net2-password'].value = 'x'; typed(f); is(f, REBOOT);
    f.els['net2-password'].value = ''; typed(f); is(f, REBOOT, true);
    /* the scan fills the uplink: it counts; its channel alone does not */
    const rbase = () => Object.assign({}, wbase, {networks: vnets.map(x => Object.assign({}, x)), uplink: 'ALMEIDA', security: 'wpa2', channel: 1});
    const pickScan = async (fx, name) => {
      await fx.els.scan.listeners.click();
      fx.els['scan-table'].tBodies[0].children.find(r => r.children[0].textContent === name).listeners.click();
    };
    f = await fixture(rbase(), {reply: (url) => url === '/wifi_scan.html' ? JSON.stringify({raw: survey}) : 'OK\n'});
    is(f, REBOOT, true);
    await pickScan(f, 'ALMEIDA'); is(f, REBOOT, true, 'the same uplink on another channel');
    await pickScan(f, '#CLARO-WIFI'); is(f, REBOOT, false, 'another uplink');
    /* the device asks for a restart after all: no restart by itself */
    f = await fixture(sbase(), {reply: (url) => url === '/setup_apply.html' ? 'ERROR: restart needed' : 'OK\n'});
    set(f, 'net2-hidden', true); await submit(f);
    assert.strictEqual(f.posts().length, 1);
    assert.strictEqual(message(f).textContent, 'These changes need a restart. Press Save & restart.');
    is(f, REBOOT, false); assert(f.els['net2-hidden'].checked);
    set(f, 'net1-rssi', '-85'); is(f, REBOOT, false, 'the refused change is still there');
    await submit(f); assert(!f.posts()[1].options.body.has('LIVE'), 'Save & restart sends a normal save');
    f = await fixture(sbase(), {reply: 'ERROR: restart needed'});
    set(f, 'net2-hidden', true); await submit(f); set(f, 'net2-hidden', false); set(f, 'net1-rssi', '-85'); is(f, NOW, false, 'refused change undone');
    /* another refusal and a network error keep the changes */
    f = await fixture(sbase(), {reply: 'ERROR: RSSI1 must be 0 (off) or -90 to -60 dBm'});
    set(f, 'net1-rssi', '-85'); await submit(f);
    assert(/RSSI1/.test(message(f).textContent) && message(f).className.includes('bad') && f.els['net1-rssi'].attrs['aria-invalid'] === 'true');
    is(f, NOW); assert.strictEqual(f.els['net1-rssi'].value, '-85');
    f = await fixture(sbase(), {postFail: () => Object.assign(new Error('down'), {name: 'TypeError'})});
    set(f, 'net1-rssi', '-85'); await submit(f);
    assert(/may not be saved/.test(message(f).textContent) && !f.els['climits-save'].disabled); is(f, NOW);
    /* one request at a time: a double click, Enter while it is sent, a field edited meanwhile */
    f = await fixture(sbase());
    set(f, 'net1-rssi', '-85');
    const first = submit(f);
    assert(button(f).disabled && f.els['climits-save'].disabled, 'in flight');
    set(f, 'net2-hidden', true); assert(button(f).disabled, 'an edit does not enable it');
    submit(f); await first;
    assert.strictEqual(f.posts().length, 1); assert(!f.els['climits-save'].disabled);
    is(f, NOW, false, 'the edit made meanwhile is still to be saved');
    /* a group member: the locked fields go as they were and do not count */
    f = await fixture(Object.assign(sbase(), {group_role: 'member', group_managed: 'wifi:1;clients', admin_password_set: 1}));
    assert(f.els['net1-lock-ssid'].disabled); is(f, REBOOT, true, 'member, nothing changed');
    set(f, 'net2-hidden', true); is(f, NOW); await submit(f);
    assert.deepStrictEqual([f.posts()[0].options.body.get('SSID1'), f.posts()[0].options.body.get('LIVE')], [vnets[0].ssid, '1']);
    /* a wrong field: nothing sent */
    f = await fixture(sbase()); set(f, 'net2-sched', '8-22'); await submit(f);
    assert.strictEqual(f.posts().length, 0); assert(/HH:MM/.test(message(f).textContent));
  }

  /* Mode: from the uplink and the types of the active networks, the same words in Status and
   * under the Uplink choices (live) */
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
  assert(!f.els['net2-hidden'].checked && f.els['net2-hidden'].attrs['aria-describedby'] === 'net2-hidden-hint');
  {
    const h = await fixture(Object.assign({}, fbase, {networks: [{id: 1, enabled: 1, ssid: 'home', security: 'wpa2', type: 'nat', hidden: 1}]}));
    assert(h.els['net1-hidden'].checked, 'a hidden name shows as such');
  }
  assert(f.els['net2-reach-net1'] && !f.els['net2-reach-net1'].checked);
  assert(f.els['st-nets'].textContent.includes('guest (NAT 10.0.2.1/24)'));
  f.els['net-count'].value = '3'; f.els['setup-form'].listeners.change(); assert(!f.els['net3-box'].hidden);
  f.els['net3-ssid'].value = 'iot'; f.els['net3-security'].value = 'wpa2';
  await submit(f); assert.strictEqual(f.posts().length, 0); assert(f.els['setup-msg'].textContent.includes('Network 3'));
  f.els['net3-password'].value = 'iot-pass-123'; f.els['net3-type'].value = 'nat'; f.els['net3-address'].value = '10.0.3.1/24';
  f.els['net3-reach-net1'].checked = true; f.els['net3-reach-net2'].checked = true; f.els['net3-inet'].value = 'none';
  f.els['net2-inet'].value = 'wg';
  await submit(f);
  const b = f.posts()[0].options.body;
  assert.strictEqual(b.get('COUNT'), '3'); assert.strictEqual(b.get('SSID2'), 'guest'); assert.strictEqual(b.get('ADDRESS2'), '10.0.2.1/24'); assert.strictEqual(b.get('ISOLATE2'), '1'); assert.strictEqual(b.get('HIDDEN2'), '0');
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

  /* Network boxes: collapsible, with a summary when closed */
  const cnets = fnets.map(x => Object.assign({}, x));
  cnets[0] = Object.assign({}, cnets[0], {ssid: 'TEST-NET-1', security: 'wpa2'});
  cnets[1] = {id: 2, enabled: 1, ssid: 'TEST-NET-GUEST', security: 'wpa2', isolate: 0, type: 'nat', address: '10.0.2.1/24', reach: '', internet: 1, via: 'wan'};
  cnets[2] = {id: 3, enabled: 1, ssid: 'open-one', security: 'open', isolate: 0, type: 'bridge', address: '', reach: '', internet: 1, via: 'wan', off: 1};
  const open = (f, n) => !f.els['net' + n + '-body'].hidden, sum = (f, n) => f.els['net' + n + '-sum'].textContent;
  f = await fixture(Object.assign({}, fbase, {networks: cnets}));
  assert(!open(f, 1) && !open(f, 2) && !open(f, 3), 'two or more active networks: all boxes closed');
  assert.strictEqual(f.els['net1-head'].attrs['aria-expanded'], 'false'); assert.strictEqual(f.els['net1-head'].attrs['aria-controls'], 'net1-body');
  assert.strictEqual(f.els['net1-head'].type, 'button'); assert(!f.els['net2-sum'].hidden);
  assert.strictEqual(sum(f, 1), 'TEST-NET-1 · WPA2 · NAT 192.168.11.1/24');
  assert.strictEqual(sum(f, 2), 'TEST-NET-GUEST · WPA2 · NAT 10.0.2.1/24');
  assert.strictEqual(sum(f, 3), 'open-one · open · Bridge · off', 'bridge, open, switched off');
  /* the header opens and closes the box (the summary shows only when closed) */
  f.els['net2-head'].listeners.click(); assert(open(f, 2) && f.els['net2-sum'].hidden && f.els['net2-head'].attrs['aria-expanded'] === 'true');
  f.els['net2-head'].listeners.click(); assert(!open(f, 2) && !f.els['net2-sum'].hidden);
  /* the summary follows the fields */
  f.els['net2-ssid'].value = ''; f.els['net2-security'].value = 'open'; f.els['net2-address'].value = '10.0.9.1/24'; f.els['setup-form'].listeners.input();
  assert.strictEqual(sum(f, 2), 'no name · open · NAT 10.0.9.1/24');
  f.els['net2-type'].value = 'bridge'; f.els['setup-form'].listeners.change(); assert.strictEqual(sum(f, 2), 'no name · open · Bridge');
  f.els['net3-on'].checked = true; f.els['setup-form'].listeners.change(); assert.strictEqual(sum(f, 3), 'open-one · open · Bridge');
  /* one active network: network 1 open */
  f = await fixture(fbase);
  assert(open(f, 1) && !f.els['net1-sum'].textContent, 'one network: open');
  assert.strictEqual(f.els['net1-head'].attrs['aria-expanded'], 'true');
  /* more active networks: the new boxes open, the others keep their state */
  f.els['net1-head'].listeners.click(); assert(!open(f, 1));
  f.els['net-count'].value = '3'; f.els['setup-form'].listeners.change();
  assert(!open(f, 1) && open(f, 2) && open(f, 3) && !open(f, 4), 'a box made visible opens');
  f.els['net2-head'].listeners.click(); f.els['net-count'].value = '2'; f.els['setup-form'].listeners.change();
  f.els['net-count'].value = '3'; f.els['setup-form'].listeners.change(); assert(open(f, 3) && !open(f, 2), 'opens again on a new increase, others stay as they are');
  /* a wrong field opens its box and gets the focus */
  f = await fixture(Object.assign({}, fbase, {networks: cnets}));
  f.els['net2-address'].value = 'bad'; await submit(f);
  assert.strictEqual(f.posts().length, 0); assert(open(f, 2) && !open(f, 1) && f.els['net2-address'].focused && f.els['setup-msg'].textContent.includes('address/prefix'), 'invalid field: its box opens');
  f.els['net2-head'].listeners.click(); f.els['net2-address'].value = '10.0.2.1/24'; f.els['net3-ssid'].value = '';
  await submit(f); assert(open(f, 3) && f.els['net3-ssid'].focused && f.posts().length === 0, 'empty name: box 3 opens');
  /* closed boxes are saved like open ones: same request body */
  f = await fixture(Object.assign({}, fbase, {networks: cnets})); f.els['net2-password'].value = 'guest-pass-1'; f.els['net1-password'].value = 'main-pass-1'; f.els['net3-password'].value = '';
  const closedBody = (await (async () => { await submit(f); return f.posts()[0].options.body.toString(); })());
  f = await fixture(Object.assign({}, fbase, {networks: cnets})); f.els['net2-password'].value = 'guest-pass-1'; f.els['net1-password'].value = 'main-pass-1';
  [1, 2, 3].forEach(n => f.els['net' + n + '-head'].listeners.click());
  await submit(f); assert.strictEqual(f.posts()[0].options.body.toString(), closedBody, 'collapsing does not change the request');
  assert(/COUNT=3/.test(closedBody) && /SSID2=TEST-NET-GUEST/.test(closedBody) && /ADDRESS2=10\.0\.2\.1%2F24/.test(closedBody));

  /* Address range of a NAT network: shown when the network's own DHCP server is used, sent only when edited */
  {
    const nets = fnets.map(x => Object.assign({}, x));
    nets[1] = {id: 2, enabled: 1, ssid: 'guest', security: 'open', isolate: 0, type: 'nat', address: '10.0.2.1/24', reach: '', internet: 1, via: 'wan', pool: '10.0.2.20-10.0.2.60'};
    const st = Object.assign({}, fbase, {networks: nets});
    const saved = async g => { await submit(g); return g.posts()[0].options.body; };
    f = await fixture(st);
    assert.strictEqual(f.els['net2-pool'].value, '10.0.2.20-10.0.2.60');
    assert(f.els['net1-pool-box'].hidden && f.els['net1-pool'].disabled, 'every network NAT: network 1 is the LAN, no range');
    assert(!f.els['net2-pool-box'].hidden && !f.els['net2-pool'].disabled);
    f.els['net1-ssid'].value = 'main'; f.els['setup-form'].listeners.change();
    let p = await saved(f);
    assert(!p.has('POOL1') && !p.has('POOL2'), 'not edited: not sent');
    f = await fixture(st); f.els['net2-pool'].value = ' 10.0.2.30-10.0.2.40 '; f.els['setup-form'].listeners.change();
    assert.strictEqual((await saved(f)).get('POOL2'), '10.0.2.30-10.0.2.40');
    f = await fixture(st); f.els['net2-pool'].value = ''; f.els['setup-form'].listeners.change();
    assert.strictEqual((await saved(f)).get('POOL2'), '', 'emptied: cleared');
    f = await fixture(st); f.els['net2-type'].value = 'bridge'; f.els['net2-pool'].value = 'x'; f.els['setup-form'].listeners.change();
    assert(f.els['net2-pool-box'].hidden && f.els['net2-pool'].disabled, 'bridge: no range');
    assert(!f.els['net1-pool-box'].hidden, 'a bridged network: network 1 is served like the others');
    f.els['net1-pool'].value = '192.168.11.10-192.168.11.20';
    p = await saved(f);
    assert(!p.has('POOL2') && p.get('POOL1') === '192.168.11.10-192.168.11.20');
    f = await fixture(st); f.els['net2-address'].value = '10.0.5.1/24'; f.els['setup-form'].listeners.change();
    assert.strictEqual((await saved(f)).get('POOL2'), '10.0.2.20-10.0.2.60', 'new address: the range is checked against it');
    f = await fixture(st); f.els['net2-pool'].value = '10.0.2.30'; f.els['setup-form'].listeners.change(); await submit(f);
    assert(!f.posts().length && /Network 2: address range first-last/.test(f.els['setup-msg'].textContent) && f.els['net2-pool'].focused);
    f = await fixture(st, {reply: 'ERROR: POOL2 must be first-last inside the network\n'});
    f.els['net2-pool'].value = '10.0.3.1-10.0.3.9'; f.els['setup-form'].listeners.change(); await submit(f);
    assert(/POOL2 must be first-last inside the network/.test(f.els['setup-msg'].textContent), f.els['setup-msg'].textContent);
    assert(f.els['net2-pool'].focused, 'a refused range: its field');
    /* a group member: the range is outside the locks and is saved */
    f = await fixture(Object.assign({}, st, {group_role: 'member', group_managed: 'wifi:2', admin_password_set: 1}));
    assert(f.els['net2-lock-top'].disabled && f.els['net2-lock-bottom'].disabled);
    assert(f.els['net2-lock-top'].contains(f.els['net2-address']) && f.els['net2-lock-bottom'].contains(f.els['net2-sched']));
    assert(!f.els['net2-lock-top'].contains(f.els['net2-pool']) && !f.els['net2-lock-bottom'].contains(f.els['net2-pool']) && !f.els['net2-pool'].disabled);
    f.els['net2-pool'].value = '10.0.2.90-10.0.2.99'; f.els['setup-form'].listeners.change();
    p = await saved(f);
    assert(p.get('POOL2') === '10.0.2.90-10.0.2.99' && p.get('ADDRESS2') === '10.0.2.1/24' && p.get('SSID2') === 'guest');
    const asked = [];
    f = await fixture(Object.assign({}, st, {group_role: 'member', group_managed: 'wifi:2', admin_password_set: 1}), {confirms: asked});
    await submit(f);
    assert(asked.some(t => /^Change a setting that comes from the group\? From the group: Wi-Fi network 2\..* The address range stays on this device\.$/.test(t)), asked.join('|'));
  }

  /* DNS server of a NAT network: beside the other NAT settings (locked with them), sent when set or cleared */
  {
    const nets = fnets.map(x => Object.assign({}, x));
    nets[1] = {id: 2, enabled: 1, ssid: 'guest', security: 'open', isolate: 0, type: 'nat', address: '10.0.2.1/24', reach: '', internet: 1, via: 'wan', dns: '9.9.9.9'};
    nets[2] = {id: 3, enabled: 1, ssid: 'iot', security: 'open', isolate: 0, type: 'nat', address: '10.0.3.1/24', reach: '', internet: 1, via: 'wan'};
    const st = Object.assign({}, fbase, {networks: nets});
    const saved = async g => { await submit(g); return g.posts()[0].options.body; };
    const edited = async (field, value, state) => { const g = await fixture(state || st); g.els[field].value = value; g.els['setup-form'].listeners.change(); return g; };
    f = await fixture(st);
    assert.strictEqual(f.els['net2-dns'].value, '9.9.9.9'); assert.strictEqual(f.els['net3-dns'].value, '');
    assert(f.els['net1-dns-box'].hidden && f.els['net1-dns'].disabled, 'every network NAT: network 1 is the LAN, no DNS setting');
    assert(!f.els['net2-dns-box'].hidden && !f.els['net2-dns'].disabled);
    assert(f.els['net2-nat'].contains(f.els['net2-dns']), 'with the address of the network');
    assert(/next lease/.test(f.els['net2-dns-hint'].textContent)); assert.strictEqual(f.els['net2-dns'].attrs['aria-describedby'], 'net2-dns-hint');
    let p = await saved(f);
    assert(p.get('DNS2') === '9.9.9.9' && !p.has('DNS1') && !p.has('DNS3'), 'a saved server is checked again, an empty one not sent');
    assert.strictEqual((await saved(await edited('net3-dns', ' 1.1.1.1 , 8.8.8.8 '))).get('DNS3'), '1.1.1.1,8.8.8.8');
    assert.strictEqual((await saved(await edited('net2-dns', ''))).get('DNS2'), '', 'emptied: cleared');
    f = await edited('net2-type', 'bridge');
    assert(f.els['net2-dns-box'].hidden && f.els['net2-dns'].disabled && !f.els['net1-dns-box'].hidden, 'bridge: no DNS; network 1 is served like the others');
    f.els['net1-dns'].value = '9.9.9.10';
    p = await saved(f);
    assert(!p.has('DNS2') && p.get('DNS1') === '9.9.9.10');
    for (const bad of ['9.9.9', 'dns.example', '1.1.1.1,2.2.2.2,3.3.3.3', '1.1.1.1;2.2.2.2']) {
      f = await edited('net2-dns', bad); await submit(f);
      assert(!f.posts().length && /Network 2: DNS server/.test(f.els['setup-msg'].textContent) && f.els['net2-dns'].focused, bad);
    }
    f = await fixture(st, {reply: 'ERROR: DNS2: 10.0.2.1 is an address of this device, which is not a DNS server\n'});
    await submit(f);
    assert(/address of this device/.test(f.els['setup-msg'].textContent) && f.els['net2-dns'].focused, 'a refused server: its field');
    f = await fixture(Object.assign({}, st, {group_role: 'member', group_managed: 'wifi:2', admin_password_set: 1}));
    assert(f.els['net2-lock-top'].disabled && f.els['net2-lock-top'].contains(f.els['net2-dns']), 'shared by the group: locked with the address');
  }

  /* a NAT network with the Ethernet port (Wi-Fi uplink): switched off or outside its hours, the cable stops too */
  {
    const nets = fnets.map(x => Object.assign({}, x));
    [2, 3].forEach(i => { nets[i - 1] = {id: i, enabled: 1, ssid: 'net' + i, security: 'open', isolate: 0, type: 'nat', address: '10.0.' + i + '.1/24', reach: '', internet: 1, via: 'wan'}; });
    const st = Object.assign({}, fbase, {mode: 'extender', uplink_type: 'wifi', uplink: 'Home', ethernet: 'net2', networks: nets});
    const hint = (g, n) => g.els['net' + n + '-on-hint'], sched = (g, n) => g.els['net' + n + '-sched-hint'].textContent;
    f = await fixture(st);
    assert(!hint(f, 2).hidden && hint(f, 2).textContent === 'Switching it off also stops the Ethernet port.');
    assert(hint(f, 3).hidden && hint(f, 1).hidden, 'only the network with the port says it');
    assert(/^Empty: always on\..* Outside the window the Ethernet port stops too\.$/.test(sched(f, 2)), sched(f, 2));
    assert(!/Ethernet/.test(sched(f, 3)));
    f.els['net2-on'].checked = false; f.els['setup-form'].listeners.change();
    assert(!hint(f, 2).hidden && hint(f, 2).textContent === 'Off: not broadcast at all; the Ethernet port is off too.');
    f.els.ethernet.value = 'net3'; f.els['setup-form'].listeners.change();
    assert(!hint(f, 2).hidden && hint(f, 2).textContent === 'Off: not broadcast at all.' && !/Ethernet/.test(sched(f, 2)), 'the port moved away');
    assert(!hint(f, 3).hidden && /Ethernet port stops too/.test(sched(f, 3)));
    f.els['net3-type'].value = 'bridge'; f.els['setup-form'].listeners.change();
    assert(hint(f, 3).hidden && !/Ethernet/.test(sched(f, 3)), 'bridged: the port is not the network\'s own');
    const away = nets.map(x => Object.assign({}, x)); away[1].off_by_schedule = 1;
    f = await fixture(Object.assign({}, st, {networks: away}));
    assert.strictEqual(sched(f, 2), 'Off now (outside its window). The Ethernet port is off too.');
    f = await fixture(Object.assign({}, st, {networks: away, ethernet: 'net1'}));
    assert.strictEqual(sched(f, 2), 'Off now (outside its window).'); assert(hint(f, 2).hidden);
    f = await fixture(Object.assign({}, fbase, {networks: nets, ethernet: 'net2'}));
    assert(hint(f, 2).hidden && !/Ethernet/.test(sched(f, 2)), 'cable uplink: the port is the uplink');
  }

  /* Network box: header row (name, summary, switch, chevron) and body, the switch in the header, the guest preset */
  {
    const gnets = fnets.map(x => Object.assign({}, x));
    gnets[0] = Object.assign({}, gnets[0], {ssid: 'Main', security: 'wpa2'});
    gnets[1] = {id: 2, enabled: 1, ssid: 'Visitors', security: 'wpa2', isolate: 0, type: 'nat', address: '10.0.2.1/24', reach: 'net1,wg', internet: 1, via: 'wan'};
    gnets[2] = {id: 3, enabled: 1, ssid: 'open-one', security: 'open', isolate: 0, type: 'bridge', address: '', reach: '', internet: 1, via: 'wan', off: 1};
    const openB = (f, n) => !f.els['net' + n + '-body'].hidden, sumT = (f, n) => f.els['net' + n + '-sum'].textContent;
    f = await fixture(Object.assign({}, fbase, {networks: gnets}));
    /* structure: box > [header row > [head button > name, summary; QR button; switch], QR message, body]; collapsed = only the header row */
    const bx = f.els['net2-box'];
    assert.strictEqual(bx.children.length, 3); assert.strictEqual(bx.children[1], f.els['net2-qr-msg']); assert.strictEqual(bx.children[2], f.els['net2-body']);
    assert.strictEqual(bx.children[0].children[0], f.els['net2-head']); assert.strictEqual(bx.children[0].children[1], f.els['net2-qr']); assert.strictEqual(bx.children[0].children[2], f.els['net2-on']);
    assert(f.els['net2-qr'].type === 'button' && !f.els['net2-head'].children.includes(f.els['net2-qr']), 'the QR button is in the header, outside the head button');
    assert.deepStrictEqual(f.els['net2-head'].children.map(c => c.textContent), ['Network 2', sumT(f, 2)]);
    assert(f.els['net2-head'].children[0].className === 'net-name' && !f.els['net2-head'].children.includes(f.els['net2-on']), 'the switch is outside the button');
    assert(f.els['net2-body'].hidden && f.els['net2-head'].attrs['aria-expanded'] === 'false' && f.els['net2-head'].attrs['aria-controls'] === 'net2-body' && f.els['net2-head'].type === 'button');
    assert.strictEqual(f.els['net2-on'].attrs['aria-label'], 'Network 2 switched on'); assert.strictEqual(f.els['net2-on'].type, 'checkbox');
    assert(f.els['net2-on'].className.includes('net-tog'), 'a real checkbox: Tab focuses it, Space toggles it');
    assert.strictEqual(f.els['net1-box'].className, 'net-box'); assert.strictEqual(f.els['net3-box'].className, 'net-box net-off', 'switched off: dimmed');
    /* the switch: applied at once, does not open the box, body and summary follow, the request of Save stays as it was */
    assert(!f.els['net3-on'].listeners.click, 'the switch is outside the button: nothing to stop');
    assert(!f.els['net3-on'].checked && !openB(f, 3) && /· off$/.test(sumT(f, 3)));
    f.els['net3-on'].checked = true; await f.els['net3-on'].listeners.change();
    let b = f.posts()[0].options.body;
    assert.deepStrictEqual([f.posts()[0].url, b.get('ACTION'), b.get('OFF')], ['/system_apply.html', 'netoff', '']);
    assert(!openB(f, 3), 'switching does not open the box'); assert.strictEqual(f.els['net3-box'].className, 'net-box'); assert.strictEqual(sumT(f, 3), 'open-one · open · Bridge');
    f.els['net2-on'].checked = false; await f.els['net2-on'].listeners.change();
    assert.strictEqual(f.posts()[1].options.body.get('OFF'), '2'); assert.strictEqual(f.els['net2-box'].className, 'net-box net-off'); assert(/· off$/.test(sumT(f, 2)) && !openB(f, 2));
    f.els['net2-on'].checked = true; await f.els['net2-on'].listeners.change(); assert(!/off/.test(sumT(f, 2)));
    /* refused by the device: the switch goes back */
    f = await fixture(Object.assign({}, fbase, {networks: gnets}), {reply: 'ERROR: no'});
    f.els['net2-on'].checked = false; await f.els['net2-on'].listeners.change(); assert(f.els['net2-on'].checked && f.els['net2-box'].className === 'net-box');
    f = await fixture(Object.assign({}, fbase, {networks: gnets}));
    /* the header opens and closes the box */
    f.els['net2-head'].listeners.click(); assert(openB(f, 2) && f.els['net2-head'].attrs['aria-expanded'] === 'true');
    /* Show / Hide the password, the length hint only with WPA2 */
    assert(!f.els['net2-pw-hint'].hidden && f.els['net2-pw-hint'].textContent === '8-63 characters'); assert(f.els['net3-pw-hint'].hidden, 'open network: no hint');
    assert.strictEqual(f.els['net2-password'].type, 'password'); assert.strictEqual(f.els['net2-pw-show'].textContent, 'Show');
    f.els['net2-pw-show'].listeners.click();
    assert(f.els['net2-password'].type === 'text' && f.els['net2-pw-show'].textContent === 'Hide' && !('aria-pressed' in f.els['net2-pw-show'].attrs));
    f.els['net2-pw-show'].listeners.click(); assert(f.els['net2-password'].type === 'password' && f.els['net2-pw-show'].textContent === 'Show' && !('aria-pressed' in f.els['net2-pw-show'].attrs));
    assert.strictEqual(f.els['net2-password'].attrs['aria-describedby'], 'net2-pw-hint');
    assert.strictEqual(f.els['net2-pw-hint'].textContent, '8-63 characters');
    f.els['net3-security'].value = 'wpa2'; f.els['setup-form'].listeners.change(); assert(!f.els['net3-pw-hint'].hidden);
    f.els['net1-security'].value = 'wpa2'; f.els['net1-password'].value = '12345678'; f.els['net1-pw-show'].listeners.click(); f.els['net3-password'].value = 'iot-pass-1';
    await submit(f); assert.strictEqual(f.posts().length, 1);
    assert(f.els['net1-password'].type === 'password' && f.els['net1-password'].value === '' && f.els['net1-pw-show'].textContent === 'Show', 'after a save the password is hidden and empty');
  }
  /* The eye and QR code buttons of the networks: the saved password asked only then, outside the form */
  {
    const kn = fnets.map(x => Object.assign({}, x));
    kn[0] = Object.assign({}, kn[0], {security: 'wpa2'});
    kn[1] = {id: 2, enabled: 1, ssid: 'guest', security: 'wpa2', isolate: 1, type: 'nat', address: '10.0.2.1/24', reach: '', internet: 1, via: 'wan'};
    kn[2] = {id: 3, enabled: 1, ssid: 'CAFE', security: 'open', hidden: 1, isolate: 0, type: 'bridge', address: '', reach: '', internet: 1, via: 'wan'};
    const kbase = Object.assign({}, fbase, {networks: kn, admin_password_set: 1});
    const asked = f => f.calls.filter(c => c.url === '/wifi_key.html');
    const tick = () => new Promise(r => setImmediate(r));
    let f = await fixture(kbase);
    const el = id => f.els[id], click = id => f.els[id].listeners.click();
    assert.strictEqual(asked(f).length, 0, 'nothing asked with the page');
    assert(!el('net2-pw-show').hidden && el('net3-pw-show').hidden, 'no eye on an open network');
    assert.strictEqual(el('net2-pw-show').attrs['aria-label'], 'Show password of network 2');
    assert.strictEqual(el('net2-qr').textContent, 'QR code');
    await click('net2-pw-show'); await tick();
    assert.strictEqual(asked(f).length, 1);
    assert.strictEqual(asked(f)[0].options.method, 'POST'); assert.strictEqual(asked(f)[0].options.cache, 'no-store'); assert.strictEqual(String(asked(f)[0].options.body), 'NET=2');
    assert(!el('net2-pw-saved').hidden && el('net2-pw-saved').textContent === 'Saved password: saved-key-2');
    assert.strictEqual(el('net2-password').value, '', 'not a change of the form');
    assert.strictEqual(el('net2-pw-show').attrs['aria-label'], 'Hide password of network 2');
    await click('net2-pw-show');
    assert(el('net2-pw-saved').hidden && el('net2-pw-saved').textContent === '' && el('net2-password').type === 'password', 'hidden again: gone');
    /* shown, then saved: not sent back */
    await click('net2-pw-show'); await tick();
    await submit(f);
    assert.strictEqual(f.posts().length, 1); assert.strictEqual(f.posts()[0].options.body.get('PASSWORD2'), '');
    assert(!String(f.posts()[0].options.body).includes('saved-key'));
    assert(el('net2-pw-saved').textContent === '' && el('net2-pw-saved').hidden, 'gone after the save');
    f = await fixture(kbase);
    /* a typed password: shown as it is, nothing asked; typing over the saved one removes it */
    f.els['net2-password'].value = 'typed-key-1'; await f.els['net2-pw-show'].listeners.click();
    assert(f.els['net2-password'].type === 'text' && asked(f).length === 0);
    f.els['net1-pw-show'].listeners.click(); await tick();
    f.els['net1-password'].listeners.input(); assert(f.els['net1-pw-saved'].hidden && f.els['net1-pw-saved'].textContent === '');
    /* hidden before the answer arrives, or the box closed: it is not shown */
    f = await fixture(kbase);
    const late = f.els['net1-pw-show'].listeners.click(); f.els['net1-pw-show'].listeners.click(); await late; await tick();
    assert(f.els['net1-pw-saved'].textContent === '' && f.els['net1-pw-saved'].hidden && asked(f).length === 1);
    f.els['net1-pw-show'].listeners.click(); await tick(); assert(/saved-key-1/.test(f.els['net1-pw-saved'].textContent));
    f.els['net1-head'].listeners.click(); f.els['net1-head'].listeners.click(); assert.strictEqual(f.els['net1-pw-saved'].textContent, '');
    /* the device refuses: its reason */
    f = await fixture(kbase, {key: () => 'ERROR: Set an admin password first'});
    await f.els['net2-pw-show'].listeners.click(); await tick();
    assert.strictEqual(f.els['net2-pw-saved'].textContent, 'Set an admin password first');
    await f.els['net2-qr'].listeners.click(); await tick();
    assert.strictEqual(f.els['net2-qr-msg'].textContent, 'Set an admin password first');
    assert(!('open' in f.els['qr-dlg'].attrs) && !f.els['qr-code'].innerHTML);

    /* QR code: of the saved settings, the generator loaded at the first one */
    f = await fixture(kbase);
    assert(!f.scripts.includes('/qr.js'));
    let printed = 0; f.ctx.window.print = () => printed++;
    const shown = () => qrRead(f.els['qr-code'].innerHTML).text;
    await f.els['net2-qr'].listeners.click(); await tick();
    assert.deepStrictEqual(f.scripts.filter(u => u === '/qr.js'), ['/qr.js']);
    assert.strictEqual(asked(f).length, 1);
    assert('open' in f.els['qr-dlg'].attrs);
    assert.strictEqual(shown(), 'WIFI:T:WPA;S:guest;P:saved-key-2;;');
    assert.strictEqual(f.els['qr-sheet-code'].innerHTML, f.els['qr-code'].innerHTML);
    assert.strictEqual(f.els['qr-sheet-name'].textContent, 'guest');
    assert.strictEqual(f.els['qr-pass'].textContent, 'Password: saved-key-2'); assert.strictEqual(f.els['qr-sheet-pass'].textContent, 'Password: saved-key-2');
    assert(f.els['qr-print-pw'].checked && f.els['qr-note'].hidden);
    assert.strictEqual(f.doc.body.className, 'print-qr');
    f.els['qr-print-pw'].checked = false; f.els['qr-print-pw'].listeners.change();
    assert(f.els['qr-pass'].textContent === '' && f.els['qr-sheet-pass'].textContent === '', 'sheet without the password');
    f.els['qr-print'].listeners.click(); assert.strictEqual(printed, 1);
    f.els['qr-close'].listeners.click();
    for (const id of ['qr-code', 'qr-sheet-code']) assert.strictEqual(f.els[id].innerHTML, '');
    for (const id of ['qr-name', 'qr-pass', 'qr-sheet-name', 'qr-sheet-pass']) assert.strictEqual(f.els[id].textContent, '');
    assert(f.doc.body.className === '' && !('open' in f.els['qr-dlg'].attrs) && f.els['net2-qr'].focused);
    assert.strictEqual(f.els['net2-password'].value, '');
    /* open network: no request, no password */
    await f.els['net3-qr'].listeners.click(); await tick();
    assert.strictEqual(asked(f).length, 1);
    assert.strictEqual(shown(), 'WIFI:T:nopass;S:"CAFE";H:true;;');
    assert.strictEqual(f.els['qr-pass'].textContent, 'Open network: no password.'); assert(f.els['qr-pw-box'].hidden);
    f.els['qr-close'].listeners.click();
    /* changes not saved: the code is of the saved settings, and says so; so does a network that is off */
    f.els['net2-ssid'].value = 'new name'; f.els['net2-password'].value = 'new-key-123';
    await f.els['net2-qr'].listeners.click(); await tick();
    assert.strictEqual(shown(), 'WIFI:T:WPA;S:guest;P:saved-key-2;;');
    assert(!f.els['qr-note'].hidden && /not saved/.test(f.els['qr-note'].textContent) && !/off/.test(f.els['qr-note'].textContent));
    f.els['qr-close'].listeners.click();
    assert.deepStrictEqual(f.scripts.filter(u => u === '/qr.js'), ['/qr.js'], 'loaded once');
    /* a network never saved */
    f.els['net4-ssid'].value = 'later'; f.els['net4-qr'].listeners.click(); await tick();
    assert(/not saved yet/.test(f.els['net4-qr-msg'].textContent) && !('open' in f.els['qr-dlg'].attrs) && asked(f).length === 2);
    const off = kn.map(x => Object.assign({}, x)); off[1].off = 1;
    f = await fixture(Object.assign({}, kbase, {networks: off}));
    await f.els['net2-qr'].listeners.click(); await tick();
    assert(/network is off/.test(f.els['qr-note'].textContent));
    f.els['qr-close'].listeners.click();
    /* from the header of a closed box: the box and the switch stay as they are */
    const box = () => [el('net2-body').hidden, el('net2-head').attrs['aria-expanded'], el('net2-on').checked, f.posts().length];
    const before = box(); assert(before[0] && before[1] === 'false');
    await f.els['net2-qr'].listeners.click(); await tick();
    assert('open' in f.els['qr-dlg'].attrs); assert.deepStrictEqual(box(), before);
    f.els['qr-close'].listeners.click();
  }
  /* May reach: only the active networks, live SSID, plain words; a hidden network keeps its box but is not saved */
  {
    const rn = fnets.map(x => Object.assign({}, x));
    rn[1] = {id: 2, enabled: 1, ssid: 'guest', security: 'open', isolate: 1, type: 'nat', address: '10.0.2.1/24', reach: 'net3,wg', internet: 1, via: 'wan'};
    f = await fixture(Object.assign({}, fbase, {networks: rn}));
    const lab = (n, m) => f.els['net' + n + '-reach-lab-net' + m].hidden, txt = (n, m) => f.els['net' + n + '-reach-txt-net' + m].textContent;
    assert(!lab(1, 2) && lab(1, 3) && lab(1, 7) && lab(2, 3) && !lab(2, 1), 'two active networks: no Network 3..7 in the lists');
    assert.strictEqual(txt(1, 2), 'Network 2 (guest)'); assert.strictEqual(txt(2, 1), 'Network 1 (Extender-A03E9C1D0E54)');
    assert.deepStrictEqual(['device', 'lan', 'wg'].map(k => f.els['net1-reach-txt-' + k].textContent), ['This device (settings page)', 'Local network on the Internet side', 'WireGuard']);
    assert(allCode.includes("'Clients of this network may also reach:'"));
    f.els['net2-ssid'].value = 'lab'; f.els['setup-form'].listeners.input(); assert.strictEqual(txt(1, 2), 'Network 2 (lab)');
    f.els['net2-ssid'].value = ''; f.els['setup-form'].listeners.input(); assert.strictEqual(txt(1, 2), 'Network 2');
    f.els['net2-ssid'].value = 'guest';
    await submit(f);
    assert.strictEqual(f.posts()[0].options.body.get('REACH2'), 'wg', 'a hidden network is left out of the request');
    assert(f.els['net2-reach-net3'].checked, 'the hidden box keeps its value in the page');
    assert.strictEqual(f.posts()[0].options.body.get('REACH1'), 'device');
    f = await fixture(Object.assign({}, fbase, {networks: rn})); f.els['net-count'].value = '3'; f.els['setup-form'].listeners.change();
    assert(!f.els['net2-reach-lab-net3'].hidden && !f.els['net1-reach-lab-net3'].hidden && f.els['net1-reach-lab-net4'].hidden, 'a network made active shows up');
    assert(f.els['net2-reach-net3'].checked);
    f.els['net3-ssid'].value = 'third'; await submit(f); assert.strictEqual(f.posts()[0].options.body.get('REACH2'), 'net3,wg', f.els['setup-msg'].textContent);
  }
  /* Internet as one choice: No Internet / Direct / Through WireGuard <-> INTERNETn and VIAn */
  {
    const inets = [1, 2, 3].map(i => ({id: i, enabled: 1, ssid: 'n' + i, security: 'open', isolate: 0, type: 'nat', address: i === 1 ? '192.168.11.1/24' : '10.0.' + i + '.1/24', reach: '', internet: 1, via: 'wan'}));
    inets[1].internet = 0; inets[1].via = 'wg'; inets[2].via = 'wg';
    f = await fixture(Object.assign({}, fbase, {networks: inets}));
    assert.deepStrictEqual([1, 2, 3].map(n => f.els['net' + n + '-inet'].value), ['wan', 'none', 'wg'], 'from the saved state');
    assert.deepStrictEqual(f.els['net1-inet'].children.map(o => [o.value, o.textContent]), [['none', 'No Internet'], ['wan', 'Direct'], ['wg', 'Through WireGuard']]);
    assert(!f.els['net1-internet'] && !f.els['net1-via-wg'], 'the two checkboxes are gone');
    await submit(f);
    const q = () => f.posts().pop().options.body;
    assert.deepStrictEqual([1, 2, 3].map(n => q().get('INTERNET' + n) + '/' + q().get('VIA' + n)), ['1/wan', '0/wg', '1/wg'], 'unchanged: as saved');
    f.els['net1-inet'].value = 'none'; f.els['net2-inet'].value = 'wan'; f.els['net3-inet'].value = 'wan'; await submit(f);
    assert.deepStrictEqual([1, 2, 3].map(n => q().get('INTERNET' + n) + '/' + q().get('VIA' + n)), ['1/wan', '1/wan', '1/wan'], 'network 1 is the LAN here: always Internet');
    f.els['net1-inet'].value = 'wg'; f.els['net2-inet'].value = 'none'; await submit(f);
    assert.deepStrictEqual([1, 2].map(n => q().get('INTERNET' + n) + '/' + q().get('VIA' + n)), ['1/wan', '0/wg'], 'none keeps the saved via; network 1 is the LAN here: never wg');
  }
  /* A network through WireGuard while the tunnel is off or has no address: it can be saved, and the
   * page says that it has no Internet, next to the choice and before saving (both pages) */
  {
    const nets = [1, 2, 3].map(i => ({id: i, enabled: 1, ssid: 'n' + i, security: 'open', isolate: 0, type: 'nat', address: i === 1 ? '192.168.11.1/24' : '10.0.' + i + '.1/24', reach: i === 1 ? 'device' : '', internet: 1, via: 'wan'}));
    nets[1].via = 'wg'; nets[0].via = 'wg';
    const wgState = (enabled, address) => Object.assign({}, fbase, {admin_password_set: 1, networks: nets,
      wireguard: {enabled, address, peer_public_key: 'YrZ7dX/8XFcP54QatyBWLDXipzhGnLWtvf1iPwG9bCA=', endpoint: 'br.example', port: 51820, keepalive: 25, preshared_key_set: 0, public_key: 'cfMO=', state: 'off', status: 'Disabled', handshake_age: -1, rx_bytes: 0, tx_bytes: 0}});
    for (const [enabled, address] of [[0, '10.8.0.30/32'], [1, ''], [0, '']]) {
      const conf = [];
      f = await fixture(wgState(enabled, address), {confirms: conf});
      /* network 1 is the LAN here (every network NAT, gateway): its saved "wg" has a warning of its own */
      assert.deepStrictEqual([1, 2, 3].map(n => f.els['net' + n + '-wg-warn'].hidden), [false, false, true]);
      assert(/no Internet/.test(f.els['net2-wg-warn'].textContent));
      await submit(f);
      assert(/^Save the uplink and network settings\? Warning: .*network 2 \(n2\) will have no Internet\./.test(conf[0]), conf[0]);
      assert.strictEqual(f.posts()[0].options.body.get('VIA2'), 'wg', 'saved all the same');
      f.els['net2-inet'].value = 'wan'; f.els['setup-form'].listeners.change();
      assert(f.els['net2-wg-warn'].hidden);
    }
    const conf = [];
    f = await fixture(wgState(1, '10.8.0.30/32'), {confirms: conf});
    assert.deepStrictEqual([1, 2, 3].map(n => f.els['net' + n + '-wg-warn'].hidden), [false, true, true], 'only the LAN, whose saved "wg" is never applied');
    await submit(f); assert(!/Warning/.test(conf[0]));
    /* switching WireGuard off while a network goes through it */
    f.els['wg-enabled'].checked = false; await f.els['wg-form'].listeners.submit({preventDefault() {}});
    assert(/Warning: without WireGuard, network 2 \(n2\) will have no Internet/.test(conf[1]), conf[1]);
    assert.strictEqual(f.posts()[1].options.body.get('ENABLED'), '0', 'saved all the same');
    f.els['wg-enabled'].checked = true; f.els['wg-address'].value = '10.8.0.30/32'; await f.els['wg-form'].listeners.submit({preventDefault() {}});
    assert(!/Warning/.test(conf[2]), 'no warning while it stays on');
    /* bridged layout: network 1 is a NAT network of its own */
    const rep = [];
    f = await fixture(Object.assign(wgState(1, '10.8.0.30/24'), {mode: 'repeater'}), {confirms: rep});
    f.els['wg-enabled'].checked = false; await f.els['wg-form'].listeners.submit({preventDefault() {}});
    assert(/network 1 \(n1\), network 2 \(n2\) will have no Internet/.test(rep[0]), rep[0]);
  }
  /* network 1 as the main LAN has no tunnel: no such choice, and saved settings that ask for it are told */
  {
    const nets = fnets.map(x => Object.assign({}, x));
    nets[0] = Object.assign({}, nets[0], {via: 'wg'});
    nets[1] = {id: 2, enabled: 1, ssid: 'lab', security: 'open', isolate: 0, type: 'nat', address: '10.0.2.1/24', reach: '', internet: 1, via: 'wan'};
    const st = mode => Object.assign({}, fbase, {mode, networks: nets, wireguard: {enabled: 1, address: '10.8.0.30/24'}});
    const conf = [];
    f = await fixture(st('gateway'), {confirms: conf});
    const wgOpt = () => f.els['net1-inet'].children[2], warn = f.els['net1-wg-warn'], q = () => f.posts().pop().options.body;
    const retype = t => { f.els['net2-type'].value = t; f.els['setup-form'].listeners.change(); };
    assert(wgOpt().hidden && wgOpt().disabled && f.els['net1-inet'].value === 'wan', 'no "Through WireGuard" for the LAN');
    assert(!f.els['net2-inet'].children[2].hidden, 'the other NAT networks keep it');
    assert(!warn.hidden && /main LAN cannot use the tunnel/.test(warn.textContent), warn.textContent);
    assert(!f.els['net1-body'].hidden, 'network 1 opened, so the warning is seen');
    await submit(f);
    assert.strictEqual(q().get('VIA1'), 'wan');
    assert(/the main LAN cannot use WireGuard/.test(conf[0]), conf[0]);
    /* a bridged network makes network 1 a routed one: the choice is back, with the saved value */
    retype('bridge');
    assert(!wgOpt().hidden && !wgOpt().disabled && f.els['net1-inet'].value === 'wg' && warn.hidden);
    await submit(f); assert.strictEqual(q().get('VIA1'), 'wg');
    retype('nat'); assert.strictEqual(f.els['net1-inet'].value, 'wan');
    retype('bridge'); assert.strictEqual(f.els['net1-inet'].value, 'wg', 'set aside, not lost');
    /* a choice made by hand meanwhile stays */
    retype('nat'); f.els['net1-inet'].value = 'none'; f.els['net1-inet'].listeners.change(); retype('bridge');
    assert.strictEqual(f.els['net1-inet'].value, 'none');
    nets[0].via = 'wan';
    f = await fixture(st('router'));
    assert(f.els['net1-inet'].children[2].hidden && f.els['net1-wg-warn'].hidden, 'nothing saved, nothing told');
    nets[0].via = 'wg';
    f = await fixture(Object.assign(st('repeater'), {uplink_type: 'wifi', uplink: 'AP31', ethernet: 'internet'}));
    assert(!f.els['net1-inet'].children[2].hidden && f.els['net1-inet'].value === 'wg' && f.els['net1-wg-warn'].hidden, 'bridged: network 1 is routed');
  }
  /* Network 1 as the main LAN cannot be limited: no "No Internet", no "May reach", neither shown nor sent */
  {
    const nets = fnets.map(x => Object.assign({}, x));
    nets[0] = Object.assign({}, nets[0], {internet: 0, reach: 'lan'});
    nets[1] = {id: 2, enabled: 1, ssid: 'lab', security: 'open', isolate: 0, type: 'nat', address: '10.0.2.1/24', reach: '', internet: 1, via: 'wan'};
    const st = mode => Object.assign({}, fbase, {mode, networks: nets});
    const conf = [];
    f = await fixture(st('router'), {confirms: conf});
    const e = f.els, none = () => e['net1-inet'].children[0], q = () => f.posts().pop().options.body;
    const retype = t => { e['net2-type'].value = t; e['setup-form'].listeners.change(); };
    const reachHidden = () => [e['net1-reach-hint'].hidden, e['net1-reach'].hidden];
    assert(none().hidden && none().disabled && e['net1-inet'].value === 'wan', 'no "No Internet" for the LAN');
    assert.deepStrictEqual(reachHidden(), [true, true], 'no "May reach" for the LAN');
    assert(!e['net2-inet'].children[0].hidden && !e['net2-reach'].hidden, 'the other NAT networks keep both');
    assert(!e['net1-wg-warn'].hidden && /main LAN cannot be limited/.test(e['net1-wg-warn'].textContent), e['net1-wg-warn'].textContent);
    assert(!e['net1-body'].hidden, 'network 1 opened, so the warning is seen');
    assert.deepStrictEqual([e.apply.textContent, e.apply.disabled], ['Save & restart', false], 'the saved limits of the main LAN are cleared with a restart');
    await submit(f);
    assert.deepStrictEqual(['INTERNET1', 'VIA1', 'REACH1'].map(k => q().get(k)), ['1', 'wan', 'device'], e['setup-msg'].textContent);
    assert(/the main LAN cannot be limited/.test(conf[0]), conf[0]);
    retype('bridge');
    assert(!none().hidden && !none().disabled && e['net1-inet'].value === 'none' && e['net1-wg-warn'].hidden, 'routed: the saved choice is back');
    assert.deepStrictEqual(reachHidden(), [false, false]);
    assert(e['net1-reach-lan'].checked && !e['net1-reach-device'].checked);
    nets[0] = Object.assign({}, nets[0], {internet: 1, reach: ''});
    f = await fixture(st('gateway'));
    assert(f.els['net1-wg-warn'].hidden && f.els['net1-reach'].hidden, 'defaults saved: nothing to tell');
  }
  /* "Make it a guest network": the preset, nothing saved; network 1 first asks and needs a way back */
  {
    const un = fnets.map(x => Object.assign({}, x));
    un[0] = Object.assign({}, un[0], {ssid: 'Main', security: 'wpa2', reach: 'device'});
    un[1] = {id: 2, enabled: 1, ssid: 'Visitors', security: 'wpa2', isolate: 0, type: 'bridge', address: '', reach: 'device,net1,wg', internet: 0, via: 'wg'};
    un[2] = {id: 3, enabled: 1, ssid: 'Cafe', security: 'open', isolate: 0, type: 'nat', address: '10.0.2.1/24', reach: 'device', internet: 0, via: 'wan'};
    const conf = [];
    f = await fixture(Object.assign({}, fbase, {networks: un}), {confirms: conf});
    assert(f.els['net1-guest'] && f.els['net7-guest'] && f.els['net2-guest'].textContent === 'Make it a guest network' && f.els['net2-guest'].className.includes('mini'));
    assert(!f.els['net1-guest'].hidden, 'network 2 bridged: network 1 can be a guest network');
    /* without it network 1 is the LAN, or would become it: the LAN reaches this page, so no guest preset there */
    f.els['net2-guest'].listeners.click(); f.els['setup-form'].listeners.input();
    assert(f.els['net1-guest'].hidden && !f.els['net2-guest'].hidden, 'no network bridged: no preset on network 1');
    f.els['net2-type'].value = 'bridge'; f.els['setup-form'].listeners.input();
    assert(!f.els['net1-guest'].hidden, 'a network bridged again: the preset is back');
    f = await fixture(Object.assign({}, fbase, {networks: un}), {confirms: conf});
    /* network 2: bridge -> NAT on 10.0.2.1 is used by network 3, so 10.0.3.1; Direct; reaches nothing; isolated; opens; no confirm */
    f.els['net2-guest'].listeners.click();
    assert.strictEqual(f.els['net2-type'].value, 'nat'); assert.strictEqual(f.els['net2-address'].value, '10.0.3.1/24'); assert.strictEqual(f.els['net2-inet'].value, 'wan');
    assert(['device', 'net1', 'net3', 'net4', 'net5', 'net6', 'net7', 'lan', 'wg'].every(k => !f.els['net2-reach-' + k].checked)); assert(f.els['net2-isolate'].checked);
    assert(openB2(f) && !f.els['net2-nat'].hidden, 'the box opens, NAT fields shown'); assert.strictEqual(conf.length, 0, 'networks 2-7: no confirmation');
    assert.strictEqual(f.els['net2-ssid'].value, 'Visitors'); assert.strictEqual(f.els['net2-security'].value, 'wpa2'); assert.strictEqual(f.els['net2-password'].value, '');
    assert.strictEqual(f.posts().length, 0, 'nothing is saved');
    f.els['net2-head'].listeners.click(); assert.strictEqual(f.els['net2-sum'].textContent, 'Visitors · WPA2 · NAT 10.0.3.1/24');
    f.els['net3-guest'].listeners.click(); assert.strictEqual(f.els['net3-address'].value, '10.0.4.1/24', 'the next free address when 10.0.N.1 is taken');
    await submit(f);
    const gbody = f.posts()[0].options.body;
    assert.deepStrictEqual(['TYPE2', 'ADDRESS2', 'INTERNET2', 'VIA2', 'REACH2', 'ISOLATE2'].map(k => gbody.get(k)), ['nat', '10.0.3.1/24', '1', 'wan', '', '1']);
    assert.deepStrictEqual(['TYPE3', 'ADDRESS3', 'INTERNET3', 'VIA3', 'REACH3', 'ISOLATE3', 'SECURITY3'].map(k => gbody.get(k)), ['nat', '10.0.4.1/24', '1', 'wan', '', '1', 'open']);
    /* focus stays in the box after the button disables itself; a reach box of a hidden network (beyond the count) is ignored */
    assert(f.els['net2-ssid'].focused, 'focus moved to the network name'); assert(f.els['net2-guest'].disabled && f.els['net3-guest'].disabled, 'guest networks: button off');
    {
      const hn = un.slice(0, 2).map(x => Object.assign({}, x));
      hn[1] = {id: 2, enabled: 1, ssid: 'Visitors', security: 'wpa2', isolate: 1, type: 'nat', address: '10.0.3.1/24', reach: 'net5', internet: 1, via: 'wan'};
      const hf = await fixture(Object.assign({}, fbase, {networks: hn}));
      hf.els['net2-head'].listeners.click(); hf.els['net2-head'].listeners.click();
      assert(hf.els['net2-reach-net5'].checked && hf.els['net-count'].value === '2');
      assert(hf.els['net2-guest'].disabled, 'a hidden network in the reach does not keep the button enabled');
      /* the save keeps the hidden entry (inert: the firewall only uses active networks, net_extra.c) so it returns with the count */
      await submit(hf); assert.strictEqual(hf.posts()[0].options.body.get('REACH2'), '', 'the hidden reach entry is not saved');
      hf.els['net2-reach-net1'].checked = true; hf.els['setup-form'].listeners.input();
      assert(!hf.els['net2-guest'].disabled, 'an active network in the reach enables the button');
    }
    /* network 1: confirmation first */
    const snap = f => ['net1-type', 'net1-address', 'net1-inet'].map(k => f.els[k].value).concat([f.els['net1-isolate'].checked, f.els['net1-reach-device'].checked]).join('|');
    f = await fixture(Object.assign({}, fbase, {networks: un}), {confirms: conf, confirm: false});
    const before = snap(f); conf.length = 0;
    f.els['net1-guest'].listeners.click();
    assert(/no longer reach this settings page\.$/.test(conf[0]) && /^Make network 1 a guest network\? Network 1 carries this device/.test(conf[0]), conf[0]);
    assert.strictEqual(snap(f), before, 'cancelled: nothing changes'); assert.strictEqual(f.els['setup-msg'].textContent, '');
    /* confirmed but no way back: no other NAT network that is on and reaches the device, no bridged network (it keeps the
     * rescue address), no WireGuard: refused, nothing changes */
    const nat2 = Object.assign({}, un[1], {type: 'nat', address: '10.0.5.1/24', reach: ''});
    const guestOn = async (nets, extra) => {
      f = await fixture(Object.assign({}, fbase, {networks: nets}, extra || {}), {confirms: conf, confirm: true});
      const was = snap(f); f.els['net1-guest'].listeners.click(); return was;
    };
    const refusedNet1 = async (nets, label, extra) => {
      const was = await guestOn(nets, extra);
      assert(f.els['setup-msg'].className.includes('bad') && f.els['setup-msg'].textContent.startsWith('Keep a way back first'), label + ': ' + f.els['setup-msg'].textContent);
      assert.strictEqual(snap(f), was, label + ': nothing changes');
    };
    const okNet1 = async (nets, label, extra) => {
      await guestOn(nets, extra);
      assert.deepStrictEqual([f.els['net1-type'].value, f.els['net1-address'].value, f.els['net1-inet'].value, f.els['net1-isolate'].checked, f.els['net1-reach-device'].checked], ['nat', '10.0.1.1/24', 'wan', true, false], label);
      assert(openB2(f, 1) && f.els['setup-msg'].textContent === '', label); assert.strictEqual(f.els['net1-security'].value, 'wpa2');
    };
    await refusedNet1([un[0], nat2, Object.assign({}, un[2], {reach: ''})], 'no way back');
    await refusedNet1([un[0], nat2, un[2]].map((x, i) => i === 2 ? Object.assign({}, x, {off: 1}) : x), 'a switched-off network does not count');
    await refusedNet1([un[0], Object.assign({}, un[1], {off: 1}), Object.assign({}, un[2], {reach: ''})], 'a switched-off bridged network keeps no rescue address');
    await refusedNet1([un[0], nat2], 'only network 1 and a closed NAT network', {rescue_address: '192.168.11.1/24'});
    await okNet1([un[0], nat2, un[2]], 'another NAT network that reaches the device');
    await okNet1([un[0], un[1], Object.assign({}, un[2], {reach: ''})], 'a bridged network: the rescue address exists (empty field: the default)');
    await okNet1([un[0], nat2], 'WireGuard enabled', {wireguard: {enabled: 1}});
    /* Save: network 1 NAT that does not reach this page needs the same way back (a later edit cannot bypass it);
     * as the main LAN it always reaches it */
    f = await fixture(Object.assign({}, fbase, {networks: [Object.assign({}, un[0], {reach: 'lan'}), nat2]}));
    await submit(f); assert.strictEqual(f.posts().length, 1, 'the main LAN: saved');
    const routed = (other, extra) => fixture(Object.assign({}, fbase, {mode: 'extender', uplink_type: 'wifi', ethernet: 'internet', uplink: 'AP31',
      networks: [Object.assign({}, un[0], {reach: 'lan'}), other]}, extra || {}));
    f = await routed(nat2);
    await submit(f); assert.strictEqual(f.posts().length, 0);
    assert(f.els['setup-msg'].className.includes('bad') && f.els['setup-msg'].textContent.startsWith('Keep a way back first'), f.els['setup-msg'].textContent);
    assert(f.els['net1-reach-device'].focused && !f.els['net1-body'].hidden, 'the field is shown');
    f.els['net2-reach-device'].checked = true; await submit(f); assert.strictEqual(f.posts().length, 1, 'another NAT network reaches the device: saved');
    f = await routed(un[1]);
    await submit(f); assert.strictEqual(f.posts().length, 1, 'a bridged network: saved');
    f = await routed(nat2, {wireguard: {enabled: 1}});
    await submit(f); assert.strictEqual(f.posts().length, 1, 'WireGuard: saved');
    /* a guest network 2-7 that this page is open through: confirm first (cancelled: nothing changes) */
    const un2 = [un[0], Object.assign({}, un[1], {type: 'nat', address: '10.0.7.1/24', reach: 'device'})];
    f = await fixture(Object.assign({}, fbase, {networks: un2}), {hostname: '10.0.7.1', confirms: conf, confirm: false});
    conf.length = 0; f.els['net2-guest'].listeners.click();
    assert(/^Make network 2 a guest network\? This page is open through network 2/.test(conf[0]), conf[0]); assert(f.els['net2-reach-device'].checked && f.els['net2-address'].value === '10.0.7.1/24', 'cancelled: unchanged');
    f = await fixture(Object.assign({}, fbase, {networks: un2}), {hostname: '10.0.7.1', confirms: conf, confirm: true});
    f.els['net2-guest'].listeners.click(); assert(!f.els['net2-reach-device'].checked && f.els['net2-isolate'].checked, 'confirmed: applied');
    f = await fixture(Object.assign({}, fbase, {networks: un2}), {hostname: '192.168.11.1', confirms: conf, confirm: true});
    conf.length = 0; f.els['net2-guest'].listeners.click(); assert.strictEqual(conf.length, 0, 'opened through another address: no confirm');
    /* repeater, network 1 bridged: the preset makes the device mixed */
    const rb = [Object.assign({}, un[0], {type: 'bridge', address: '', ssid: 'Main'}), Object.assign({}, un[1], {reach: ''})];
    f = await fixture(Object.assign({}, fbase, {mode: 'extender', uplink_type: 'wifi', ethernet: 'internet', uplink: 'Home', networks: rb, rescue_address: '192.168.11.1/24'}), {confirm: true});
    assert.strictEqual(f.els['mode-line'].textContent, 'Mode: repeater');
    f.els['net1-guest'].listeners.click();
    assert.strictEqual(f.els['mode-line'].textContent, 'Mode: mixed: repeater for the bridged networks, router for the NAT ones');
    assert.strictEqual(f.els['net1-address'].value, '10.0.1.1/24');
    /* the "Off" hint shows only while the network is switched off */
    f = await fixture(Object.assign({}, fbase, {networks: [un[0], un[1], Object.assign({}, un[2], {off: 1})]}));
    assert(f.els['net1-on-hint'].hidden && f.els['net2-on-hint'].hidden && !f.els['net3-on-hint'].hidden, 'only the switched-off network shows the hint');
    f.els['net3-on'].checked = true; f.els['setup-form'].listeners.change(); assert(f.els['net3-on-hint'].hidden, 'switched on: hint hidden');
    f.els['net2-on'].checked = false; f.els['setup-form'].listeners.change(); assert(!f.els['net2-on-hint'].hidden, 'switched off: hint shown');
    /* the guest button is disabled while the network already is a guest network (NAT, Direct Internet, reaches nothing,
     * isolated) and enabled again as soon as one of those changes */
    const gnet = Object.assign({}, un[2], {reach: '', internet: 1, via: 'wan', isolate: 1});
    f = await fixture(Object.assign({}, fbase, {networks: [un[0], un[1], gnet]}));
    assert(!f.els['net1-guest'].disabled && !f.els['net2-guest'].disabled, 'not guest networks: button enabled');
    assert(f.els['net3-guest'].disabled, 'already a guest network: button disabled');
    f.els['net3-reach-lan'].checked = true; f.els['setup-form'].listeners.change(); assert(!f.els['net3-guest'].disabled, 'may also reach something');
    f.els['net3-reach-lan'].checked = false; f.els['setup-form'].listeners.change(); assert(f.els['net3-guest'].disabled);
    f.els['net3-isolate'].checked = false; f.els['setup-form'].listeners.change(); assert(!f.els['net3-guest'].disabled, 'clients not isolated');
    f.els['net3-isolate'].checked = true; f.els['net3-inet'].value = 'none'; f.els['setup-form'].listeners.change(); assert(!f.els['net3-guest'].disabled, 'no Internet');
    f.els['net3-inet'].value = 'wan'; f.els['net3-type'].value = 'bridge'; f.els['setup-form'].listeners.change(); assert(!f.els['net3-guest'].disabled, 'bridge');
    f.els['net3-type'].value = 'nat'; f.els['setup-form'].listeners.change(); assert(f.els['net3-guest'].disabled);
    f.els['net2-guest'].listeners.click(); assert(f.els['net2-guest'].disabled, 'the preset turns the button off');
  }
  function openB2(f, n) { return !f.els['net' + (n || 2) + '-body'].hidden; }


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

  /* New version on GitHub: asked only by the button, downloaded by the browser, installed only through the usual buttons */
  {
    const RAW = 'https://raw.githubusercontent.com/Bettapro/mt7628-ecos-repeater/firmware/', B = 'LV-WR01M';
    const admin = Object.assign({}, base, {admin_password_set: 1, version: '3.6.35', board: B});
    const latest = {version: '3.6.36', images: {[B]: 1000000, HX7628_L2: 1000100}};
    /* web: {file name: JSON object, blob size, HTTP status or 'down'} */
    const gh = async (st, web, o) => {
      let g; const asked = [];
      /* the browser's own fetch, under the one of index.js: a header added there would be refused by GitHub */
      const other = async (url, options) => {
        assert(url.startsWith(RAW) && !(options.method && options.method !== 'GET') && options.credentials === 'omit' && !options.headers && !options.body, 'only a plain read of the firmware branch');
        const n = url.slice(RAW.length), v = web[n]; asked.push(n);
        assert(g.els['gh-check'].disabled, 'locked during the request');
        if (v === 'down') throw new TypeError('Failed to fetch');
        if (v === undefined || (typeof v === 'number' && v < 600)) return {ok: false, status: v || 404};
        return {ok: true, status: 200, async json() { return v; }, async blob() { return {size: v, image: n}; }};
      };
      g = await fixture(st, Object.assign({web: other}, o)); g.asked = asked;
      return g;
    };
    const look = g => g.els['gh-check'].listeners.click(), said = g => g.els['gh-msg'].textContent, name = 'eCos_LV-WR01M_3.6.36.img';
    let g = await gh(admin, {'latest.json': latest, [name]: 1000000});
    assert.deepStrictEqual(g.asked, [], 'opening the page asks GitHub nothing');
    await look(g);
    assert(said(g).includes('3.6.36 is available') && said(g).includes('runs 3.6.35') && !g.els['gh-get'].hidden && !g.els['gh-check'].disabled);
    assert(g.els['gh-link'].href.endsWith('/releases/tag/v3.6.36') && !g.els['gh-notes'].hidden);
    assert.deepStrictEqual(g.asked, ['latest.json'], 'the image is not downloaded before the button');
    await g.els['gh-get'].listeners.click();
    assert.deepStrictEqual(g.asked, ['latest.json', name], 'the image of this board'); assert(said(g).includes('is ready')); assert.strictEqual(g.posts().length, 0, 'nothing sent to the device by itself');
    await g.els['fw-check'].listeners.click();
    assert.strictEqual(g.posts()[0].url, '/firmware_apply.html?ACTION=check'); assert.strictEqual(g.posts()[0].options.body.firmware.image, name, 'the downloaded image is uploaded');
    let q = ''; g.ctx.window.confirm = t => { q = t; return false; };
    await g.els['fw-install'].listeners.click(); assert(q.startsWith('Install ' + name + ' to flash')); assert.strictEqual(g.posts().length, 1, 'install refused: nothing sent');
    await g.els['fw-test'].listeners.click(); assert(q.startsWith('Run ' + name)); assert.strictEqual(g.posts().length, 1);
    /* a file chosen afterwards is the one used */
    g.els['fw-file'].files = [{name: 'x.img', size: 900000}]; g.els['fw-file'].listeners.change(); assert.strictEqual(said(g), '');
    await g.els['fw-check'].listeners.click(); assert.strictEqual(g.posts()[1].options.body.firmware.name, 'x.img');
    g.els['fw-file'].files = []; await g.els['fw-check'].listeners.click(); assert.strictEqual(g.posts().length, 2, 'the downloaded image was dropped');
    /* same, older and newer versions: compared as numbers */
    for (const [mine, theirs, offer] of [['3.6.36', '3.6.36', false], ['3.6.35', '3.6.32', false], ['3.6.9', '3.6.10', true], ['3.10.0', '3.9.9', false], ['3.6.35', '4.0.0', true]]) {
      g = await gh(Object.assign({}, admin, {version: mine}), {'latest.json': Object.assign({}, latest, {version: theirs})}); await look(g);
      assert.strictEqual(!g.els['gh-get'].hidden, offer, mine + ' -> ' + theirs); assert.strictEqual(said(g).startsWith('No new version'), !offer);
    }
    g = await gh(Object.assign({}, admin, {version: '3.6.36', ram_run: 1}), {'latest.json': latest}); await look(g);
    assert(said(g).includes('running in RAM') && !g.els['gh-get'].hidden, 'tried in RAM: offered again to install it');
    /* refused answers: nothing is offered */
    for (const [web, st, text] of [
      [{'latest.json': 'down'}, admin, 'Internet access'], [{}, admin, 'not published'], [{'latest.json': 500}, admin, 'HTTP 500'], [{'latest.json': 403}, admin, 'HTTP 403'], [{'latest.json': {version: '3.6.36<b>', images: {}}}, admin, 'unexpected answer'],
      [{'latest.json': [null]}, admin, 'unexpected answer'], [{'latest.json': {version: '3.6.36', images: {HX7628_L2: 1000100}}}, admin, 'no image for this device'],
      [{'latest.json': {version: '3.6.36', images: {[B]: 2000000}}}, admin, 'no image for this device'], [{'latest.json': latest}, Object.assign({}, admin, {board: undefined}), 'no image for this device']]) {
      g = await gh(st, web); await look(g);
      assert(said(g).startsWith('Not checked') && said(g).includes(text) && g.els['gh-msg'].className.includes('bad') && g.els['gh-get'].hidden && !g.els['gh-check'].disabled && !g.els['session-text'].textContent, text + ': ' + said(g));
    }
    /* a cut or failed download leaves nothing to install */
    for (const [v, text] of [[999999, 'not complete'], ['down', 'Internet access'], [undefined, 'not published']]) {
      g = await gh(admin, {'latest.json': latest, [name]: v}); await look(g); await g.els['gh-get'].listeners.click();
      assert(said(g).startsWith('Not downloaded') && said(g).includes(text) && !g.els['gh-get'].disabled, text);
      await g.els['fw-install'].listeners.click(); assert(g.els['fw-msg'].textContent.includes('Choose')); assert.strictEqual(g.posts().length, 0);
    }
  }
  console.log('PASS: new version on GitHub (asked by button, right board, download checked, never installed by itself)');

  /* System actions need confirmation */
  f = await fixture(base, {confirm: false}); await f.els.factory.listeners.click(); assert.strictEqual(f.posts().length, 0);
  f = await fixture(base); await f.els.factory.listeners.click(); assert.strictEqual(f.posts()[0].options.body.get('ACTION'), 'factory');
  f = await fixture(base); await f.els.reboot.listeners.click(); assert.strictEqual(f.posts()[0].options.body.get('ACTION'), 'reboot');

  /* Static page: the settings come from /wifi_state.html; settings tabs inert until then, retried */
  assert(!page.includes('<%') && !ids.includes('wifi-state'), 'no state embedded in the page (cacheable)');
  f = await fixture(fbase);
  assert(f.calls[0].url.startsWith('/wifi_state.html'), 'state requested at load');
  assert(['tab-network', 'tab-vpn', 'tab-group', 'tab-maint', 'tab-system'].every(t => !f.els[t].inert));
  f = await fixture(fbase, {stateHang: true});
  assert(['tab-network', 'tab-vpn', 'tab-group', 'tab-maint', 'tab-system'].every(t => f.els[t].inert), 'settings tabs inert before the state');
  assert.strictEqual(f.els['admin-user'].value, '', 'forms not filled before the state'); assert(!f.els['net1-ssid'], 'the network boxes are built by network.js, after the state');
  f = await fixture(fbase, {stateFails: 2});
  assert.strictEqual(f.calls.filter(c => c.url.startsWith('/wifi_state.html')).length, 3, 'state retried');
  assert(!f.els['tab-network'].inert && f.els['net1-ssid'].value === 'Extender-A03E9C1D0E54');

  /* Tab modules (network.js, vpn.js, system.js, maint.js): index.js loads the one of a tab the first time the tab
   * is shown; the contract is glob.lvwrMods.<name> = {api, init(P)}, init returns {fill, show} */
  /* help texts: each field names its own; numeric text fields carry a pattern that accepts what the page accepts */
  {
    const help = {'uplink-password-hint': ['uplink-password'], 'uplink-bssid-hint': ['uplink-bssid'], 'uplink-mat-hint': ['uplink-mat'], 'uplink-rejoin-hint': ['uplink-rejoin'], 'ethernet-hint': ['ethernet'],
      'cl-limit-hint': ['cl-down', 'cl-up'], 'channel-hint': ['channel'], 'radio-mode-hint': ['radio-mode'], 'radio-prot-hint': ['radio-prot', 'radio-gi'],
      'addr-hint': ['addr-ip'], 'rescue-addr-hint': ['rescue-addr'], 'rescue-wait-hint': ['rescue-wait'], 'dv-ip-hint': ['dv-ip'], 'dv-scope-hint': ['dv-scope'], 'fwr-name-hint': ['fwr-name'],
      'fwr-action-hint': ['fwr-action'], 'fwr-src-note': ['fwr-src'], 'fwr-port-hint': ['fwr-src-port', 'fwr-dest-port'], 'fwr-time-hint': ['fwr-from', 'fwr-to'],
      'pf-ip-hint': ['pf-ip'], 'rt-gw-hint': ['rt-gw'], 'wg-address-hint': ['wg-address'], 'wg-timers-hint': ['wg-keepalive', 'wg-watchdog'], 'wg-psk-hint': ['wg-psk'],
      'wg-wss-hint': ['wg-wss'], 'wg-wss-key-hint': ['wg-wss-key'], 'grp-key-hint': ['grp-key'], 'grp-restart-hint': ['grp-restart-when'], 'reboot-hint': ['reboot-mode', 'reboot-time'], 'uplink-wd-hint': ['uplink-wd'],
      'diag-hint': ['diag-host'], 'serial-quiet-hint': ['serial-quiet'], 'log-server-hint': ['log-server'], 'admin-password-hint': ['admin-password', 'admin-confirm'],
      'tz-hint': ['tz-offset'], 'mdns-hint': ['device-name'], 'led-time-hint': ['led-from', 'led-to'], 'time-server-hint': ['time-server'], 'btn-rst-hint': ['btn-rst']};
    for (const [hint, controls] of Object.entries(help)) {
      assert(tagOf(hint), 'help text ' + hint);
      controls.forEach(c => assert.strictEqual(attrOf(c, 'aria-describedby'), hint, c));
    }
    for (const [, ref] of page.matchAll(/aria-describedby="([^"]+)"/g)) assert(ids.includes(ref), 'described by a missing id: ' + ref);
    const ok = (id, list) => { const re = new RegExp('^(?:' + attrOf(id, 'pattern') + ')$', 'u'); list.forEach(v => assert(re.test(v), id + ' accepts ' + v)); return re; };
    ['addr-ip', 'addr-mask', 'addr-gw', 'addr-dns'].forEach(id => assert(!ok(id, ['192.168.1.1', '255.255.255.0', '10.1.99.200', ' 10.0.0.1 ']).test('10.0.0.256'), id));
    ['fwr-src-port', 'fwr-dest-port', 'pf-ext'].forEach(id => assert(!ok(id, ['1', '65535', '00080', '6000-6010', ' 80 ']).test('80,81'), id));
    assert(!ok('pf-int', ['1', '65535', ' 80 ']).test('80-90'));
    assert(!ok('wg-port', ['1', '65535', '51820']).test('5182a'));
    assert(!ok('wg-keepalive', ['0', '25', '3600']).test('-1'));
    assert(!ok('wg-watchdog', ['0', '5', '1440']).test('1.5'));
    f = await fixture(fbase);
    const inBox = id => f.els[id];
    for (const [control, hint] of [['net2-rssi', 'net2-rssi-hint'], ['net2-sched', 'net2-sched-hint'], ['net2-vlan', 'net2-vlan-hint']]) {
      assert(inBox(hint), hint); assert.strictEqual(inBox(control).attrs['aria-describedby'], hint, control);
    }
    const vlan = new RegExp('^(?:' + inBox('net2-vlan').pattern + ')$', 'u');
    assert(vlan.test('3') && vlan.test('4094') && vlan.test(' 100 ') && !vlan.test('0100') && !vlan.test('a'), 'VLAN pattern');
    assert(ids.includes('acl-hint'));
    assert(allCode.includes("sel.setAttribute('aria-describedby', 'acl-hint')"));
  }

  {
    const settle = () => new Promise(r => setImmediate(r));
    const lz = (extra, st) => fixture(Object.assign({}, fbase, st || {}), Object.assign({lazy: true}, extra));
    const msgOf = f => f.els['mod-msg'].textContent;
    /* "Loading…" only for a slow load, and only on the tab that waits */
    f = await lz({manualTimers: true, loadHold: ['/network.js']}); await f.tab('network');
    assert.strictEqual(msgOf(f), '', 'nothing before the delay'); assert(f.delays().includes(400));
    f.fire(); assert.strictEqual(msgOf(f), 'Loading…');
    await f.release('/network.js'); assert.strictEqual(msgOf(f), '', 'cleared when the module arrives');
    f = await lz({manualTimers: true, loadHold: ['/network.js']}); await f.tab('network'); await f.tab('status'); f.fire(); assert.strictEqual(msgOf(f), '');
    f = await lz({manualTimers: true}); await f.tab('vpn'); f.fire(); assert.strictEqual(msgOf(f), '', 'a fast load leaves no message');
    /* the silent retry waits 1.5 s, and is dropped when the user has left the tab */
    f = await lz({manualTimers: true, loadFail: {'/vpn.js': 1}}); await f.tab('vpn');
    assert.deepStrictEqual(f.scripts, ['/vpn.js'], 'no immediate retry'); assert(f.delays().includes(1500) && !f.delays().includes(400)); assert.strictEqual(msgOf(f), '');
    f.fire(); await settle(); assert.deepStrictEqual(f.scripts, ['/vpn.js', '/vpn.js']); assert.strictEqual(msgOf(f), '');
    f = await lz({manualTimers: true, loadFail: {'/vpn.js': 1}}); await f.tab('vpn'); await f.tab('status'); f.fire(); await settle();
    assert.deepStrictEqual(f.scripts, ['/vpn.js'], 'no retry for a tab no longer shown');
    await f.tab('vpn'); assert.deepStrictEqual(f.scripts, ['/vpn.js', '/vpn.js']);

    /* a link to a pane whose module is not there yet: tab and pane at once, contents when it arrives */
    const lists = {'/port_fwd.html': {max: 16, available: 1, address: '', networks: [2], rules: [{on: 1, name: 'NAS', proto: 'tcp', ext: '8080', ip: '10.0.2.50', int: '80', status: 'applied'}]},
      '/routes.html': {max: 16, routes: [{on: 1, dest: '10.9.0.0/16', gateway: '192.168.1.2', status: 'active'}]}};
    const gets = (f, u) => f.calls.filter(c => c.url.startsWith(u) && c.options.method !== 'POST').length;
    f = await lz({hash: '#portfwd', loadHold: ['/network.js'], json: lists});
    assert(!f.els['tab-network'].hidden && f.pane('h-pfwd').open); assert.deepStrictEqual(f.scripts, ['/network.js']); assert.strictEqual(gets(f, '/port_fwd.html'), 0);
    await f.release('/network.js');
    assert(f.pane('h-pfwd').open); assert.strictEqual(gets(f, '/port_fwd.html'), 1); assert.strictEqual(f.els['pf-list'].children.length, 1);
    assert.strictEqual(gets(f, '/routes.html'), 0, 'the closed pane is not read');

    /* panes left open: read on the first visit of the tab, once; unsaved changes stay */
    f = await lz({storage: storage({panes: JSON.stringify({'h-pfwd': 1, 'h-routes': 1})}), json: lists});
    assert.strictEqual(gets(f, '/port_fwd.html') + gets(f, '/routes.html'), 0, 'nothing on the Status tab');
    await f.tab('network'); await settle();
    assert.strictEqual(gets(f, '/port_fwd.html'), 1); assert.strictEqual(gets(f, '/routes.html'), 1);
    assert.strictEqual(f.els['pf-list'].children.length, 1); assert.strictEqual(f.els['rt-list'].children.length, 1);
    f.els['rt-dest'].value = '10.7.0.0/16'; f.els['rt-gw'].value = '10.0.1.254'; f.els['rt-add'].listeners.click();
    await f.tab('status'); await f.tab('network'); await settle();
    assert.strictEqual(gets(f, '/port_fwd.html'), 1); assert.strictEqual(gets(f, '/routes.html'), 1); assert.strictEqual(f.els['rt-list'].children.length, 2);
  }

  {
    const settle = () => new Promise(r => setImmediate(r));
    const lz = (extra, st) => fixture(Object.assign({}, fbase, st || {}), Object.assign({lazy: true}, extra));
    const tabMod = {network: '/network.js', vpn: '/vpn.js', system: '/system.js', maintenance: '/maint.js'};
    const wgState = {wireguard: withWg({}).wireguard, admin_password_set: 1, device_name: 'extender'};
    /* (a) not with the Status tab; each tab loads its own file, once; the fields are filled when the module runs */
    f = await lz({}, wgState);
    assert.deepStrictEqual(f.scripts, [], 'no module with the Status tab');
    assert.strictEqual(f.els['mod-msg'].textContent, '');
    assert.strictEqual(f.els['wg-port'].value, '', 'the VPN fields are the markup ones until the module runs');
    const seen = [];
    for (const [t, src] of Object.entries(tabMod)) {
      await f.tab(t); seen.push(src);
      assert.deepStrictEqual(f.scripts, seen, t + ' loads ' + src + ' and nothing else');
      assert.strictEqual(f.els['mod-msg'].textContent, '', t + ': no message once loaded');
    }
    assert.strictEqual(f.els['wg-port'].value, '51820', 'vpn.js filled the VPN card'); assert.strictEqual(f.els['device-name'].value, 'extender', 'system.js filled the name card');
    assert.strictEqual(f.els['net1-ssid'].value, 'Extender-A03E9C1D0E54', 'network.js filled the networks');
    await f.tab('status'); await f.tab('network'); await f.tab('vpn'); await f.tab('maintenance'); await f.tab('system');
    assert.deepStrictEqual(f.scripts, seen, 'each module is loaded once');
    assert.strictEqual(f.body.children.length, seen.length, 'the loaded scripts stay in the page');
    f = await lz({}); await f.tab('vpn');
    assert.deepStrictEqual(f.scripts, ['/vpn.js'], 'VPN: its own file, not the one of System');

    /* (b) a failed load: one silent retry, then a red message; selecting the tab again tries again */
    f = await lz({loadFail: {'/vpn.js': 1}}); await f.tab('vpn');
    assert.deepStrictEqual(f.scripts, ['/vpn.js', '/vpn.js'], 'one retry'); assert.strictEqual(f.els['mod-msg'].textContent, '', 'a transient failure is silent');
    f = await lz({loadFail: {'/maint.js': 2}}); await f.tab('maintenance');
    assert.deepStrictEqual(f.scripts, ['/maint.js', '/maint.js'], 'two attempts, no more');
    assert(/Could not load/.test(f.els['mod-msg'].textContent) && f.els['mod-msg'].className.includes('bad'), 'red message: ' + f.els['mod-msg'].textContent);
    assert.strictEqual(f.body.children.length, 0, 'the failed scripts are removed');
    await f.tab('status'); await f.tab('maintenance');
    assert.strictEqual(f.scripts.length, 3, 'selecting the tab again loads it again');
    assert.strictEqual(f.els['mod-msg'].textContent, '', 'the message goes away when the module loads'); assert.strictEqual(f.body.children.length, 1);
    await f.tab('system'); assert.deepStrictEqual(f.scripts.slice(3), ['/system.js'], 'another tab only loads its own file');

    /* (c) the tab changes while the file is loading: one script per module, no message or action on the wrong tab, the module still fills its fields */
    f = await lz({loadHold: ['/network.js']}); await f.tab('network');
    assert.deepStrictEqual(f.scripts, ['/network.js']);
    await f.tab('system'); await f.tab('network');
    assert.deepStrictEqual(f.scripts, ['/network.js', '/system.js'], 'a second visit while loading does not add a second script');
    await f.tab('status');
    assert(!f.els['net1-ssid'], 'the network boxes do not exist before network.js arrives');
    await f.release('/network.js');
    assert.strictEqual(f.els['mod-msg'].textContent, '', 'no message on the Status tab'); assert(!f.els['tab-status'].hidden && f.els['tab-network'].hidden);
    assert.strictEqual(f.els['net1-ssid'].value, 'Extender-A03E9C1D0E54', 'filled when it arrived'); assert.deepStrictEqual(f.scripts, ['/network.js', '/system.js']);
    await f.tab('network'); assert.strictEqual(f.scripts.length, 2, 'ready: not loaded again');
    /* the held file arrives while another tab is shown: no message there either */
    f = await lz({loadHold: ['/maint.js']}); await f.tab('maintenance'); await f.tab('vpn'); await f.release('/maint.js');
    assert.strictEqual(f.els['mod-msg'].textContent, '', 'the message belongs to the tab that waits');

    /* (d) a module of another version than the core: message, nothing run */
    f = await lz({modPatch: {'/vpn.js': s => { assert(/api: ?3\b/.test(s), 'api: 3 in vpn.js'); return s.replace(/api: ?3\b/, 'api: 1'); }}}, wgState);
    await f.tab('vpn');
    assert(/reload/i.test(f.els['mod-msg'].textContent) && f.els['mod-msg'].className.includes('bad'), f.els['mod-msg'].textContent);
    assert.deepStrictEqual(f.scripts, ['/vpn.js'], 'no retry for a page that is out of date'); assert.strictEqual(f.els['wg-port'].value, '', 'init and fill did not run');

    /* (e) a tab selected before the settings are read: the module is loaded after the read */
    f = await lz({hash: '#network', stateFails: 2});
    assert.deepStrictEqual(f.scripts, ['/network.js']); assert(f.stateAt[0] >= 1, 'not before the settings arrived');
    assert.strictEqual(f.els['net1-ssid'].value, 'Extender-A03E9C1D0E54'); assert(!f.els['tab-network'].hidden);
    f = await lz({hash: '#network', stateHang: true});
    assert.deepStrictEqual(f.scripts, [], 'settings never read: no module'); assert.strictEqual(f.els['mod-msg'].textContent, '');

    /* (f) the fields of System and Maintenance are filled by their module as before (Network and VPN: (a)) */
    f = await lz({}, {log_server: '10.0.0.9', drv_log: 3, reboot_at: '04:30', uplink_wd: 20, device_name: 'nodo'});
    await f.tab('maintenance'); await f.tab('system');
    assert.strictEqual(f.els['log-server'].value, '10.0.0.9'); assert.strictEqual(f.els['drv-log'].value, '3'); assert.strictEqual(f.els['reboot-mode'].value, 'on');
    assert.strictEqual(f.els['reboot-time'].value, '04:30'); assert(!f.els['reboot-time-box'].hidden); assert.strictEqual(f.els['uplink-wd'].value, '20');
    assert.strictEqual(f.els['device-name'].value, 'nodo');

    /* time server: shown, checked, sent with the time zone */
    f = await lz({}, {ntp_server: 'ntp.lan', tz_setting: 'EU:60'});
    await f.tab('system');
    assert.strictEqual(f.els['time-server'].value, 'ntp.lan');
    for (const bad of ['a b', '10.0.0', '010.0.0.1', '256.1.1.1', 'a..b', '-a', 'host:123']) {
      const n = f.posts().length; f.els['time-server'].value = bad; await f.els['tz-save'].listeners.click();
      assert.strictEqual(f.posts().length, n, bad); assert(f.els['mdns-msg'].className.includes('bad') && f.els['mdns-msg'].textContent.startsWith('Time server'), bad);
    }
    for (const good of ['', '10.0.0.1', ' time-1.example.org ']) {
      f.els['time-server'].value = good; await f.els['tz-save'].listeners.click(); await settle();
      const sent = new URLSearchParams(f.posts()[f.posts().length - 1].options.body.toString());
      assert.deepStrictEqual([sent.get('ACTION'), sent.get('TZ'), sent.get('NTP')], ['time', 'EU:60', good.trim()], good);
    }

    /* a load error is not shown on the tabs that need no module (the message belongs to the tab that failed) */
    f = await lz({loadFail: {'/maint.js': 2}}); await f.tab('maintenance');
    assert(/Could not load/.test(f.els['mod-msg'].textContent)); await f.tab('status');
    assert.strictEqual(f.els['mod-msg'].textContent, '', 'cleared on a tab without a module');
    /* a module whose init throws: message, no retry, no second script */
    f = await lz({modPatch: {'/vpn.js': s => { assert(/init: function \(P\) \{/.test(s)); return s.replace(/init: function \(P\) \{/, 'init: function (P) { throw new Error("boom");'); }}});
    await f.tab('vpn');
    assert(/could not start/.test(f.els['mod-msg'].textContent) && f.els['mod-msg'].className.includes('bad'), f.els['mod-msg'].textContent);
    await f.tab('status'); await f.tab('vpn'); assert.deepStrictEqual(f.scripts, ['/vpn.js'], 'no retry after a failed init');

    /* the forms of a tab with a module do nothing natively until the module is ready (a native submit is a GET with the passwords in the address) */
    {
      const forms = ['setup-form', 'wg-form', 'admin-form', 'startup-form', 'fwr-form'];
      const blocked = (g, what) => forms.forEach(id => { const r = g.submit(id); assert(r.prevented && !r.handled, id + ' blocked ' + what); });
      f = await lz({}, {admin_password_set: 1}); blocked(f, 'before its module is loaded'); assert.strictEqual(f.posts().length, 0);
      f = await lz({loadHold: ['/network.js', '/vpn.js', '/system.js']}); await f.tab('network'); await f.tab('vpn'); await f.tab('system');
      blocked(f, 'while the module is loading');
      f = await lz({loadFail: {'/network.js': 2, '/vpn.js': 2, '/system.js': 2}}); await f.tab('network'); await f.tab('vpn'); await f.tab('system');
      blocked(f, 'after a load error'); assert.strictEqual(f.posts().length, 0);
      f = await lz({}, {admin_password_set: 1}); await f.tab('network'); await f.tab('vpn'); await f.tab('system');
      for (const id of ['setup-form', 'wg-form', 'admin-form', 'startup-form']) {
        const r = f.submit(id); assert(r.handled && r.prevented, id + ': handled by the page, no native submit when ready'); await r.done; await settle();
      }
      assert(!f.submit('fwr-form').prevented, 'the Traffic rules form is not blocked once Network is ready');
      /* a module that did not start keeps its forms blocked, and the message comes back when the tab is selected again */
      f = await lz({modPatch: {'/vpn.js': s => s.replace(/init: function \(P\) \{/, 'init: function (P) { throw new Error("boom");')}});
      await f.tab('vpn'); const dead = f.els['mod-msg'].textContent;
      assert(/could not start/.test(dead)); blocked(f, 'after init threw');
      await f.tab('status'); assert.strictEqual(f.els['mod-msg'].textContent, ''); await f.tab('vpn');
      assert.strictEqual(f.els['mod-msg'].textContent, dead, 'the message is shown again on a dead tab'); assert(f.els['mod-msg'].className.includes('bad'));
      /* fill() that throws: the same error, not a stuck "Loading" */
      f = await lz({modPatch: {'/maint.js': s => { assert(s.includes('return {fill: fillMaint'), 'fillMaint returned'); return s.replace('return {fill: fillMaint', "return {fill: function () { throw new Error('boom'); }"); }}});
      await f.tab('maintenance');
      assert(/could not start/.test(f.els['mod-msg'].textContent) && !/Loading/.test(f.els['mod-msg'].textContent) && f.els['mod-msg'].className.includes('bad'), f.els['mod-msg'].textContent);
      await f.tab('status'); await f.tab('maintenance'); assert.deepStrictEqual(f.scripts, ['/maint.js'], 'no retry');
      assert(/could not start/.test(f.els['mod-msg'].textContent));
      /* the Loading message is per module: a module still loading after the user went to another tab and back keeps its timer */
      f = await lz({manualTimers: true, loadHold: ['/network.js', '/system.js']});
      await f.tab('network'); await f.tab('system'); await f.tab('network'); f.fire();
      assert.strictEqual(f.els['mod-msg'].textContent, 'Loading…', 'Loading is shown for the tab that waits');
      await f.tab('status'); assert.strictEqual(f.els['mod-msg'].textContent, '');
      f = await lz({manualTimers: true, loadHold: ['/network.js', '/system.js']});
      await f.tab('network'); await f.tab('system'); f.fire();
      assert.strictEqual(f.els['mod-msg'].textContent, 'Loading…'); await f.release('/system.js'); assert.strictEqual(f.els['mod-msg'].textContent, '', 'loaded: message gone');
    }

    /* (g) a client action of the Status tab keeps the Devices list: without network.js loaded the saved list in the settings follows, with it the list in the page */
    {
      const anets = [{id: 1, enabled: 1, ssid: 'Home'}];
      const c1 = {mac: 'aa:bb:cc:dd:ee:01', name: 'learned-tv', ip: '10.0.1.5', network: 1, ssid: 'home', rssi: -50, rate: 866, rx_rate: 600, connected: 100, tx: 1000, rx: 2000, idle: 0};
      const devs = [{mac: 'aa:bb:cc:dd:ee:01', name: 'TV', acc: 'AAAAAAA', ip: {}, off: {}}];
      const o = {lazy: true, json: {'/clients.html': () => ({clients: [c1]})}, promptReply: 'Kitchen TV', prompts: []};
      f = await fixture(Object.assign({}, fbase, {networks: anets, devices: devs, devices_max: DEVICES_MAX}), o);
      await f.els['refresh-now'].listeners.click(); await settle();
      const rows = () => f.els['cl-list'].children, acts = () => rows()[0].children[rows()[0].children.length - 1].children[0];
      const click = async label => { acts().children.find(x => x.textContent === label).listeners.click(); await settle(); await settle(); };
      assert.strictEqual(rows().length, 1); assert.deepStrictEqual(f.scripts, [], 'the client table is Status: network.js not loaded');
      await click('Name');
      assert.strictEqual(f.posts().pop().options.body.get('NAME'), 'Kitchen TV'); assert.deepStrictEqual(f.scripts, [], 'the action does not load Network');
      await f.tab('network'); assert.deepStrictEqual(f.scripts, ['/network.js']);
      assert.strictEqual(f.els['dv-r0-name'].value, 'Kitchen TV', 'network.js lists the name set before it was loaded');
      /* and with network.js loaded: the list being edited follows (the devices hook) */
      await f.tab('status'); await click('Block');
      assert.strictEqual(f.els['dv-r0-access'].value, 'block', 'the Devices list follows an action of the client table');
      assert.deepStrictEqual(f.scripts, ['/network.js'], 'still loaded once');
    }
  }
  console.log('PASS: tab modules (loaded once with their tab, retry and message on failure, tab change while loading, version mismatch, tab before the settings, client action with and without Network)');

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
    const m = /function surveyAll\(raw\) \{[\s\S]*?\nfunction chanUse[\s\S]*?\n\}\n/.exec(allCode.replace(/\r\n/g, '\n'));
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
    /* the two choices: off at the start, port 53 refused with either */
    assert(!f.els['pf-wg'].checked && !f.els['pf-nets'].checked);
    f.els['pf-name'].value = 'Names'; f.els['pf-int'].value = ''; f.els['pf-ext'].value = '53'; f.els['pf-nets'].checked = true; add();
    assert(f.els['pf-msg'].textContent.includes('Port 53') && items().length === 1);
    f.els['pf-nets'].checked = false; f.els['pf-ext'].value = '6000-6009'; f.els['pf-int'].value = '7000';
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
  /* rules open to the tunnel and to the other networks: read, shown, added and saved */
  f = await fixture(fbase, {json: {'/port_fwd.html': Object.assign({}, pfData, {wg_address: '10.8.0.30', rules: [Object.assign({}, pfData.rules[0], {from: 'wg,nets'})]})}});
  f.toggle('h-pfwd'); await tick();
  {
    const items = () => f.els['pf-list'].children;
    assert(f.els['pf-where'].textContent.includes('WireGuard address: 10.8.0.30.'));
    assert.strictEqual(items()[0].children[0].textContent, 'NAS: TCP 8080 → 10.0.2.50:80 (also from WireGuard and the other NAT networks) ');
    f.els['pf-proto'].value = 'tcp';
    for (const [id, port] of [['pf-wg', '8081'], ['pf-nets', '8082'], [null, '8083']]) {
      f.els['pf-ext'].value = port; f.els['pf-ip'].value = '10.0.1.5'; if (id) f.els[id].checked = true;
      f.els['pf-add'].listeners.click();
      assert(!f.els['pf-wg'].checked && !f.els['pf-nets'].checked, 'back to off for the next rule');
    }
    await f.els['pf-save'].listeners.click();
    assert.strictEqual(f.posts()[0].options.body.get('RULES'), '1;NAS;tcp;8080;10.0.2.50;80;wg,nets\n1;;tcp;8081;10.0.1.5;;wg\n1;;tcp;8082;10.0.1.5;;nets\n1;;tcp;8083;10.0.1.5;');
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

  /* Devices (Network tab): one list; a compact row per device (access and address for every network), one line per network on request */
  {
    const anets = [{id: 1, enabled: 1, ssid: 'Home'}, {id: 2, enabled: 1, ssid: 'Guests'}, {id: 3, enabled: 0, ssid: 'Off'}];
    const addr = [{n: 1, subnet: '192.168.11.0/24'}, {n: 2, subnet: '10.0.0.0/16'}];
    const devs = [{mac: 'aa:bb:cc:dd:ee:01', name: 'TV', acc: 'AAAAAAA', ip: {'2': '10.0.1.50'}, off: {}},
      {mac: 'aa:bb:cc:dd:ee:02', name: '', acc: 'BBBBBBB', ip: {}, off: {}},
      {mac: 'aa:bb:cc:dd:ee:03', name: 'NAS', acc: 'DABDDDD', ip: {'1': '192.168.11.9', '2': '10.0.0.9'}, off: {'3': 'nonat'}}];
    const acl = {networks: anets, devices: devs, addr_nets: addr, devices_max: DEVICES_MAX, devices_full: 48, devices_space: 7, allow_nets: [2, 3]};
    const rowsOf = f => f.els['dv-list'].children;
    const list = f => f.posts().pop().options.body.get('LIST');
    f = await fixture(Object.assign({}, base, acl));
    assert.strictEqual(rowsOf(f).length, 3);
    assert.strictEqual(f.els['dv-use'].textContent, '3 of at most ' + DEVICES_MAX + ' devices, 7% of the settings space used by the saved list (48 devices always fit).');
    assert.deepStrictEqual([0, 1].map(i => [f.els['dv-r' + i + '-name'].value, f.els['dv-r' + i + '-ip'].value, f.els['dv-r' + i + '-access'].value]),
      [['TV', '10.0.1.50', 'allow'], ['', '', 'block']]);
    assert.strictEqual(f.els['dv-r2-access'].value, 'mixed');
    assert(f.els['dv-r2-ip'] === undefined, 'two addresses: edited per network');
    const texts = c => c.textContent + c.children.map(texts).join(' ');
    assert(texts(rowsOf(f)[2].children[2]).includes('2 addresses') && texts(rowsOf(f)[2].children[2]).includes('Network 3: stored address not in use'));
    assert(texts(rowsOf(f)[2].children[4]).includes('allow 2 · block 3 · 192.168.11.9, 10.0.0.9'));
    assert.strictEqual(rowsOf(f)[1].children[1].children[0].textContent, 'aa:bb:cc:dd:ee:02');
    /* Save sends the whole list as it is; a stored address not in use is kept */
    await f.els['dv-save'].listeners.click();
    let b = f.posts()[0].options.body;
    assert.strictEqual(f.posts()[0].url, '/system_apply.html');
    const nas = 'aa:bb:cc:dd:ee:03|NAS|DABDDDD|1=192.168.11.9,2=10.0.0.9,3=*';
    assert.deepStrictEqual([b.get('ACTION'), b.get('LIST')], ['devices', 'aa:bb:cc:dd:ee:01|TV|allow|2=10.0.1.50;aa:bb:cc:dd:ee:02||block|;' + nas]);
    assert.strictEqual([...b.keys()].length, 2); assert(f.els['dv-msg'].className.includes('good') && f.els['dv-msg'].textContent.startsWith('Saved: 3 devices'));
    /* edit in the compact row: name, address (its network follows), access for every network */
    f.els['dv-r1-name'].value = ' Phone '; f.els['dv-r1-name'].listeners.input();
    f.els['dv-r1-ip'].value = '192.168.11.60'; f.els['dv-r1-ip'].listeners.input();
    f.els['dv-r0-access'].value = 'default'; f.els['dv-r0-access'].listeners.change();
    await f.els['dv-save'].listeners.click();
    assert.strictEqual(list(f), 'aa:bb:cc:dd:ee:01|TV|default|2=10.0.1.50;aa:bb:cc:dd:ee:02|Phone|block|1=192.168.11.60;' + nas);
    /* per network: one line for each active network and each with a setting */
    f = await fixture(Object.assign({}, base, acl));
    f.els['dv-r2-more'].listeners.click();
    assert.strictEqual(f.els['dv-r2-detail'].children[0].children.length, 3, 'networks 1, 2 and the stored 3');
    assert.deepStrictEqual([1, 2, 3].map(n => f.els['dv-r2-access' + n].value), ['default', 'allow', 'block']);
    assert.deepStrictEqual([f.els['dv-r2-ip1'].value, f.els['dv-r2-ip2'].value], ['192.168.11.9', '10.0.0.9']);
    assert(f.els['dv-r2-ip3'] === undefined, 'no address field where the main router hands them out');
    f.els['dv-r2-access1'].value = 'block'; f.els['dv-r2-access1'].listeners.change();
    f.els['dv-r2-ip2'].value = ''; f.els['dv-r2-ip2'].listeners.input();
    f.els['dv-r2-drop3'].listeners.click();
    await f.els['dv-save'].listeners.click();
    assert.strictEqual(list(f).split(';')[2], 'aa:bb:cc:dd:ee:03|NAS|BABDDDD|1=192.168.11.9');
    /* remove */
    f.els['dv-r1-rm'].listeners.click();
    assert.strictEqual(f.els['dv-msg'].textContent.includes('press Save'), true);
    await f.els['dv-save'].listeners.click(); assert.strictEqual(list(f).split(';').length, 2);
    /* add: MAC in any case and with dashes, optional fields */
    f = await fixture(Object.assign({}, base, acl));
    f.els['dv-mac'].value = 'AA-BB-CC-DD-EE-04'; f.els['dv-name'].value = 'Cam'; f.els['dv-ip'].value = '10.0.1.61'; f.els['dv-access'].value = 'block';
    f.els['dv-add'].listeners.click();
    assert.strictEqual(rowsOf(f).length, 4); assert.deepStrictEqual(['dv-mac', 'dv-name', 'dv-ip'].map(i => f.els[i].value), ['', '', '']); assert.strictEqual(f.els['dv-access'].value, 'default');
    await f.els['dv-save'].listeners.click();
    assert.strictEqual(list(f).split(';')[3], 'aa:bb:cc:dd:ee:04|Cam|block|2=10.0.1.61');
    /* an old entry whose address is in no network: said on the row, and it does not stop a save */
    f = await fixture(Object.assign({}, base, acl, {devices: [{mac: 'aa:bb:cc:dd:ee:07', name: '', acc: 'DDDDDDD', ip: {}, off: {}, lost: '172.16.0.9'}]}));
    assert(texts(rowsOf(f)[0].children[2]).includes('172.16.0.9 is in no network'));
    await f.els['dv-save'].listeners.click(); assert.strictEqual(list(f), 'aa:bb:cc:dd:ee:07||default|');
    /* add: refusals, with the message and the focus on the field */
    f = await fixture(Object.assign({}, base, acl));
    const tryAdd = (mac, name, ip, access) => { f.els['dv-mac'].value = mac; f.els['dv-name'].value = name; f.els['dv-ip'].value = ip; f.els['dv-access'].value = access || 'default'; f.els['dv-add'].listeners.click(); };
    const refused = (text, field) => { assert.strictEqual(rowsOf(f).length, 3, text); assert(f.els['dv-msg'].className.includes('bad') && f.els['dv-msg'].textContent.includes(text), f.els['dv-msg'].textContent); assert(f.els[field].focused, field); f.els[field].focused = false; };
    tryAdd('aa:bb:cc:dd:ee', 'x', ''); refused('six pairs', 'dv-mac');
    tryAdd('01:bb:cc:dd:ee:09', 'x', ''); refused('group address', 'dv-mac');
    tryAdd('AA-BB-CC-DD-EE-01', 'x', ''); refused('already in the list', 'dv-mac');
    tryAdd('aa:bb:cc:dd:ee:09', 'a;b', ''); refused('without ; | =', 'dv-name');
    tryAdd('aa:bb:cc:dd:ee:09', 'a|b', ''); refused('without ; | =', 'dv-name');
    tryAdd('aa:bb:cc:dd:ee:09', 'é'.repeat(9), ''); refused('16 bytes', 'dv-name');
    tryAdd('aa:bb:cc:dd:ee:09', 'ok', '300.1.1.1'); refused('four numbers', 'dv-ip');
    tryAdd('aa:bb:cc:dd:ee:09', 'ok', '172.16.0.1'); refused('in no network', 'dv-ip');
    tryAdd('aa:bb:cc:dd:ee:09', 'ok', '10.0.1.50'); refused('already the fixed address', 'dv-ip');
    tryAdd('aa:bb:cc:dd:ee:09', '', '', 'default'); refused('give it a name', 'dv-name');
    assert.strictEqual(f.posts().length, 0);
    /* at most devices_max */
    f = await fixture(Object.assign({}, base, acl, {devices_max: 3}));
    tryAdd('aa:bb:cc:dd:ee:09', 'ok', ''); refused('At most 3 devices', 'dv-mac');
    /* no devices_max from the server: the page sets no limit of its own (the server refuses with "at most N") */
    f = await fixture(Object.assign({}, base, acl, {devices_max: 0}));
    tryAdd('aa:bb:cc:dd:ee:09', 'ok', ''); assert(!f.els['dv-msg'].textContent.includes('At most'), 'no invented limit');
    assert(!/\|\|\s*[1-9]/.test(allCode.slice(allCode.indexOf('function dvMax'), allCode.indexOf('function dvMax') + 200)), 'dvMax has no number of its own');
    f = await fixture(Object.assign({}, base, acl, {devices_max: 2}));
    await f.els['dv-save'].listeners.click(); assert.strictEqual(f.posts().length, 0); assert(f.els['dv-msg'].textContent.includes('At most 2 devices'));
    /* Save: the same checks on the whole list, the bad row gets the focus */
    const bad = async (edit, text, field) => {
      f = await fixture(Object.assign({}, base, acl)); edit();
      await f.els['dv-save'].listeners.click();
      assert.strictEqual(f.posts().length, 0, text); assert(f.els['dv-msg'].className.includes('bad') && f.els['dv-msg'].textContent.includes(text), f.els['dv-msg'].textContent); assert(f.els[field].focused, field);
    };
    const set = (id, v) => { f.els[id].value = v; f.els[id].listeners.input(); };
    await bad(() => set('dv-r1-ip', '10.0.1.50'), 'already the fixed address', 'dv-r1-ip');
    await bad(() => set('dv-r0-ip', '10.0.1'), 'four numbers', 'dv-r0-ip');
    await bad(() => set('dv-r1-name', 'x=y'), 'without ; | =', 'dv-r1-name');
    await bad(() => { f.els['dv-r1-access'].value = 'default'; f.els['dv-r1-access'].listeners.change(); }, 'give it a name', 'dv-r1-name');
    await bad(() => { f.els['dv-r2-more'].listeners.click(); set('dv-r2-ip2', '192.168.11.9'); }, 'is not in network 2', 'dv-r2-ip2');
    f = await fixture(Object.assign({}, base, acl, {devices: [devs[0], Object.assign({}, devs[0], {ip: {}})]}));
    await f.els['dv-save'].listeners.click(); assert.strictEqual(f.posts().length, 0); assert(f.els['dv-msg'].textContent.includes('already in the list'));
    /* the firmware refuses: its text is shown and the list stays */
    f = await fixture(Object.assign({}, base, acl), {reply: 'ERROR: aa:bb:cc:dd:ee:02: not allowed'});
    await f.els['dv-save'].listeners.click();
    assert(f.els['dv-msg'].className.includes('bad') && f.els['dv-msg'].textContent === 'aa:bb:cc:dd:ee:02: not allowed'); assert.strictEqual(rowsOf(f).length, 3);
    /* empty list */
    f = await fixture(Object.assign({}, base, acl, {devices: []}));
    assert.strictEqual(rowsOf(f).length, 1); assert.strictEqual(rowsOf(f)[0].children[0].textContent, 'No devices.');
    await f.els['dv-save'].listeners.click(); assert.strictEqual(list(f), ''); assert.strictEqual(f.els['dv-msg'].textContent, 'Saved: no devices.');

    /* who may connect: the active networks, the saved choice of a network that is not active is kept */
    f = await fixture(Object.assign({}, base, acl));
    assert.deepStrictEqual(f.els['acl-nets'].children.map(d => d.children[0].textContent), ['Network 1 (Home)', 'Network 2 (Guests)'], 'only the active networks');
    assert.deepStrictEqual([f.els['acl-net1'].value, f.els['acl-net2'].value], ['all', 'allowed']);
    f.els['acl-net1'].value = 'allowed'; await f.els['acl-save'].listeners.click();
    b = f.posts()[0].options.body;
    assert.deepStrictEqual([b.get('ACTION'), b.get('ALLOW_NETS')], ['wifiaccess', '1,2,3']); assert(f.els['acl-msg'].className.includes('good'));
    f.els['acl-net1'].value = 'all'; f.els['acl-net2'].value = 'all'; await f.els['acl-save'].listeners.click();
    assert.strictEqual(f.posts()[1].options.body.get('ALLOW_NETS'), '3');
    /* a network limited to the allowed devices needs one allowed device */
    f = await fixture(Object.assign({}, base, acl, {devices: [devs[1]], allow_nets: []}));
    f.els['acl-net2'].value = 'allowed'; await f.els['acl-save'].listeners.click();
    assert.strictEqual(f.posts().length, 0); assert(f.els['acl-msg'].textContent.includes('Allow at least one device'));
    /* name cleaned for the firmware (| too) */
    const clean = /function dvCleanName\(name\) \{[\s\S]*?\n\}\n/.exec(allCode.replace(/\r\n/g, '\n'))[0];
    const dvClean = vm.runInNewContext(clean + 'dvCleanName', {TextEncoder, Array, String, DV_NAME_BYTES: 16});
    assert.strictEqual(dvClean(' Jo;h|n=s iPhone 15 Pro '), 'Johns iPhone 15 ');
    assert.strictEqual(new TextEncoder().encode(dvClean('è'.repeat(12))).length, 16);
    /* a save of the devices on a group member asks first, like the other client settings */
    const gq = [];
    f = await fixture(Object.assign({}, base, acl, {group_role: 'member', group_managed: 'clients', admin_password_set: 1}), {confirms: gq, confirm: false});
    await f.els['dv-save'].listeners.click();
    assert.strictEqual(f.posts().length, 0); assert(/From the group: devices and client limits\./.test(gq[0]), gq[0]);
  }
  /* Status tab, Wi-Fi clients: saved name first, mini buttons on one row, Allow / Block / Name / Fix IP as ACTION=client */
  {
    const anets = [{id: 1, enabled: 1, ssid: 'Home'}];
    const c1 = {mac: 'aa:bb:cc:dd:ee:01', name: 'learned-tv', ip: '10.0.1.5', network: 1, ssid: 'home', rssi: -50, rate: 866, rx_rate: 600, connected: 100, tx: 1000, rx: 2000, idle: 0};
    const c2 = Object.assign({}, c1, {mac: 'aa:bb:cc:dd:ee:02', name: 'Learned Phone', ip: '10.0.1.6'});
    const c3 = Object.assign({}, c1, {mac: 'aa:bb:cc:dd:ee:03', name: '', ip: '10.0.1.7'});
    const devs = [{mac: 'aa:bb:cc:dd:ee:01', name: 'TV', acc: 'AAAAAAA', ip: {}, off: {}}, {mac: 'aa:bb:cc:dd:ee:09', name: 'NAS', acc: 'DDDDDDD', ip: {'1': '10.0.1.9'}, off: {}}];
    const addr = [{n: 1, subnet: '10.0.1.0/24'}];
    const cl = {clients: [c1, c2, c3]};
    const prompts = [], confirms = [], o = {json: {'/clients.html': () => cl}, prompts, confirms};
    f = await fixture(Object.assign({}, fbase, {networks: anets, devices: devs, addr_nets: addr, devices_max: DEVICES_MAX}), o);
    const refreshNow = async () => { await f.els['refresh-now'].listeners.click(); await tick(); };
    await refreshNow();
    const rows = () => f.els['cl-list'].children, acts = i => rows()[i].children[rows()[i].children.length - 1].children[0];
    const btns = i => acts(i).children.map(x => x.textContent);
    assert.strictEqual(rows().length, 3);
    const total = i => rows()[i].children.filter(x => x.className === 'c-act')[0];
    const shown = i => total(i).textContent + total(i).children.map(x => x.textContent).join(' ');
    assert(shown(0).includes('1000 B') && shown(0).includes('2.0 KB'), 'no pair fields: the 32-bit counters: ' + shown(0));
    c1.tx_total = [1, 1000]; c1.rx_total = [2, 2000]; await refreshNow();
    assert(shown(0).includes('4.0 GB') && shown(0).includes('8.0 GB'), 'client totals past 4 GB: ' + shown(0));
    delete c1.tx_total; delete c1.rx_total; await refreshNow();
    assert.strictEqual(rows()[0].children[1].textContent, 'TV', 'the saved name first'); assert.strictEqual(rows()[1].children[1].textContent, 'Learned Phone', 'the learned name as fallback');
    assert.strictEqual(rows()[2].children[1].textContent, '10.0.1.7');
    assert.deepStrictEqual(btns(0), ['Disconnect', 'Default', 'Block', 'Name', 'Fix IP'], 'already allowed: Default instead of Allow');
    assert.deepStrictEqual(btns(1), ['Disconnect', 'Allow', 'Block', 'Name', 'Fix IP']);
    assert.strictEqual(acts(1).className, 'acts', 'the buttons side by side in one box');
    const click = async (i, label) => { const bt = acts(i).children.find(x => x.textContent === label); bt.listeners.click(); await tick(); await tick(); };
    const last = () => { const p = f.posts().pop().options.body; return [...p.entries()].map(([k, v]) => k + '=' + v).join('&'); };
    /* Name: prompt prefilled with the saved name, or the learned one */
    o.promptReply = 'Kitchen TV'; await click(0, 'Name');
    assert.deepStrictEqual(prompts.pop()[1], 'TV'); assert.strictEqual(last(), 'ACTION=client&OP=name&MAC=aa:bb:cc:dd:ee:01&NAME=Kitchen TV');
    assert.strictEqual(f.els['dv-r0-name'].value, 'Kitchen TV', 'the Devices list follows');
    o.promptReply = 'Mia'; await click(1, 'Name'); assert.deepStrictEqual(prompts.pop()[1], 'Learned Phone');
    assert.strictEqual(last(), 'ACTION=client&OP=name&MAC=aa:bb:cc:dd:ee:02&NAME=Mia');
    o.promptReply = ''; await click(0, 'Name'); assert.strictEqual(last(), 'ACTION=client&OP=name&MAC=aa:bb:cc:dd:ee:01&NAME=');
    let n0 = f.posts().length;
    o.promptReply = 'a;b'; await click(1, 'Name'); assert.strictEqual(f.posts().length, n0); assert(f.els['cl-msg'].className.includes('bad'));
    o.promptReply = null; await click(1, 'Name'); assert.strictEqual(f.posts().length, n0, 'prompt cancelled');
    /* Fix IP: prompt prefilled with the current address */
    o.promptReply = '10.0.1.77'; await click(1, 'Fix IP');
    assert.deepStrictEqual(prompts.pop()[1], '10.0.1.6'); assert.strictEqual(last(), 'ACTION=client&OP=fixip&MAC=aa:bb:cc:dd:ee:02&IP=10.0.1.77&NET=1');
    o.promptReply = '10.0.1.9'; n0 = f.posts().length; await click(1, 'Fix IP'); assert.strictEqual(f.posts().length, n0); assert(f.els['cl-msg'].textContent.includes('already'));
    o.promptReply = 'x.y'; await click(1, 'Fix IP'); assert.strictEqual(f.posts().length, n0);
    o.promptReply = '172.16.0.5'; await click(1, 'Fix IP'); assert.strictEqual(f.posts().length, n0); assert(f.els['cl-msg'].textContent.includes('main router'));
    o.promptReply = ''; await click(1, 'Fix IP'); assert.strictEqual(last(), 'ACTION=client&OP=fixip&MAC=aa:bb:cc:dd:ee:02&IP=&NET=1');
    /* emptied on a network without an address: nothing is sent, the other addresses stay */
    n0 = f.posts().length; await click(0, 'Fix IP'); assert.strictEqual(f.posts().length, n0); assert(f.els['cl-msg'].textContent.includes('no fixed address on this network'));
    /* Allow: the learned name is saved when there is no saved one; Block asks first */
    await click(2, 'Allow'); assert.strictEqual(last(), 'ACTION=client&OP=allow&MAC=aa:bb:cc:dd:ee:03&NET=1');
    await click(1, 'Allow'); assert.strictEqual(last(), 'ACTION=client&OP=allow&MAC=aa:bb:cc:dd:ee:02&NET=1', 'a saved name is not sent again');
    await click(1, 'Block'); assert(confirms.pop().startsWith('Block ')); assert.strictEqual(last(), 'ACTION=client&OP=block&MAC=aa:bb:cc:dd:ee:02&NET=1');
    o.confirm = false; n0 = f.posts().length; await click(2, 'Block'); assert.strictEqual(f.posts().length, n0, 'refused: nothing sent'); o.confirm = true;
    await click(0, 'Disconnect'); assert.strictEqual(last(), 'ACTION=client&OP=disconnect&MAC=aa:bb:cc:dd:ee:01');
    /* the unnamed client: Allow carries its learned name */
    f = await fixture(Object.assign({}, fbase, {networks: anets, devices: [], devices_max: DEVICES_MAX}), o);
    await refreshNow(); await click(0, 'Allow'); assert.strictEqual(last(), 'ACTION=client&OP=allow&MAC=aa:bb:cc:dd:ee:01&NAME=learned-tv&NET=1');
    assert.strictEqual(f.els['dv-r0-name'].value, 'learned-tv'); assert.strictEqual(f.els['dv-r0-access'].value, 'allow');
    /* a device removed in the Devices card (not saved) is not brought back by a Status action; the saved list gets it; Default / Unblock */
    f = await fixture(Object.assign({}, fbase, {networks: [{id: 1, enabled: 1, ssid: 'Home'}], devices: [{mac: 'aa:bb:cc:dd:ee:01', name: 'TV', acc: 'DDDDDDD', ip: {}, off: {}}, devs[1]], addr_nets: addr, devices_max: DEVICES_MAX}), o);
    await refreshNow();
    f.els['dv-r0-rm'].listeners.click(); assert.strictEqual(f.els['dv-list'].children.length, 1);
    o.promptReply = 'Telly'; await click(0, 'Name');
    assert.strictEqual(f.els['dv-list'].children.length, 1, 'not re-created in the list being edited');
    await f.els['dv-save'].listeners.click(); assert.strictEqual(f.posts().pop().options.body.get('LIST'), 'aa:bb:cc:dd:ee:09|NAS|default|1=10.0.1.9', 'the removal is what is saved');
    f = await fixture(Object.assign({}, fbase, {networks: [{id: 1, enabled: 1, ssid: 'Home'}], devices: [{mac: 'aa:bb:cc:dd:ee:01', name: 'TV', acc: 'BBBBBBB', ip: {}, off: {}}], devices_max: DEVICES_MAX}), o);
    await refreshNow(); assert.deepStrictEqual(btns(0), ['Disconnect', 'Allow', 'Unblock', 'Name', 'Fix IP']);
    await click(0, 'Unblock'); assert.strictEqual(last(), 'ACTION=client&OP=default&MAC=aa:bb:cc:dd:ee:01&NET=1'); assert.strictEqual(f.els['dv-r0-access'].value, 'default');
    assert(f.els['dv-r0-access1'] === undefined, 'the lines per network are closed');
    f = await fixture(Object.assign({}, base, {networks: [{id: 1, enabled: 1, ssid: 'Home'}, {id: 2, enabled: 1, ssid: 'G'}], devices: [devs[1]], devices_max: DEVICES_MAX}));
    assert.strictEqual(f.els['dv-r0-more'].attrs['aria-expanded'], 'false');
    f.els['dv-r0-more'].listeners.click(); assert.strictEqual(f.els['dv-r0-more'].attrs['aria-expanded'], 'true');
    assert.strictEqual(f.els['dv-r0-access2'].attrs['aria-label'], 'Access of NAS on network 2'); assert.strictEqual(f.els['dv-r0-more'].attrs['aria-label'], 'Settings per network of NAS');
    assert(page.includes('<small id="dv-use"></small>'));
    /* Block and Allow with the client's network: all networks only when alike on all, else that one */
    const js = fs.readFileSync(require('path').join(require('path').dirname(process.argv[2]), 'index.js'), 'utf8');
    const cut = name => { const at = js.indexOf('function ' + name + '('); return new Function('return ' + js.slice(at, js.indexOf('\n}', at) + 2))(); };
    const after = cut('dvAccessAfter');
    assert.strictEqual(after('DADDDDD', 'block', 1), 'BADDDDD'); assert.strictEqual(after('DBDDDDD', 'allow', 1), 'ABDDDDD');
    assert.strictEqual(after('BBBBBBB', 'allow', 4), 'AAAAAAA'); assert.strictEqual(after('DDDDDDD', 'block', 3), 'BBBBBBB');
    assert.strictEqual(after('DADDDDD', 'block', 0), 'DBDDDDD'); assert.strictEqual(after('DABDDDD', 'block', 0), 'DABDDDD');
    const kept = {ip: {'2': '10.0.2.5'}, off: {}, lost: '10.9.9.9'};
    cut('dvFix')(kept, '', 1); assert.deepStrictEqual([Object.keys(kept.ip), kept.lost], [['2'], '10.9.9.9']);
    /* an address typed per network reaches the compact field, which replaces every address */
    f = await fixture(Object.assign({}, base, {networks: [{id: 1, enabled: 1, ssid: 'Home'}, {id: 2, enabled: 1, ssid: 'G'}], devices: [{mac: 'aa:bb:cc:dd:ee:01', name: 'NAS', acc: 'DDDDDDD', ip: {'1': '10.0.1.9'}, off: {}}],
      addr_nets: [{n: 1, subnet: '10.0.1.0/24'}, {n: 2, subnet: '10.0.2.0/24'}], devices_max: DEVICES_MAX}));
    f.els['dv-r0-more'].listeners.click();
    const compact = () => f.els['dv-list'].children[0].children[2].children[0];
    assert.strictEqual(compact().value, '10.0.1.9');
    const per = f.els['dv-r0-ip2']; per.value = '10.0.2.9'; per.listeners.input(); per.listeners.change();
    assert.strictEqual(compact().textContent, '2 addresses', 'no compact field left to drop the second address');
    await f.els['dv-save'].listeners.click(); assert.strictEqual(f.posts().pop().options.body.get('LIST'), 'aa:bb:cc:dd:ee:01|NAS|default|1=10.0.1.9,2=10.0.2.9');
    /* a mistyped address next to one typed per network keeps a field where it can be fixed */
    f = await fixture(Object.assign({}, base, {networks: [{id: 1, enabled: 1, ssid: 'Home'}, {id: 2, enabled: 1, ssid: 'G'}], devices: [{mac: 'aa:bb:cc:dd:ee:01', name: 'NAS', acc: 'DDDDDDD', ip: {}, off: {}}],
      addr_nets: [{n: 1, subnet: '10.0.1.0/24'}, {n: 2, subnet: '10.0.2.0/24'}], devices_max: DEVICES_MAX}));
    f.els['dv-r0-more'].listeners.click();
    f.els['dv-r0-ip'].value = '10.9.9.9'; f.els['dv-r0-ip'].listeners.input();
    const other = f.els['dv-r0-ip2']; other.value = '10.0.2.9'; other.listeners.input(); other.listeners.change();
    let lost = f.els['dv-list'].children[0].children[2].children.find(c => c.id === 'dv-r0-ip?');
    assert.strictEqual(lost.value, '10.9.9.9');
    delete f.els['dv-r0-ip'];	/* the fake page keeps replaced elements by id */
    await f.els['dv-save'].listeners.click(); assert.strictEqual(f.posts().length, 0); assert(f.els['dv-r0-ip?'].focused, 'the refusal leads to the field');
    lost = f.els['dv-r0-ip?']; lost.value = '10.0.1.7'; lost.listeners.change();
    await f.els['dv-save'].listeners.click(); assert.strictEqual(f.posts().pop().options.body.get('LIST'), 'aa:bb:cc:dd:ee:01|NAS|default|1=10.0.1.7,2=10.0.2.9');
    /* Add a device, per network: the choice exists with two or more active networks */
    const nets2 = [{id: 1, enabled: 1, ssid: 'Home'}, {id: 2, enabled: 1, ssid: 'Guests'}, {id: 3, enabled: 0, ssid: 'Off'}];
    const nat2 = [{n: 1, subnet: '10.0.1.0/24'}, {n: 2, subnet: '10.0.2.0/24'}];
    f = await fixture(Object.assign({}, base, {networks: [nets2[0]], devices: [], addr_nets: nat2, devices_max: DEVICES_MAX}));
    assert.strictEqual(f.els['dv-scope-box'].hidden, true, 'one network: no choice');
    assert.deepStrictEqual(['dv-new', 'dv-ip-box', 'dv-access-box'].map(i => f.els[i].hidden), [true, false, false]);
    const fresh = async (addr) => {
      const x = await fixture(Object.assign({}, base, {networks: nets2, devices: [], addr_nets: addr || nat2, devices_max: DEVICES_MAX}));
      x.scope = v => { x.els['dv-scope'].value = v; x.els['dv-scope'].listeners.change(); };
      x.set = (id, v, type) => { x.els[id].value = v; x.els[id].listeners[type || 'input'](); };
      x.add = () => x.els['dv-add'].listeners.click();
      x.sent = async () => { await x.els['dv-save'].listeners.click(); return x.posts().pop().options.body.get('LIST'); };
      x.els['dv-mac'].value = 'aa:bb:cc:dd:ee:05'; x.els['dv-name'].value = 'Cam'; x.els['dv-access'].value = 'default';
      return x;
    };
    f = await fresh();
    assert.strictEqual(f.els['dv-scope-box'].hidden, false); assert.strictEqual(f.els['dv-scope'].value, 'all');
    /* All to Per network: what was typed reaches every line, the address the line of its network */
    f.els['dv-access'].value = 'block'; f.els['dv-ip'].value = '10.0.2.7'; f.scope('per');
    assert.deepStrictEqual(['dv-new', 'dv-ip-box', 'dv-access-box'].map(i => f.els[i].hidden), [false, true, true]);
    assert.strictEqual(f.els['dv-new'].children.length, 2, 'the active networks');
    assert.strictEqual(f.els['dv-new'].children[1].children[0].textContent, 'Network 2 (Guests)');
    assert.deepStrictEqual([1, 2].map(n => [f.els['dv-new-access' + n].value, f.els['dv-new-ip' + n].value]), [['block', ''], ['block', '10.0.2.7']]);
    assert.strictEqual(f.els['dv-new-access1'].attrs['aria-label'], 'Access of the new device on network 1');
    assert.strictEqual(f.els['dv-new-ip1'].attrs['aria-label'], 'Fixed address of the new device on network 1');
    /* back to All with equal values: nothing to warn about */
    f.scope('all'); assert.strictEqual(f.els['dv-mixed'].textContent, ''); assert.deepStrictEqual([f.els['dv-access'].value, f.els['dv-ip'].value], ['block', '10.0.2.7']);
    /* different values: warned, and kept until Add */
    f.scope('per'); f.set('dv-new-access1', 'allow', 'change'); f.set('dv-new-ip1', '10.0.1.7'); f.scope('all');
    assert(f.els['dv-mixed'].textContent.includes('to all of them'), f.els['dv-mixed'].textContent);
    f.scope('per'); assert.strictEqual(f.els['dv-mixed'].textContent, '');
    assert.deepStrictEqual([1, 2].map(n => [f.els['dv-new-access' + n].value, f.els['dv-new-ip' + n].value]), [['allow', '10.0.1.7'], ['block', '10.0.2.7']]);
    /* a field edited under All replaces that setting on every network */
    f.scope('all'); f.els['dv-access'].value = 'allow'; f.scope('per');
    assert.deepStrictEqual([1, 2].map(n => [f.els['dv-new-access' + n].value, f.els['dv-new-ip' + n].value]), [['allow', '10.0.1.7'], ['allow', '10.0.2.7']]);
    /* an error on one network only: its field gets the focus and nothing is added */
    f.set('dv-new-ip2', '10.0.1.8'); f.add();
    assert.strictEqual(f.els['dv-list'].children.length, 1); assert(f.els['dv-list'].children[0].children[0].textContent === 'No devices.');
    assert(f.els['dv-msg'].className.includes('bad') && f.els['dv-msg'].textContent.includes('is not in network 2'), f.els['dv-msg'].textContent);
    assert(f.els['dv-new-ip2'].focused); assert(!f.els['dv-new-ip1'].focused);
    /* Add with values per network: the row opens, the form is empty and back on All */
    f.set('dv-new-ip2', '10.0.2.8'); f.set('dv-new-access2', 'block', 'change'); f.add();
    assert.strictEqual(f.els['dv-list'].children.length, 2, 'the row and its lines'); assert.strictEqual(f.els['dv-r0-more'].attrs['aria-expanded'], 'true');
    assert.deepStrictEqual(['dv-mac', 'dv-name', 'dv-ip', 'dv-access', 'dv-scope'].map(i => f.els[i].value), ['', '', '', 'default', 'all']);
    assert.strictEqual(f.els['dv-new'].hidden, true); assert.strictEqual(f.els['dv-mixed'].textContent, '');
    assert.strictEqual(await f.sent(), 'aa:bb:cc:dd:ee:05|Cam|ABAAAAA|1=10.0.1.7,2=10.0.2.8');
    /* Add under All after a warning: the values shown, on every network; the row stays closed */
    f = await fresh(); f.scope('per'); f.set('dv-new-access1', 'block', 'change'); f.set('dv-new-ip2', '10.0.2.9'); f.scope('all');
    assert(f.els['dv-mixed'].textContent); f.add();
    assert.strictEqual(f.els['dv-list'].children.length, 1);
    assert.strictEqual(await f.sent(), 'aa:bb:cc:dd:ee:05|Cam|default|2=10.0.2.9');
    /* an address where no line takes one: refused on the single field */
    f = await fresh([]); f.els['dv-ip'].value = '10.0.1.7'; f.scope('per'); f.add();
    assert.strictEqual(f.els['dv-scope'].value, 'all'); assert(f.els['dv-ip'].focused && f.els['dv-msg'].textContent.includes('in no network'));

    /* the form is closed until its button: open, Cancel, Escape */
    assert(/<button[^>]* id="dv-open"[^>]* aria-expanded="false" aria-controls="dv-form">Add a device<\/button><button type="button" id="dv-save">/.test(page), 'both buttons outside the form');
    assert(/<div class="net-box add-form" id="dv-form"[^>]* hidden>/.test(page), 'closed in the page');
    const formHtml = page.slice(page.indexOf('id="dv-form"'), page.indexOf('id="dv-msg"'));
    ['dv-mac', 'dv-name', 'dv-scope', 'dv-ip', 'dv-access', 'dv-new', 'dv-mixed', 'dv-add', 'dv-cancel'].forEach(id => assert(formHtml.includes('id="' + id + '"'), id));
    const openForm = async devices => {
      const x = await fixture(Object.assign({}, base, {networks: nets2, devices: devices || [], addr_nets: nat2, devices_max: DEVICES_MAX}));
      x.els['dv-form'].hidden = true;	/* as in the page */
      x.click = id => x.els[id].listeners.click();
      x.closed = why => {
        assert.deepStrictEqual([x.els['dv-form'].hidden, x.els['dv-open'].attrs['aria-expanded'], x.els['dv-open'].focused], [true, 'false', true], why);
        assert.deepStrictEqual(['dv-mac', 'dv-name', 'dv-ip', 'dv-access', 'dv-scope'].map(i => x.els[i].value), ['', '', '', 'default', 'all'], why);
        assert.strictEqual(x.els['dv-new'].hidden, true, why); x.els['dv-open'].focused = false;
      };
      x.click('dv-open');
      assert.deepStrictEqual([x.els['dv-form'].hidden, x.els['dv-open'].attrs['aria-expanded'], x.els['dv-mac'].focused], [false, 'true', true]);
      return x;
    };
    const key = (x, k) => { let stopped = false; x.els['dv-form'].listeners.keydown({key: k, preventDefault() { stopped = true; }}); return stopped; };
    f = await openForm();
    assert.strictEqual(f.els['dv-use'].textContent, '0 of at most ' + DEVICES_MAX + ' devices.');
    f.click('dv-open'); f.closed('the button closes an empty form');
    f.click('dv-open'); f.els['dv-mac'].value = 'aa:bb'; f.els['dv-name'].value = 'Cam'; f.els['dv-access'].value = 'block'; f.click('dv-add');
    assert(!f.els['dv-form'].hidden && f.els['dv-msg'].className.includes('bad'), 'an error leaves the form open');
    assert.deepStrictEqual(['dv-mac', 'dv-name', 'dv-access'].map(i => f.els[i].value), ['aa:bb', 'Cam', 'block']);
    f.els['dv-scope'].value = 'per'; f.els['dv-scope'].listeners.change();
    f.click('dv-cancel'); f.closed('Cancel'); assert.strictEqual(f.els['dv-msg'].textContent, '', 'its error goes too');
    f.click('dv-open'); f.els['dv-name'].value = 'Cam'; assert(!key(f, 'a') && !f.els['dv-form'].hidden);
    assert(key(f, 'Escape')); f.closed('Escape');
    f.click('dv-open'); f.els['dv-scope'].value = 'per'; f.els['dv-scope'].listeners.change();
    assert.deepStrictEqual([1, 2].map(n => f.els['dv-new-access' + n].value), ['default', 'default'], 'nothing left of the discarded device');
    /* Add: in the list, the form closes, the message stays and Cancel does not take it away */
    f = await openForm([{mac: 'aa:bb:cc:dd:ee:01', name: 'TV', acc: 'DDDDDDD', ip: {}, off: {}}]);
    assert.strictEqual(f.els['dv-use'].textContent, '1 of at most ' + DEVICES_MAX + ' devices.');
    f.els['dv-mac'].value = 'aa:bb:cc:dd:ee:05'; f.els['dv-name'].value = 'Cam';
    /* the button pressed again is Cancel, with something typed too */
    f.els['dv-mac'].value = 'aa:bb:cc:dd:ee:09'; f.els['dv-name'].value = 'Gone'; f.click('dv-open'); f.closed('the button is Cancel');
    assert.strictEqual(f.posts().length, 0); assert.strictEqual(f.els['dv-list'].children.length, 1);
    f.click('dv-open'); f.els['dv-mac'].value = 'aa:bb:cc:dd:ee:05'; f.els['dv-name'].value = 'Cam';
    /* Save with a device typed and not added: said, nothing sent, nothing lost */
    for (const id of ['dv-save']) {
      f.els['dv-add'].focused = false; await f.click(id);
      assert.strictEqual(f.posts().length, 0, id); assert(!f.els['dv-form'].hidden && f.els['dv-add'].focused, id); assert.strictEqual(f.els['dv-mac'].value, 'aa:bb:cc:dd:ee:05', id);
      assert(f.els['dv-msg'].className.includes('bad') && f.els['dv-msg'].textContent.includes('press Add to include it or Cancel'), id);
    }
    f.click('dv-add'); f.closed('Add'); assert.strictEqual(f.els['dv-list'].children.length, 2);
    assert.strictEqual(f.els['dv-msg'].textContent, 'Added to the list: press Save to apply.');
    f.click('dv-open'); f.click('dv-cancel'); assert(f.els['dv-msg'].textContent.includes('press Save'), 'Cancel keeps the reminder');
    /* settings per network alone count as typed; an empty open form does not stop Save */
    f.click('dv-open'); f.els['dv-scope'].value = 'per'; f.els['dv-scope'].listeners.change();
    f.els['dv-new-access2'].value = 'block'; f.els['dv-new-access2'].listeners.change();
    await f.click('dv-save'); assert.strictEqual(f.posts().length, 0);
    f.click('dv-cancel'); f.click('dv-open'); await f.click('dv-save');
    assert.strictEqual(f.posts().pop().options.body.get('LIST'), 'aa:bb:cc:dd:ee:01|TV|default|;aa:bb:cc:dd:ee:05|Cam|default|');

    /* CSS: the header switch rule wins over input.fwr-switch; the print rules keep the network headers */
    const css = fs.readFileSync(require('path').join(require('path').dirname(process.argv[2]), 'index.css'), 'utf8');
    assert(css.includes('.net-hd input.net-tog{position:absolute;right:46px;'), 'switch selector as specific as input.fwr-switch');
    assert(css.includes('.net-hd button.net-qr{position:absolute;') && css.includes('.net-qr::after{') && !css.includes('.net-share'), 'QR button placed in the header, larger touch area');
    assert(/\ninput,select,textarea\{[^}]*scroll-margin-top:\d+px/.test(css), 'a focused field keeps its label in view');
    /* the buttons that open a panel: all with aria-expanded and aria-controls in the page, lit by one rule that
     * changes no size; the network headers keep their arrow */
    const openers = (page.match(/<button[^>]*aria-expanded[^>]*>/g) || []).map(b => / id="([^"]+)"/.exec(b)[1] + ' ' + / aria-controls="([^"]+)"/.exec(b)[1]);
    assert.deepStrictEqual(openers, ['dv-open dv-form', 'fwr-add fwr-edit', 'pf-open pf-form', 'rt-open rt-form']);
    assert.strictEqual((css.match(/button\[aria-expanded/g) || []).length, 1, 'one rule');
    const lit = /\nbutton\[aria-expanded=true\]:not\(\.net-head\)\{([^}]*)\}/.exec(css);
    assert(lit && /^background:color-mix\(in srgb,var\(--accent\) \d+%,var\(--card\)\);color:var\(--accent\);box-shadow:inset [^;]+$/.test(lit[1]), 'lit: colours and shadow only, not the look of a primary button');
    assert(css.indexOf('button.secondary{') < css.indexOf(lit[0]) && /button:focus\{outline:2px solid var\(--accent\);outline-offset:1px\}/.test(css), 'the focus ring stays around it');
    const pr = css.slice(css.indexOf('@media print'));
    assert(pr.includes('.refresh-bar,#session-banner,button:not(.net-head),') && !/[,{]button[,{]/.test(pr), 'print: the network headers stay');
  }
  {
    /* risky actions are confirmed in the page's dialog; Block and Allow can be undone */
    assert(page.includes('<dialog id="ask-dlg" aria-labelledby="ask-title" aria-describedby="ask-text">'));
    const tick = () => new Promise(r => setImmediate(r)), flush = async () => { for (let i = 0; i < 4; i++) await tick(); };
    const dialog = f => {
      const d = f.els['ask-dlg'];
      d.shown = 0; d.open = false;
      d.showModal = function () { assert(!this.open, 'one dialog at a time'); this.open = true; this.shown++; };
      d.close = function () { this.open = false; if (this.listeners.close) this.listeners.close(); };
      return d;
    };
    const press = async (f, id) => { f.els[id].listeners.click(); await flush(); };
    /* the three ways to say no, then yes: trigger() starts the action from the page */
    const check = async (f, name, action, trigger, sent) => {
      const d = dialog(f), confirms = f.ctx.window.confirm;
      f.ctx.window.confirm = () => assert.fail(name + ': the dialog, not confirm()');
      for (const no of ['cancel', 'esc', 'close']) {
        const p = trigger();
        assert(d.open && f.els['ask-cancel'].focused, name + ': open, Cancel focused');
        assert.strictEqual(f.els['ask-ok'].textContent, action);
        assert(f.els['ask-title'].textContent && f.els['ask-text'].textContent);
        assert.strictEqual(f.posts().length, 0, name + ': nothing sent before the answer');
        if (no === 'cancel') await press(f, 'ask-cancel'); else { d.close(); await flush(); }
        await p;
        assert(!d.open && f.posts().length === 0, name + ' ' + no + ': no request');
      }
      const p = trigger();
      trigger();
      f.els['ask-dlg'].listeners.close();	/* a late close event of an earlier opening */
      assert(d.open && d.shown === 4, name + ': a second trigger does not reopen');
      f.els['ask-ok'].listeners.click(); f.els['ask-ok'].listeners.click(); await p; await flush();
      assert.strictEqual(f.posts().length, 1, name + ': one request');
      assert.strictEqual(f.posts()[0].url, sent);
      f.ctx.window.confirm = confirms;
    };
    const fallback = async (f, name, trigger, starts) => {
      let asked = '';
      f.ctx.window.confirm = q => { asked = q; return false; };
      await trigger(); await flush();
      assert(asked.startsWith(starts) && f.posts().length === 0, name + ': confirm() without showModal, refused');
      f.ctx.window.confirm = () => true;
      await trigger(); await flush();
      assert.strictEqual(f.posts().length, 1, name + ': confirm() accepted');
    };
    const admin = Object.assign({}, base, {admin_password_set: 1}), err = {reply: 'ERROR: test'};
    const actions = [
      ['install', 'Install', '/firmware_apply.html?ACTION=install', 'Install x.img to flash', async () => {
        const f = await fixture(admin, err); f.els['fw-file'].files = [{name: 'x.img', size: 900000}];
        return [f, () => f.els['fw-install'].listeners.click()]; }],
      ['restore', 'Restore', '/config_restore.html', 'Replace the settings with “x.txt”', async () => {
        const f = await fixture(admin, err); f.els['restore-file'].files = [{name: 'x.txt', size: 100}];
        return [f, () => f.els.restore.listeners.click()]; }],
      ['admin password', 'Remove password', '/admin_apply.html', 'Remove the admin password?', async () => {
        const f = await fixture(admin); f.els['admin-user'].value = 'admin';
        return [f, () => f.els['admin-form'].listeners.submit({preventDefault() {}})]; }],
      ['network 1', 'Switch off', '/system_apply.html', 'Switch off network 1?', async () => {
        const f = await fixture(fbase), c = f.els['net1-on'];
        return [f, () => { c.checked = false; return c.listeners.change(); }]; }]
    ];
    for (const [name, action, url, starts, make] of actions) {
      let [f, trigger] = await make();
      await check(f, name, action, trigger, url);
      [f, trigger] = await make();
      await fallback(f, name, trigger, starts);
    }
    {
      const f = await fixture(fbase), c = f.els['net1-on'], d = dialog(f);
      c.checked = false; const p = c.listeners.change(); await press(f, 'ask-cancel'); await p;
      assert(c.checked && c.focused && !d.open, 'network 1 cancelled: switched on again, focus back');
    }
    {
      const f = await fixture(fbase), c = f.els['net1-on'], sum = f.els['net1-sum'], d = dialog(f);
      f.els['net1-head'].listeners.click();
      /* the change bubbles to the form, which writes the summary while the dialog is open */
      c.checked = false; const p = c.listeners.change(); f.els['setup-form'].listeners.change();
      assert(/ off$/.test(sum.textContent), sum.textContent);
      await press(f, 'ask-cancel'); await p;
      assert(c.checked && !d.open && !/ off$/.test(sum.textContent), 'network 1 cancelled: summary back, ' + sum.textContent);
    }
    /* a browser drops the focus on the body when the focused switch is disabled */
    for (const [elsewhere, failed] of [[false, false], [false, true], [true, false]]) {
      const f = await fixture(fbase, failed ? {reply: 'ERROR: test'} : {}), c = f.els['net1-on'], d = dialog(f), other = f.els['net2-on'];
      let off = false, seen = 0;
      const focus = el => function () { if (!el.disabled) f.doc.activeElement = this; };
      c.focus = focus(c); other.focus = focus(other);
      Object.defineProperty(c, 'disabled', {get: () => off, set(v) {
        off = v;
        if (v && f.doc.activeElement === c) { seen++; f.doc.activeElement = f.doc.body; if (elsewhere) other.focus(); }
      }});
      c.focus(); c.checked = false; const p = c.listeners.change(); await press(f, 'ask-ok'); await p; await flush();
      assert(!d.open && seen === 1 && !c.disabled, 'network 1 switched off: the switch had the focus while sending');
      assert.strictEqual(f.doc.activeElement, elsewhere ? other : c, elsewhere ? 'focus moved by the user stays' : 'focus back on the switch' + (failed ? ' after an error' : ''));
    }
    {
      /* a click on the backdrop targets the dialog itself: nothing is decided, Cancel keeps the focus */
      const [f, trigger] = await actions[0][4](), d = dialog(f), p = trigger(), cancel = f.els['ask-cancel'];
      cancel.focused = false; d.listeners.click({target: f.els['ask-text'], detail: 1});
      assert(!cancel.focused, 'a click on the text leaves the focus alone');
      d.listeners.click({target: d, detail: 2}); await flush();
      assert(cancel.focused && d.open && f.posts().length === 0, 'backdrop click: focus on Cancel, dialog open, nothing sent');
      await press(f, 'ask-cancel'); await p;
    }

    const cli = {mac: 'aa:bb:cc:dd:ee:01', name: 'Phone', ip: '10.0.1.5', network: 1, signal: -50, connected: 10, idle: 0, tx: 1, rx: 1};
    const setup = async (devs, extra) => {
      const st = Object.assign({}, fbase, {networks: [{id: 1, enabled: 1, ssid: 'Home'}], devices: devs, devices_max: DEVICES_MAX}, extra || {});
      let f = null;
      /* the list the device holds: the one at the start plus the requests sent; o.over replaces it
       * (a change made elsewhere, or an old reading), o.unread makes the settings unreadable */
      const held = () => {
        let list = devs.map(d => Object.assign({}, d));
        for (const c of f ? f.posts() : []) {
          const b = c.options.body, op = b.get('OP'), name = b.get('NAME');
          if (b.get('LIST') !== null && b.get('LIST') !== undefined) {
            list = b.get('LIST').split(';').filter(x => x).map(x => { const p = x.split('|'); return {mac: p[0], name: p[1], acc: 'DDDDDDD', ip: {}, off: {}}; });
            continue;
          }
          if (!op || op === 'disconnect') continue;
          let d = list.find(x => x.mac === b.get('MAC'));
          if (op === 'remove') { list = list.filter(x => x !== d); continue; }
          if (!d) list.push(d = {mac: b.get('MAC'), name: '', acc: 'DDDDDDD', ip: {}, off: {}});
          if (op === 'name') d.name = name;
          else {
            const alike = /^(A{7}|B{7}|D{7})$/.test(d.acc), to = op.charAt(0).toUpperCase(), net = +b.get('NET');
            /* as the device: all networks only when alike on all of them, else the client's one */
            d.acc = op === 'access' ? b.get('ACC') : d.acc.split('').map((x, i) => (net ? alike || i === net - 1 : alike || x !== 'D') ? to : x).join('');
            if (name && !d.name) d.name = name;
          }
          if (!d.name && !Object.keys(d.ip).length && d.acc === 'DDDDDDD') list = list.filter(x => x !== d);
        }
        return list;
      };
      const o = {json: {'/clients.html': () => ({clients: [cli]}), '/wifi_state.html': () => {
        if (o.unread) throw new Error('timeout');
        return Object.assign({addr_nets: [{n: 1, subnet: '10.0.1.0/24'}]}, st, {devices: o.over || held()});
      }}, manualTimers: true, confirms: []};
      f = await fixture(Object.assign({addr_nets: [{n: 1, subnet: '10.0.1.0/24'}]}, st), o);
      await f.els['refresh-now'].listeners.click(); f.fire(); await flush();
      const click = async label => {
        const rows = f.els['cl-list'].children, cells = rows[0].children;
        cells[cells.length - 1].children[0].children.find(x => x.textContent === label).listeners.click(); await flush();
      };
      const sent = () => f.posts().map(c => [...c.options.body.entries()].filter(([k]) => k !== 'ACTION' && k !== 'MAC').map(([k, v]) => k + '=' + v).join('&'));
      return {f, o, click, sent, confirms: o.confirms, toast: f.els['undo-toast'], text: f.els['undo-text'], btn: f.els['undo-btn']};
    };
    const dev = over => Object.assign({mac: cli.mac, name: 'TV', acc: 'DDDDDDD', ip: {}, off: {}}, over);
    for (const [devs, label, want, what] of [
      [[], 'Block', ['OP=remove'], 'no entry'],
      [[], 'Allow', ['OP=remove'], 'no entry'],
      [[dev({acc: 'AAAAAAA'})], 'Block', ['OP=access&ACC=AAAAAAA'], 'allowed before'],
      [[dev({acc: 'BBBBBBB'})], 'Allow', ['OP=access&ACC=BBBBBBB'], 'blocked before'],
      [[dev({acc: 'DABDDDD'})], 'Block', ['OP=access&ACC=DABDDDD'], 'different per network before'],
      [[dev({name: '', ip: {'1': '10.0.1.5'}})], 'Allow', ['OP=access&ACC=DDDDDDD', 'OP=name&NAME='], 'the learned name is removed']
    ]) {
      const t = await setup(devs.map(d => Object.assign({}, d)));
      await t.click(label);
      const only = what === 'different per network before' ? ' on network 1 only' : '';
      assert(!t.toast.hidden && !t.btn.hidden && t.text.textContent.endsWith((label === 'Block' ? ' blocked' : ' allowed') + only + '.'), what + ': offered');
      assert.strictEqual(t.f.els['cl-msg'].textContent.includes(' only (see Network → Devices).'), !!only, what + ': result');
      assert(t.f.delays().includes(10000), 'stays some seconds');
      if (label === 'Block') assert(t.confirms[0].endsWith(only ? ' refused on network 1 only (see Network → Devices).' : ' refused on the networks open to everyone.'), what + ': confirm ' + t.confirms[0]);
      await press(t.f, 'undo-btn'); await press(t.f, 'undo-btn');
      assert.deepStrictEqual(t.sent().slice(1), want, label + ', ' + what);
      assert(t.toast.hidden && t.f.els['cl-msg'].textContent.endsWith('undone.'), what + ': done');
      await t.f.els['dv-save'].listeners.click(); await flush();
      assert.strictEqual(t.f.posts().pop().options.body.get('LIST'), devs.map(d => [d.mac, d.name, ({DDDDDDD: 'default', AAAAAAA: 'allow', BBBBBBB: 'block'})[d.acc] || d.acc, Object.keys(d.ip).map(n => n + '=' + d.ip[n]).join(',')].join('|')).join(';'), what + ': the list as before');
    }
    let t = await setup([]);
    await t.click('Block'); t.o.reply = 'ERROR: saving to flash failed'; await press(t.f, 'undo-btn');
    assert(!t.toast.hidden && t.btn.hidden && t.text.textContent === 'Could not undo: saving to flash failed', 'failed undo: shown');
    assert(t.f.els['cl-msg'].className.includes('bad'));
    t = await setup([]);
    await t.click('Block'); t.f.fire(); await flush();
    assert(t.toast.hidden, 'gone after its time'); await press(t.f, 'undo-btn'); assert.strictEqual(t.f.posts().length, 1);
    t = await setup([]);
    await t.click('Block'); await t.click('Disconnect');
    assert(t.toast.hidden, 'another action: withdrawn'); await press(t.f, 'undo-btn'); assert.strictEqual(t.f.posts().length, 2);
    t = await setup([]);
    await t.click('Allow'); t.f.els['undo-btn'].listeners.click(); await t.click('Block');
    assert(t.f.posts().length === 2 && t.sent()[1] === 'OP=remove', 'no other action while undoing');
    t = await setup([]);
    await t.click('Block'); t.f.els['dv-r0-rm'].listeners.click(); t.o.reply = 'OK\n'; await t.f.els['dv-save'].listeners.click(); await flush();
    const n = t.f.posts().length; await press(t.f, 'undo-btn');
    assert(t.f.posts().length === n && t.text.textContent.includes('has changed since'), 'entry changed meanwhile: nothing sent');
    t = await setup([], {group_role: 'member', group_managed: 'clients'});
    t.toast.hidden = true; await t.click('Block');
    assert(t.f.posts().length === 1 && t.toast.hidden, 'list managed by the group: no undo');
    t = await setup([]);
    t.toast.hidden = true; t.o.reply = 'ERROR: no'; await t.click('Block');
    assert(t.toast.hidden, 'refused Block: no undo');
    /* saved elsewhere after the page's last reading: Undo puts that back */
    const saved = [dev({name: 'NAS', ip: {'1': '10.0.1.9'}})];
    t = await setup([]);
    t.o.over = saved; await t.click('Block'); t.o.over = [dev({name: 'NAS', ip: {'1': '10.0.1.9'}, acc: 'BBBBBBB'})]; await press(t.f, 'undo-btn');
    assert.strictEqual(t.sent()[1], 'OP=access&ACC=DDDDDDD', 'the previous state is read before Block');
    t = await setup([]);
    t.o.unread = true; t.toast.hidden = true; await t.click('Block');
    assert(t.f.posts().length === 1 && t.toast.hidden, 'state not read: Block sent, no undo');
    /* changed elsewhere after Block */
    t = await setup([]);
    await t.click('Block'); t.o.over = [dev({name: 'NAS', acc: 'BBBBBBB'})]; await press(t.f, 'undo-btn');
    assert(t.f.posts().length === 1 && t.text.textContent.includes('has changed since'), 'changed elsewhere: not overwritten');
    t = await setup([]);
    await t.click('Block'); t.o.unread = true; await press(t.f, 'undo-btn');
    assert(t.f.posts().length === 1 && t.text.textContent === 'Could not undo: the device list could not be read.', 'state not read at Undo: nothing sent');
    /* a poll sent before Block and answered after it leaves an old list in the page */
    t = await setup([]);
    await t.click('Block'); t.o.over = []; t.f.els['refresh-now'].listeners.click(); t.f.fire(1500); await flush(); t.o.over = null; await press(t.f, 'undo-btn');
    assert.strictEqual(t.sent()[1], 'OP=remove', 'old reading in the page: Undo still works');
    {
      /* the outcome of an action outlives the readings of the list for 10 s */
      const t = await setup([]), list = t.o.json['/clients.html'], msgEl = t.f.els['cl-msg'];
      /* a clock of this page only: its context shares Date with the tests */
      let clock = 0;
      t.f.ctx.Date = class extends Date { static now() { return clock; } };
      const at = ms => { clock = ms; };
      const read = async () => { await t.f.els['refresh-now'].listeners.click(); t.f.fire(700); await flush(); };
      at(1000000); await t.click('Block');
      const outcome = msgEl.textContent;
      assert(outcome.includes(' blocked. '), 'outcome shown');
      at(1009999); await read();
      assert(msgEl.textContent === outcome && msgEl.className === 'msg good', 'outcome kept by a reading');
      t.o.json['/clients.html'] = () => { throw new Error('timeout'); }; await read();
      assert(msgEl.textContent === 'Could not read the client list.' && msgEl.className === 'msg bad', 'read error shown');
      t.o.json['/clients.html'] = list; await read();
      assert.strictEqual(msgEl.textContent, outcome, 'outcome again once the list is read');
      at(1010000); await read();
      assert(msgEl.textContent.startsWith('Name and IP come from') && msgEl.className === 'msg', 'then the help again');
      t.o.unread = true;
      await press(t.f, 'undo-btn'); await read();
      assert(msgEl.textContent.startsWith('Could not undo: ') && msgEl.className === 'msg bad', 'failed Undo kept by a reading');
    }
    /* while the state is being read no other action overtakes Block */
    t = await setup([]);
    const first = t.click('Block'); await t.click('Disconnect'); await first; await flush();
    assert.deepStrictEqual(t.sent(), ['OP=block&NAME=Phone&NET=1'], 'no other action while reading');
    {
      const [f, trigger] = await actions[0][4](), d = dialog(f), p = trigger();
      f.els['ask-ok'].listeners.click({detail: 2}); await flush();
      assert(d.open && f.posts().length === 0, 'second click of a double click: not confirmed');
      f.els['ask-ok'].listeners.click({detail: 0}); await p; await flush();
      assert(!d.open && f.posts().length === 1, 'keyboard confirms');
    }
    {
      /* every save that restarts, and the other questions: nothing before the answer, no on Cancel, Esc and
       * close, and after yes one request with the same data the window.confirm path sends */
      const bodyOf = c => c.url + ' ' + (c.options.body instanceof URLSearchParams ? c.options.body.toString() : Object.keys(c.options.body).join());
      const on = async (st, id, prepare, opts, ev) => {
        const f = await fixture(st, Object.assign({reply: 'ERROR: test'}, opts));
        if (prepare) prepare(f);
        return [f, () => { assert(f.els[id].listeners[ev || 'click'], id + ': no listener'); return f.els[id].listeners[ev || 'click']({preventDefault() {}}); }];
      };
      const wss = Object.assign({}, admin, {wireguard: {port: 51820}});
      const peer = {mac: '00:11:22:33:44:55', ip: '192.168.1.20', name: 'kitchen', fw: '3.6.7', role: 'member', uplink: 'wifi', gen: 4, age: 3, state: 'in sync', accept: 'wifi:1', pending: ''};
      const grpState = {role: 'controller', key: true, state: 'controller', set: 'wifi:1', gen: 4, gap: 0, accept: 'wifi:1', peers: [peer]};
      const grpOpts = {hash: '#group', json: {'/group_state.html': grpState}};
      const saves = [
        ['networks', 'Save and restart', false, () => on(fbase, 'setup-form', null, {}, 'submit')],
        ['radio', 'Save and restart', false, () => on(fbase, 'radio-save')],
        ['fixed address', 'Save and restart', false, () => on(fbase, 'addr-save', f => { f.els['addr-mode'].value = 'static';
          f.els['addr-ip'].value = '192.168.1.50'; f.els['addr-mask'].value = '255.255.255.0'; f.els['addr-gw'].value = '192.168.1.1'; })],
        ['rescue address', 'Save and restart', false, () => on(fbase, 'rescue-save', f => { f.els['rescue-addr'].value = '192.168.12.1/24'; })],
        ['region', 'Save and restart', false, () => on(admin, 'region-save')],
        ['WireGuard', 'Save and restart', false, () => on(wss, 'wg-form', null, {}, 'submit')],
        ['restart', 'Restart', false, () => on(admin, 'reboot')],
        ['factory', 'Erase and restart', true, () => on(admin, 'factory')],
        ['counters', 'Reset counters', true, () => on(admin, 'counters-reset')],
        ['trace log', 'Save Trace level', true, () => on(admin, 'logging-save', f => { f.els['serial-quiet'].value = '0'; f.els['drv-log'].value = '3';
          f.els['drv-log'].selectedOptions = [{textContent: 'Trace'}]; })],
        ['RAM test', 'Run in RAM', false, () => on(admin, 'fw-test', f => { f.els['fw-file'].files = [{name: 'x.img', size: 900000}]; })],
        ['group restart', 'Restart', false, () => on(admin, 'grp-restart-now', null, grpOpts)],
        ['group share', 'Save and replace', true, () => on(admin, 'grp-share-save', f => { f.els['grp-c-fw'].checked = true; }, grpOpts)],
        ['group forget', 'Forget', true, () => on(admin, 'grp-forget', null, grpOpts)],
        ['group guard', 'Save here anyway', false, () => on(Object.assign({}, admin, {group_role: 'member', group_managed: 'maint'}), 'telnet-save')]
      ];
      for (const [name, action, risk, make] of saves) {
        let [f, trigger] = await make();
        let seen = 0;
        f.ctx.window.confirm = () => { seen++; return true; };
        await trigger(); await flush();
        assert.strictEqual(seen, 1, name + ': one question');
        assert.strictEqual(f.posts().length, 1, name + ': one request with confirm()');
        const want = bodyOf(f.posts()[0]);
        [f, trigger] = await make();
        const d = dialog(f), ok = f.els['ask-ok'], cancel = f.els['ask-cancel'];
        f.ctx.window.confirm = () => assert.fail(name + ': the dialog, not confirm()');
        for (const no of ['cancel', 'esc']) {
          ok.focused = cancel.focused = false;
          const q = trigger(); await flush();
          assert(d.open && (risk ? cancel : ok).focused && !(risk ? ok : cancel).focused, name + ': focus');
          assert.strictEqual(ok.textContent, action);
          assert.strictEqual(ok.className, risk ? 'risk' : '', name + ': highlighted only when risky');
          assert(f.els['ask-title'].textContent && f.els['ask-text'].textContent && f.els['ask-field'].hidden);
          if (no === 'cancel') await press(f, 'ask-cancel'); else { d.close(); await flush(); }
          await q; await flush();
          assert(!d.open && f.posts().length === 0, name + ' ' + no + ': no request');
        }
        d.shown = 0;
        const q = trigger(); trigger(); await flush();
        assert.strictEqual(d.shown, 1, name + ': a second trigger does not reopen');
        ok.listeners.click({detail: 1}); ok.listeners.click({detail: 2}); await q; await flush();
        assert.strictEqual(f.posts().length, 1, name + ': one request');
        assert.strictEqual(bodyOf(f.posts()[0]), want, name + ': same data');
      }
      {
        /* Restart of another device of the group; the 10 s reading keeps the row the question is about */
        const f = await fixture(admin, Object.assign({intervals: []}, grpOpts)), d = dialog(f), tb = f.els['grp-peers'];
        await flush();
        const b = card(f, 0).btns.restart;
        b.listeners.click(); await flush();
        assert(d.open && f.els['ask-ok'].textContent === 'Restart device' && /kitchen/.test(f.els['ask-title'].textContent));
        const row = tb.children[0];
        f.timers.forEach(fn => fn()); await flush();
        assert(tb.children[0] === row && card(f, 0).btns.restart === b && d.open, 'the group reading leaves the card and the dialog');
        await press(f, 'ask-ok'); await flush();
        assert(f.posts().length === 1 && f.posts()[0].options.body.get('COMMAND') === 'restart' && b.focused, 'one command, focus back');
      }
      {
        /* guest preset on the network this page is open through: nothing changes until the answer */
        const st = Object.assign({}, fbase, {networks: [fbase.networks[0], Object.assign({}, fbase.networks[1], {enabled: 1, type: 'nat', address: '10.0.7.1/24', reach: 'device'})]});
        const f = await fixture(st, {hostname: '10.0.7.1'}), d = dialog(f), g = f.els['net2-guest'];
        g.listeners.click(); await flush();
        assert(d.open && f.els['ask-cancel'].focused && f.els['ask-ok'].textContent === 'Make it a guest network' && f.els['net2-reach-device'].checked);
        await press(f, 'ask-cancel');
        assert(f.els['net2-reach-device'].checked && g.focused, 'cancelled: unchanged, focus back on the button');
        g.listeners.click(); await flush(); await press(f, 'ask-ok');
        assert(!f.els['net2-reach-device'].checked && f.els['net2-isolate'].checked, 'confirmed: applied');
      }
      /* what is sent is what was read before the question */
      let [f, trigger] = await saves[3][3](), d = dialog(f), q = trigger(); await flush();
      assert(f.els['ask-title'].textContent.includes('192.168.12.1'));
      f.els['rescue-addr'].value = '192.168.99.1/24';
      await press(f, 'ask-ok'); await q; await flush();
      assert.strictEqual(f.posts()[0].options.body.get('ADDRESS'), '192.168.12.1/24');
      /* Enter held since the button that opened the dialog does not answer it */
      [f, trigger] = await saves[1][3](); d = dialog(f); q = trigger(); await flush();
      let stopped = 0;
      d.listeners.keydown({key: 'Enter', repeat: true, target: f.els['ask-ok'], preventDefault() { stopped++; }});
      d.listeners.keydown({key: 'Enter', repeat: false, target: f.els['ask-ok'], preventDefault() { stopped++; }});
      assert(stopped === 1 && d.open && !f.posts().length, 'repeated Enter swallowed, a fresh one left to the button');
      await press(f, 'ask-cancel'); await q;
    }
    {
      /* name and fixed address: one field in the same dialog, the error shown there */
      const c = {mac: 'aa:bb:cc:dd:ee:01', name: 'learned-tv', ip: '10.0.1.5', network: 1, ssid: 'home', rssi: -50, rate: 866, rx_rate: 600, connected: 100, tx: 1000, rx: 2000, idle: 0};
      const f = await fixture(Object.assign({}, fbase, {networks: [{id: 1, enabled: 1, ssid: 'Home'}], devices: [], addr_nets: [{n: 1, subnet: '10.0.1.0/24'}], devices_max: DEVICES_MAX}),
        {json: {'/clients.html': () => ({clients: [c]})}, intervals: []});
      const periodic = async () => { f.timers.forEach(fn => fn()); await flush(); };
      await f.els['refresh-now'].listeners.click(); await tick();
      const d = dialog(f), input = f.els['ask-input'], err = f.els['ask-err'];
      f.ctx.window.prompt = () => assert.fail('the dialog, not prompt()');
      const row = () => f.els['cl-list'].children[0];
      const button = label => { const td = row().children[row().children.length - 1]; return td.children[0].children.find(x => x.textContent === label); };
      const open = async label => { input.focused = false; button(label).listeners.click(); await flush(); assert(d.open && input.focused && !f.els['ask-field'].hidden, label + ': the field has the focus'); };
      const enter = async () => { d.listeners.keydown({key: 'Enter', target: input, preventDefault() {}}); await flush(); };
      await open('Name');
      assert(input.value === 'learned-tv' && f.els['ask-ok'].textContent === 'Save name' && f.els['ask-label'].textContent === 'Name');
      input.value = 'a;b'; await press(f, 'ask-ok');
      assert(d.open && !err.hidden && /16 bytes/.test(err.textContent) && !f.posts().length, 'bad name: the dialog stays with the error');
      assert(input.attrs['aria-invalid'] === 'true' && input.attrs['aria-describedby'] === 'ask-text ask-err');
      input.listeners.input();
      assert(err.hidden && input.attrs['aria-describedby'] === 'ask-text' && input.attrs['aria-invalid'] === 'false', 'typing clears the error');
      input.value = ' Kitchen TV '; await enter(); await enter();
      assert(!d.open && f.posts().length === 1 && f.posts()[0].options.body.get('NAME') === 'Kitchen TV', 'Enter saves, once');
      const n = f.posts().length;
      await open('Fix IP'); assert.strictEqual(input.value, '10.0.1.5');
      input.value = '172.16.0.5'; await enter();
      assert(d.open && /main router/.test(err.textContent) && f.posts().length === n);
      d.close(); await flush();
      assert(!d.open && f.posts().length === n, 'Esc: nothing sent');
      await open('Fix IP'); assert(err.hidden, 'the error does not come back');
      /* a periodic reading keeps the row the dialog was opened from, so the focus can return to it */
      const from = button('Fix IP'), list = f.els['cl-list'];
      list.contains = n => { const has = e => e === n || (e.children || []).some(has); return has(list); };
      c.ip = '10.0.1.6'; f.els['tab-status'].hidden = false; await periodic();
      assert(button('Fix IP') === from && d.open && input.value === '10.0.1.5', 'list and dialog unchanged');
      from.focused = false; await press(f, 'ask-cancel');
      assert(from.focused, 'focus back on the button');
      /* without <dialog>: prompt(), and the error in the card's message */
      delete d.showModal; f.ctx.window.prompt = () => 'a;b';
      button('Name').listeners.click(); await flush();
      assert(f.posts().length === n && f.els['cl-msg'].className.includes('bad') && /16 bytes/.test(f.els['cl-msg'].textContent));
    }
    console.log('PASS: one dialog for confirmations and texts (saves, install, names, addresses); undo of Block and Allow');
  }
  {
    /* traceroute times: the firmware counts 10 ms ticks, so 0 is shown as under 10 ms */
    const src = /function rttText\(ms\) \{[\s\S]*?\n\}\n/.exec(allCode.replace(/\r\n/g, '\n'))[0];
    const rttText = vm.runInNewContext(src + 'rttText', {});
    assert.strictEqual(rttText(0), '<10 ms');
    assert.strictEqual(rttText(10), '10 ms');
    assert.strictEqual(rttText(230), '230 ms');
    assert(allCode.includes("rttText(+f[2])"), 'traceroute rows use rttText');
  }
  console.log('PASS: ping and traceroute times below the 10 ms timer step shown as <10 ms');
  console.log('PASS: Devices list (render, edit, add, remove, validation, ACTION=devices body), who may connect, Status buttons');

  /* the page's JavaScript is ES5: no async/await, arrow functions, let/const or template literals (and each file under the page limit) */
  for (const name of ['index.js', 'firewall.js', 'group.js', 'network.js', 'vpn.js', 'system.js', 'maint.js', 'qr.js']) {
    const src = fs.readFileSync(require('path').join(require('path').dirname(process.argv[2]), name), 'utf8');
    assert(!/\basync\b/.test(src) && !/\bawait\b/.test(src), name + ': no async/await');
    assert(!/=>/.test(src), name + ': no arrow functions');
    assert(!/(^|[;{}(]\s*)(let|const)\s+[\w$[{]/m.test(src), name + ': no let/const');
    assert(!/`/.test(src), name + ': no template literals');
    assert(Buffer.byteLength(src) < 196608, name + ': under LVWR_ZWEB_PAGE_MAX');
  }
  console.log('PASS: the page JavaScript is ES5 (no async/await, =>, let, const, template literals)');

  /* ---- usability and efficiency fixes of the page (3.5.17) ---- */
  /* AbortSignal.timeout missing (older browsers): the page still reads the settings */
  f = await fixture(fbase, {noTimeout: true});
  assert.strictEqual(f.els['net1-ssid'].value, 'Extender-A03E9C1D0E54', 'settings read without AbortSignal.timeout');
  assert(f.calls[0].options.signal && f.calls[0].options.signal.aborted, 'polyfill signal (the fake timer fired)');

  /* an HTTP error page is not a message: "HTTP <status>"; the device's own ERROR text is kept */
  f = await fixture(base, {status: 413, reply: '<html>Request Entity Too Large</html>'});
  await f.els['telnet-save'].listeners.click();
  assert.strictEqual(f.els['telnet-msg'].textContent, 'HTTP 413'); assert(f.els['telnet-msg'].className.includes('bad'));
  f = await fixture(base, {status: 500, reply: 'ERROR: boom'});
  await f.els['telnet-save'].listeners.click(); assert.strictEqual(f.els['telnet-msg'].textContent, 'boom');

  /* saves that restart the device: after a network failure the uptime says whether it restarted */
  const upSeq = list => { let i = 0; return () => { const v = list[Math.min(i++, list.length - 1)]; if (v === 'down') throw new TypeError('Failed to fetch'); return {uptime: v}; }; };
  const devCalls = g => g.calls.filter(c => c.url.startsWith('/device_state.html')).length;
  const netFail = () => new TypeError('Failed to fetch');
  const dev = seq => ({'/device_state.html': upSeq(seq)});
  const regionSave = async o => { const g = await fixture(base, o); g.els.region.value = 'US'; await g.els['region-save'].listeners.click(); return g; };
  let during;
  f = await fixture(base, {json: dev([5000, 5002, 'down', 12]), postFail: () => { during = f.els['region-save'].disabled; return netFail(); }});
  f.els.region.value = 'US'; await f.els['region-save'].listeners.click();
  assert.strictEqual(during, true, 'Save disabled during the request');
  assert.strictEqual(f.loc.reloads, 1, 'network failure, uptime dropped: restart confirmed, page reloaded');
  assert(f.els['region-msg'].textContent.includes('restarted') && !f.els['region-save'].disabled);
  f = await regionSave({json: dev([5000]), postFail: netFail});
  assert(f.els['region-msg'].textContent.startsWith('Not confirmed') && f.els['region-msg'].className.includes('bad'), 'uptime unchanged: not confirmed');
  assert.strictEqual(f.loc.reloads, 0); assert(!f.els['region-save'].disabled);
  f = await regionSave({json: dev([5000, 'down']), postFail: netFail});
  assert(f.els['region-msg'].textContent.includes('not answering') && !f.els['region-msg'].className.includes('bad') && f.loc.reloads === 0);
  f = await regionSave({json: dev([5000, 'down', 7])});
  assert.strictEqual(f.loc.reloads, 1, 'answer OK, device away and back: reload');
  f = await regionSave({json: dev([5000])});
  assert(f.els['region-msg'].textContent.includes('restarting') && f.els['region-msg'].textContent.includes('reload this page') && !f.els['region-msg'].className.includes('bad') && f.loc.reloads === 0);
  f = await regionSave({json: dev([5000]), reply: 'ERROR: nope'});
  assert.strictEqual(f.els['region-msg'].textContent, 'nope'); assert(f.els['region-msg'].className.includes('bad')); assert.strictEqual(devCalls(f), 1, 'no waiting after a refusal'); assert.strictEqual(f.loc.reloads, 0);
  f = await fixture(base, {json: dev([5000, 'down', 12]), postFail: netFail});
  await f.els.reboot.listeners.click(); assert.strictEqual(f.loc.reloads, 1);
  f = await fixture(base, {json: dev([5000, 'down', 12])});
  await f.els.factory.listeners.click();
  assert(f.els['system-msg'].textContent.includes('Extender-') && f.loc.reloads === 0, 'factory defaults: new network, no reload');
  /* the address changes (network 1): the new address is shown, the page is not reloaded */
  f = await fixture(fbase, {json: dev([5000, 'down', 7])});
  f.els['net1-address'].value = '10.0.5.1/24'; await submit(f);
  assert(f.els['setup-msg'].textContent.includes('http://10.0.5.1/') && f.loc.reloads === 0 && devCalls(f) === 1);
  f = await fixture(fbase, {json: dev([5000, 'down', 7])}); await submit(f); assert.strictEqual(f.loc.reloads, 1, 'same address: reload');
  /* a group controller holds the restart back for its members: said on the page, and a lost answer is not taken for "not restarted" */
  const held = () => { let i = 0; return {'/device_state.html': () => { const k = i++; if (k === 0) return {uptime: 5000}; if (k <= 14) return {uptime: 5000 + k, group_wait: 30 - k}; if (k === 15) throw new TypeError('Failed to fetch'); return {uptime: 7}; }}; };
  f = await fixture(fbase, {json: held(), postFail: netFail}); await submit(f); assert.strictEqual(f.loc.reloads, 1, 'waited for the members, then restarted');
  f = await fixture(Object.assign({}, fbase, {group_role: 'controller'}), {json: held()});
  f.els['net1-address'].value = '10.0.5.1/24'; await submit(f);
  assert(f.els['setup-msg'].textContent.includes('Waiting for the group members') && f.els['setup-msg'].textContent.includes('(up to 29 s)') && f.els['setup-msg'].textContent.includes('http://10.0.5.1/'), f.els['setup-msg'].textContent);
  f = await fixture(fbase, {json: dev([5000]), postFail: netFail});
  f.els['net1-security'].value = 'wpa2'; f.els['setup-form'].listeners.change(); f.els['net1-password'].value = '12345678';
  await submit(f);
  assert(f.els['setup-msg'].textContent.startsWith('Not confirmed') && f.els['net1-password'].value === '12345678', 'not saved: the password stays in the field');
  f = await fixture(base, {json: dev([5000]), postFail: netFail});
  f.els['wg-address'].value = '10.8.0.30/24'; f.els['wg-peer'].value = 'YrZ7dX/8XFcP54QatyBWLDXipzhGnLWtvf1iPwG9bCA='; f.els['wg-endpoint'].value = 'br.example';
  f.els['wg-enabled'].checked = false; await f.els['wg-form'].listeners.submit({preventDefault() {}});
  assert(f.els['wg-msg'].textContent.startsWith('Not confirmed'), 'WireGuard save uses the same helper');

  /* firmware: Check never takes a network failure for success; the buttons are locked; Install is confirmed by the uptime */
  const fbase1 = Object.assign({}, base, {admin_password_set: 1}), fwFile = g => { g.els['fw-file'].files = [{name: 'x.img', size: 900000}]; };
  let seen;
  f = await fixture(fbase1, {postFail: () => { seen = ['fw-check', 'fw-test', 'fw-install'].map(id => f.els[id].disabled); return netFail(); }}); fwFile(f);
  await f.els['fw-check'].listeners.click();
  assert(f.els['fw-msg'].className.includes('bad') && !f.els['fw-msg'].textContent.includes('valid for'), 'Check: network failure is not a success');
  assert.deepStrictEqual(seen, [true, true, true]); assert(['fw-check', 'fw-test', 'fw-install'].every(id => !f.els[id].disabled));
  f = await fixture(fbase1); fwFile(f); await f.els['fw-check'].listeners.click(); assert(f.els['fw-msg'].textContent.includes('valid for this device'));
  f = await fixture(fbase1, {postFail: netFail, json: dev([5000])}); fwFile(f); await f.els['fw-install'].listeners.click();
  assert(f.els['fw-msg'].textContent.startsWith('Not confirmed') && f.els['fw-msg'].textContent.includes('nothing was installed') && f.loc.reloads === 0, 'Install: upload never arrived');
  f = await fixture(fbase1, {postFail: netFail, json: dev([5000, 'down', 9])}); fwFile(f); await f.els['fw-install'].listeners.click();
  assert.strictEqual(f.loc.reloads, 1, 'Install: the device restarted');
  f = await fixture(Object.assign({}, fbase1, {firmware: {state: 'installed'}}), {json: dev([5000, 'down', 9])}); fwFile(f); await f.els['fw-install'].listeners.click();
  assert.strictEqual(f.loc.reloads, 1, 'Install answered OK, then restarted');
  f = await fixture(fbase1, {postFail: netFail, json: dev([5000])}); fwFile(f); await f.els['fw-test'].listeners.click();
  assert(f.els['fw-msg'].textContent.includes('did not reach the device') && f.els['fw-msg'].className.includes('bad'));

  /* rates: not credible after "Reset counters" or a device restart ("–", not GB/s) */
  {
    const d = {uptime: 100, interfaces: [{name: 'eth0', up: 1, rx: 1000, tx: 2000}]}, wait = ms => new Promise(r => setTimeout(r, ms));
    f = await fixture(fbase, {json: {'/device_state.html': () => JSON.parse(JSON.stringify(d))}});
    const refreshNow = async () => { await f.els['refresh-now'].listeners.click(); await tick(); };
    const rates = () => f.els['dev-ifs'].children.map(tr => [tr.children[1].textContent, tr.children[2].textContent]);
    await refreshNow(); assert.deepStrictEqual(rates(), [['–', '–']], 'first reading: no rate');
    await wait(30); d.interfaces[0].rx = 1100; d.interfaces[0].tx = 2100; await refreshNow();
    assert(/\/s$/.test(rates()[0][0]) && /\/s$/.test(rates()[0][1]), 'normal reading: a rate');
    await wait(30); d.interfaces[0].rx = 5; d.interfaces[0].tx = 5; await refreshNow();
    assert.deepStrictEqual(rates(), [['–', '–']], 'counters restarted (device restart): no rate');
    await wait(30); d.interfaces[0].rx = 500; d.interfaces[0].tx = 600; await refreshNow(); assert(/\/s$/.test(rates()[0][0]));
    d.interfaces[0].rx = 3; d.interfaces[0].tx = 4;
    await f.els['counters-reset'].listeners.click(); await tick();
    assert.deepStrictEqual(rates(), [['–', '–']], 'after Reset counters: no rate');
  }

  /* the rescue address next to the device's own; empty when a NAT network has its range */
  {
    const d = {uptime: 100, interfaces: [], ip: '10.1.1.37', netmask: '255.255.255.0', ip_source: 'dhcp', rescue_ip: '192.168.11.1'};
    f = await fixture(fbase, {json: {'/device_state.html': () => JSON.parse(JSON.stringify(d))}});
    const line = async () => { await f.els['refresh-now'].listeners.click(); await tick(); return f.els['dev-ip'].textContent; };
    assert((await line()).endsWith('; also reachable at 192.168.11.1'));
    d.rescue_ip = '';
    assert((await line()).endsWith('from the main router (DHCP)'), 'no rescue address: not shown');
    /* Network tab: the address in use, not the saved one; the saved one only until the device state is known */
    const shown = [{textContent: ''}, {textContent: ''}], qsa = f.doc.querySelectorAll;
    f.doc.querySelectorAll = s => s === '.rescue-now' ? shown : qsa(s);
    const now = async v => { d.rescue_ip = v; await line(); assert.strictEqual(shown[0].textContent, shown[1].textContent); return shown[0].textContent; };
    assert.strictEqual(await now('192.168.21.1'), '192.168.21.1');
    assert.strictEqual(await now(''), 'not in use');
    assert.strictEqual(await now(undefined), '192.168.11.1', 'not told by the device: the saved or default one');
    f.doc.querySelectorAll = qsa;
  }

  /* radio recoveries: one line in the Device card, only when the device sends them */
  {
    const d = {uptime: 100, interfaces: []};
    f = await fixture(fbase, {json: {'/device_state.html': () => JSON.parse(JSON.stringify(d))}});
    const line = async () => { await f.els['refresh-now'].listeners.click(); await tick(); return f.els['dev-radio'].hidden ? null : f.els['dev-radio'].textContent; };
    assert.strictEqual(await line(), null, 'nothing to report: hidden');
    d.radio = {bcn: [0, 3, 0, 1, 0, 0, 0, 0], pse: 0, pse_fail: 0, dma: 0, dma_fail: 0};
    assert.strictEqual(await line(), 'Wi-Fi radio recoveries since start: beacon queue flushes Network 2 \u00d73, Network 4 \u00d71');
    d.interfaces = [{name: 'ra1', net: 2, ssid: 'guest', up: 1, rx: 1, tx: 1}, {name: 'ra3', net: 4, ssid: 'guest', up: 1, rx: 1, tx: 1}];
    assert.strictEqual(await line(), 'Wi-Fi radio recoveries since start: beacon queue flushes guest (network 2) \u00d73, guest (network 4) \u00d71');
    d.interfaces = [];
    d.radio = {bcn: [0, 0, 0, 0, 0, 0, 0, 0], pse: 2, pse_fail: 1, dma: 0, dma_fail: 1};
    assert.strictEqual(await line(), 'Wi-Fi radio recoveries since start: engine resets 2 (1 failed) \u00b7 DMA resets 0 (1 failed)');
    delete d.radio;
    assert.strictEqual(await line(), null);
    const s = await fixture(Object.assign({}, fbase, {last_restart: 'sockets'}));
    assert.strictEqual(s.els['st-lastrestart'].textContent, 'No free network socket for too long');
  }

  /* interfaces: one name, the same in the table and in the history; network, type and state in
   * the tooltip */
  {
    const net = (name, n, ssid, nat, off) => ({name, label: 'Wi-Fi access point', up: off ? 0 : 1, rx: 1000, tx: 2000, net: n, nat, off, ssid});
    const d = {uptime: 100, interfaces: [{name: 'eth0', up: 0, rx: 1, tx: 1}, net('ra0', 1, 'home', 0, 0), net('ra1', 2, 'gu<est', 1, 0), net('ra2', 3, 'iot', 0, 1),
      {name: 'apcli0', up: 1, rx: 1, tx: 1}]}, wait = ms => new Promise(r => setTimeout(r, ms));
    f = await fixture(fbase, {json: {'/device_state.html': () => JSON.parse(JSON.stringify(d))}});
    const refreshNow = async () => { await f.els['refresh-now'].listeners.click(); await tick(); };
    const names = () => f.els['dev-ifs'].children.map(tr => [tr.children[0].children[0].textContent, tr.children[0].title]);
    f.els['th-if-box'].open = true;
    await refreshNow();
    assert.deepStrictEqual(names(), [['Ethernet (down)', 'Ethernet (down)'], ['home', 'home \u00b7 network 1 \u00b7 bridge'], ['gu<est', 'gu<est \u00b7 network 2 \u00b7 NAT'],
      ['iot', 'iot \u00b7 network 3 \u00b7 bridge \u00b7 switched off'], ['Uplink', 'Uplink']]);
    assert(f.els['dev-ifs'].children.every(tr => tr.children.length === 5 && tr.children[0].scope === 'row'), 'the name is the row header');
    /* a network switched off: greyed row with an "off" badge, the others unchanged */
    const offRows = () => f.els['dev-ifs'].children.map(tr => [tr.className || '', tr.children[0].children.slice(1).map(c => c.className + ':' + c.textContent).join()]);
    assert.deepStrictEqual(offRows(), [['', ''], ['', ''], ['', ''], ['if-off', 'fwr-badge:off'], ['', '']]);
    await wait(30); await refreshNow();
    const chips = () => f.els['th-if-items'].children.slice(1).map(b => [b.children[1].textContent, b.title]);
    assert.deepStrictEqual(chips(), [['Uplink', undefined], ['home', 'network 1 \u00b7 bridge'], ['gu<est', 'network 2 \u00b7 NAT'], ['iot', 'network 3 \u00b7 bridge \u00b7 switched off'], ['Ethernet', undefined]]);
    /* a network removed from the settings leaves the table */
    d.interfaces.splice(2, 1); await wait(30); await refreshNow();
    assert.deepStrictEqual(names().map(x => x[0]), ['Ethernet (down)', 'home', 'iot', 'Uplink']);
    /* SSID: inserted as text (no markup); empty or absent: "Network N"; N is the network number, not the row */
    d.interfaces = [net('ra4', 5, '<img src=x onerror=a()>&amp;', 0, 0), net('ra5', 6, '', 0, 0), net('ra6', 7, undefined, 1, 0)];
    await wait(30); await refreshNow();
    assert.deepStrictEqual(names().map(x => x[0]), ['<img src=x onerror=a()>&amp;', 'Network 6', 'Network 7']);
    assert.strictEqual(f.els['dev-ifs'].children[0].children[0].children[0].children.length, 0);
    /* the same SSID twice, or one that reads as another interface: the network number tells them apart */
    d.interfaces = [net('ra0', 1, 'home', 0, 0), net('ra1', 2, 'home', 0, 0), net('ra2', 3, 'Uplink', 0, 0), net('ra3', 4, 'Ethernet', 0, 0),
      net('ra4', 5, 'Network 6', 0, 0), net('ra5', 6, '', 0, 0), {name: 'apcli0', up: 1, rx: 1, tx: 1}];
    const want = ['home (network 1)', 'home (network 2)', 'Uplink (network 3)', 'Ethernet (network 4)', 'Network 6 (network 5)', 'Network 6', 'Uplink'];
    /* the fake page has no SVG: with the box open a drawing stops the reading after its chips, so
     * sample with it closed and open it for the last reading */
    f.els['th-if-box'].open = false;
    await wait(30); await refreshNow(); await wait(30); await refreshNow();
    assert.deepStrictEqual(names().map(x => x[0]), want);
    f.els['th-if-box'].open = true;
    await wait(30); await refreshNow();
    const shown = chips().map(c => c[0]);
    want.forEach(n => assert(shown.includes(n), 'in the history: ' + n));
  }

  /* client table: the periodic refresh waits while the pointer is over it or the focus or a selection is
   * in it (the sampling goes on), and the rows are shown on leaving; a load asked by the user draws at once */
  {
    const c1 = {mac: 'aa:bb:cc:dd:ee:01', name: 'TV', ip: '10.0.1.5', network: 1, ssid: 'home', rssi: -50, rate: 866, rx_rate: 600, connected: 100, tx: 1000, rx: 2000, idle: 0};
    const c2 = Object.assign({}, c1, {mac: 'aa:bb:cc:dd:ee:02', name: 'PC'});
    const cl = {clients: [c1]}, intervals = [];
    let sel = {rangeCount: 0};
    f = await fixture(fbase, {json: {'/clients.html': () => cl}, getSelection: () => sel, intervals});
    const periodic = async () => { intervals.filter(x => /clLoad/.test(String(x))).forEach(x => x()); await tick(); };
    const rows = () => f.els['cl-list'].children.slice(), on = (name, e) => f.els['cl-list'].listeners[name](e || {});
    const button = () => rows()[0].children[rows()[0].children.length - 1].children[0].children[0];
    const kept = (first, why) => assert(rows().length === 1 && rows()[0] === first, why);
    /* one client drawn, a second one waiting for the next refresh */
    const reset = async () => { cl.clients = [c1]; await periodic(); assert.strictEqual(rows().length, 1); cl.clients = [c1, c2]; return rows()[0]; };

    let first = await reset();
    on('pointerenter', {pointerType: 'mouse'}); await periodic(); kept(first, 'pointer over the table: rows kept');
    assert.strictEqual(f.els['h-clients'].textContent, 'Wi-Fi clients (2)', 'the rest of the page is still updated');
    on('pointerleave', {pointerType: 'mouse'}); assert.strictEqual(rows().length, 2, 'pointer gone: drawn at once');

    first = await reset();
    f.doc.activeElement = button(); await periodic(); kept(first, 'focus inside: rows kept');
    on('focusout'); kept(first, 'focus moved within the table: rows kept');
    f.doc.activeElement = null; on('focusout'); assert.strictEqual(rows().length, 2, 'focus gone: drawn at once');

    first = await reset();
    on('pointerenter', {pointerType: 'mouse'}); f.doc.activeElement = button(); await periodic();
    on('pointerleave'); kept(first, 'pointer gone, focus still inside: rows kept');
    f.doc.activeElement = null; on('focusout'); assert.strictEqual(rows().length, 2);

    first = await reset();
    sel = {rangeCount: 1, isCollapsed: false, anchorNode: first.children[0]};
    await periodic(); kept(first, 'selection inside: rows kept');
    sel = {rangeCount: 1, isCollapsed: true, anchorNode: first.children[0]};
    await periodic(); assert(rows().length === 2 && rows()[0] !== first, 'nothing in use: rebuilt');

    /* Refresh now and a client action, with the pointer over the table and the focus on a button */
    first = await reset();
    on('pointerenter', {pointerType: 'mouse'}); f.doc.activeElement = button(); await periodic(); kept(first);
    await f.els['refresh-now'].listeners.click(); await tick(); assert.strictEqual(rows().length, 2, 'Refresh now: at once');
    cl.clients = [c1]; first = rows()[0];
    button().listeners.click(); await tick(); await tick();
    assert(rows().length === 1 && rows()[0] !== first, 'client action: at once');
    f.doc.activeElement = null; on('pointerleave'); assert.strictEqual(rows().length, 1, 'the older rows put off are not shown again');

    /* a touch leaves no hover behind */
    first = await reset();
    on('pointerenter', {pointerType: 'touch'}); await periodic(); assert.strictEqual(rows().length, 2, 'touch: not blocked');
  }

  /* the forms of the two lists are closed until their button, like "Add a device": open, Cancel, Escape, Add, error, Save */
  for (const t of [
    {k: 'pf', pane: 'h-pfwd', open: 'Add a rule', head: 'New rule', what: 'rule', first: 'pf-name', url: '/port_fwd_apply.html', key: 'RULES',
      fill: {'pf-name': 'Cam', 'pf-proto': 'udp', 'pf-ext': '9000', 'pf-ip': '10.0.1.9', 'pf-int': '90'}, checks: ['pf-wg', 'pf-nets'], bad: ['pf-ip', '10.0.1.300'], empty: {'pf-proto': 'tcp'},
      inside: ['pf-ip-hint', 'pf-from-hint'], sent: '1;NAS;tcp;8080;10.0.2.50;80\n1;Cam;udp;9000;10.0.1.9;90;wg,nets'},
    {k: 'rt', pane: 'h-routes', open: 'Add a route', head: 'New route', what: 'route', first: 'rt-dest', url: '/routes_apply.html', key: 'ROUTES',
      fill: {'rt-dest': '10.7.0.0/16', 'rt-gw': '10.0.1.254'}, checks: [], bad: ['rt-gw', 'gw'], empty: {}, inside: ['rt-gw-hint'],
      sent: '1;10.9.0.0/16;192.168.1.2\n1;10.7.0.0/16;10.0.1.254'}]) {
    const id = s => t.k + '-' + s, ids = Object.keys(t.fill);
    assert(page.includes('id="' + id('open') + '" class="secondary" aria-expanded="false" aria-controls="' + id('form') + '">' + t.open + '</button><button type="button" id="' + id('save') + '">Save</button>'), t.k);
    assert(new RegExp('<div class="net-box add-form" id="' + id('form') + '"[^>]* hidden>').test(page) && page.includes('id="' + id('form-h') + '">' + t.head + '<'), 'closed in the page');
    const html = page.slice(page.indexOf('id="' + id('form') + '"'), page.indexOf('id="' + id('msg') + '"'));
    ids.concat(t.checks, t.inside, id('add'), id('cancel')).forEach(i => assert(html.includes('id="' + i + '"'), i));
    f = await fixture(fbase, {json}); const el = i => f.els[i], click = i => el(i).listeners.click();
    el(id('form')).hidden = true;	/* as in the page */
    f.toggle(t.pane); await tick();
    const fill = () => { ids.forEach(i => { el(i).value = t.fill[i]; }); t.checks.forEach(i => { el(i).checked = true; }); };
    const kept = () => ids.every(i => el(i).value === t.fill[i]) && t.checks.every(i => el(i).checked);
    const opened = () => { el(t.first).focused = false; click(id('open')); assert.deepStrictEqual([el(id('form')).hidden, el(id('open')).attrs['aria-expanded'], el(t.first).focused], [false, 'true', true]); };
    const closed = why => {
      assert.deepStrictEqual([el(id('form')).hidden, el(id('open')).attrs['aria-expanded'], el(id('open')).focused], [true, 'false', true], why); el(id('open')).focused = false;
      ids.forEach(i => assert.strictEqual(el(i).value, t.empty[i] || '', why + ' ' + i)); t.checks.forEach(i => assert(!el(i).checked, why + ' ' + i));
    };
    const key = k => { let stopped = false; el(id('form')).listeners.keydown({key: k, preventDefault() { stopped = true; }}); return stopped; };
    const lines = () => el(id('list')).children.length, text = () => el(id('msg')).textContent;
    opened(); click(id('open')); closed('the button closes an empty form');
    opened(); fill(); assert(!key('a') && kept()); assert(key('Escape')); closed('Escape');
    /* an error leaves the form open with its values; Cancel takes both away */
    opened(); fill(); el(t.bad[0]).value = t.bad[1]; click(id('add'));
    assert(!el(id('form')).hidden && el(id('msg')).className.includes('bad') && lines() === 1); assert.strictEqual(el(t.bad[0]).value, t.bad[1]); assert.strictEqual(el(t.first).value, t.fill[t.first]);
    click(id('cancel')); closed('Cancel'); assert.strictEqual(text(), ''); assert.strictEqual(lines(), 1);
    /* the button pressed again is Cancel, with something typed too */
    opened(); fill(); click(id('open')); closed('the button is Cancel'); assert.strictEqual(lines(), 1); assert.strictEqual(f.posts().length, 0);
    /* Save with something typed: said, nothing sent, nothing lost */
    opened(); fill();
    for (const b of ['save']) {
      el(id('add')).focused = false; await click(id(b));
      assert.strictEqual(f.posts().length, 0, b); assert(kept() && !el(id('form')).hidden && el(id('add')).focused, b);
      assert(el(id('msg')).className.includes('bad') && text() === 'The new ' + t.what + ' is not in the list yet: press Add to include it or Cancel to discard it.', b);
    }
    click(id('add')); closed('Add'); assert.strictEqual(lines(), 2); assert.strictEqual(text(), 'Added to the list: press Save to apply.');
    opened(); click(id('cancel')); assert(text().includes('press Save'), 'Cancel keeps the reminder');
    /* each choice alone counts as typed; an empty open form does not stop Save */
    for (const i of t.checks) { opened(); el(i).checked = true; await click(id('save')); assert.strictEqual(f.posts().length, 0, i); click(id('cancel')); }
    opened(); await click(id('save'));
    assert.strictEqual(f.posts()[0].url, t.url); assert.strictEqual(f.posts()[0].options.body.get(t.key), t.sent);
  }

  /* port forwarding and routes: reopening a card does not drop changes not saved yet */
  {
    const pfGets = () => f.calls.filter(c => c.url.startsWith('/port_fwd.html') && c.options.method !== 'POST').length;
    const rtGets = () => f.calls.filter(c => c.url.startsWith('/routes.html') && c.options.method !== 'POST').length;
    f = await fixture(fbase, {json});
    f.toggle('h-pfwd'); await tick(); assert.strictEqual(pfGets(), 1);
    f.els['pf-proto'].value = 'tcp'; f.els['pf-ext'].value = '9000'; f.els['pf-ip'].value = '10.0.1.9'; f.els['pf-add'].listeners.click();
    assert.strictEqual(f.els['pf-list'].children.length, 2);
    f.toggle('h-pfwd'); f.toggle('h-pfwd'); await tick();
    assert.strictEqual(pfGets(), 1, 'reopened with unsaved rules: not read again'); assert.strictEqual(f.els['pf-list'].children.length, 2);
    await f.els['pf-save'].listeners.click(); assert.strictEqual(pfGets(), 2, 'saved: read back');
    f.toggle('h-pfwd'); f.toggle('h-pfwd'); await tick(); assert.strictEqual(pfGets(), 3, 'nothing unsaved: read again');
    f.toggle('h-routes'); await tick(); assert.strictEqual(rtGets(), 1);
    f.els['rt-dest'].value = '10.7.0.0/16'; f.els['rt-gw'].value = '10.0.1.254'; f.els['rt-add'].listeners.click();
    assert.strictEqual(f.els['rt-list'].children.length, 2);
    f.toggle('h-routes'); f.toggle('h-routes'); await tick();
    assert.strictEqual(rtGets(), 1); assert.strictEqual(f.els['rt-list'].children.length, 2);
    await f.els['rt-save'].listeners.click(); assert.strictEqual(rtGets(), 2);
  }

  /* copying the WireGuard key where navigator.clipboard does not exist (plain http) */
  f = await fixture(withWg({})); await f.els['wg-copy'].listeners.click();
  assert.deepStrictEqual(f.copied, ['copy']); assert(f.els['wg-msg'].textContent.includes('copied') && f.els['wg-msg'].className.includes('good'));
  f = await fixture(withWg({}), {copyOk: false}); await f.els['wg-copy'].listeners.click();
  assert(f.els['wg-msg'].textContent.includes('Copy failed') && f.els['wg-msg'].className.includes('bad'));
  let clip = null;
  f = await fixture(withWg({}), {navigator: {clipboard: {async writeText(v) { clip = v; }}}}); await f.els['wg-copy'].listeners.click();
  assert.strictEqual(clip, 'cfMO='); assert.strictEqual(f.copied.length, 0, 'the clipboard API is used when there is one');

  /* channel menu by Wi-Fi region; Radio sends the saved channel, not one changed in the Internet card */
  assert.strictEqual((await fixture(Object.assign({}, fbase, {country_region: 0, country_code: 'US'}))).els.channel.children.length, 11);
  assert.strictEqual((await fixture(Object.assign({}, fbase, {country_region: 0, country_code: 'CA'}))).els.channel.children.length, 11);
  assert.strictEqual((await fixture(Object.assign({}, fbase, {country_region: 1, country_code: 'IT'}))).els.channel.children.length, 13);
  assert.strictEqual((await fixture(fbase)).els.channel.children.length, 13, 'no region saved: 1-13');
  assert.strictEqual((await fixture(Object.assign({}, fbase, {country_region: 0, country_code: 'US', channel: 13}))).els.channel.value, '6', 'saved channel outside the region');
  f = await fixture(Object.assign({}, fbase, {channel: 6})); f.els.channel.value = '11';
  await f.els['radio-save'].listeners.click();
  assert.strictEqual(f.posts()[0].options.body.get('CHANNEL'), '6', 'Radio: the saved channel');
  f = await fixture(Object.assign({}, fbase, {country_region: 0, country_code: 'US', channel: 13}));
  await f.els['radio-save'].listeners.click();
  assert(!f.posts()[0].options.body.has('CHANNEL'), 'Radio: a saved channel outside the region is not sent');

  /* choosing a scanned network on a channel the menu does not offer leaves the menu as it is */
  const sl = survey.split('\n'), row13 = [sl[0], sl[6].replace('6   ALMEIDA ', '13  Far13    '), sl[6]].join('\n');
  f = await fixture(Object.assign({}, fbase, {country_region: 0, country_code: 'US'}), {survey: row13});
  f.radios.cable.checked = false; f.radios.wifi.checked = true; f.els['setup-form'].listeners.change();
  await f.els.scan.listeners.click.call(f.els.scan);
  const rows13 = f.els['scan-table'].tBodies[0].children;
  f.els.channel.value = '3';
  rows13.find(r => r.children[0].textContent === 'Far13').listeners.click();
  assert.strictEqual(f.els['uplink'].value, 'Far13'); assert.strictEqual(f.els.channel.value, '3', 'channel 13 is not in the 1-11 menu: unchanged');
  rows13.find(r => r.children[0].textContent === 'ALMEIDA').listeners.click();
  assert.strictEqual(f.els.channel.value, '6', 'a channel of the menu is selected');

  /* a save that ends does not clear the restarting flag while another one is still waiting.
   * Seen through "Refresh now": devLoad asks the device only when the page is not restarting. */
  {
    let n = 0, release, gate = new Promise(r => { release = r; });
    const o = {fast: true, json: {'/device_state.html': () => (o.fast || ++n === 1) ? {uptime: 5000} : gate.then(() => ({uptime: 1}))}};
    f = await fixture(base, o); f.els.region.value = 'US';
    const tick = () => new Promise(r => setImmediate(r));
    const asks = async () => { const c = devCalls(f); f.els['refresh-now'].listeners.click(); await tick(); return devCalls(f) > c; };
    assert.strictEqual(await asks(), true, 'idle: the page asks the device');
    o.fast = false; n = 0;
    const first = f.els['region-save'].listeners.click();
    await tick();
    assert.strictEqual(await asks(), false, 'the first save waits for the restart');
    o.fast = true; o.reply = 'ERROR: nope';
    await f.els['radio-save'].listeners.click();
    assert.strictEqual(f.els['radio-msg'].textContent, 'nope');
    assert.strictEqual(await asks(), false, 'a refused save does not clear the flag of the first one');
    o.fast = false; release(); await first;
    o.fast = true;
    assert.strictEqual(f.loc.reloads, 1); assert.strictEqual(await asks(), true, 'the restart is over: the page asks again');
  }

  /* Group tab: banners on a member, role and passphrase (show, generate), what the controller
   * shares, the sync state and the devices heard */
  {
    const tick = () => new Promise(r => setImmediate(r));
    f = await fixture(Object.assign({}, base, {group_role: 'member', group_managed: 'wifi:1,3;fw', admin_password_set: 1}));
    assert(!f.els['grp-m-networks'].hidden && /Wi-Fi networks 1, 3 /.test(f.els['grp-m-networks'].textContent), 'member: managed networks named');
    assert(!f.els['grp-m-firewall'].hidden && f.els['grp-m-clients'].hidden && f.els['grp-m-devices'].hidden && f.els['grp-m-time'].hidden && f.els['grp-m-leds'].hidden && f.els['grp-m-admin'].hidden);
    assert(['restart', 'log', 'telnet', 'buttons'].every(k => f.els['grp-m-' + k].hidden));
    /* a save of a pane the group manages asks first; refused: nothing sent */
    f.ctx.window.confirm = () => false;
    f.els['telnet-mode'].value = 'off';
    await f.els['telnet-save'].listeners.click();
    assert(f.posts().length === 1, 'telnet is not managed here: saved without asking');
    f = await fixture(Object.assign({}, base, {group_role: 'member', group_managed: 'time;clients;maint', admin_password_set: 1}));
    assert(['time', 'leds', 'buttons', 'clients', 'devices', 'restart', 'log', 'telnet'].every(k => !f.els['grp-m-' + k].hidden), 'member: time, LEDs, buttons, devices and maintenance banners');
    assert(/devices \(names, fixed addresses, access\) and who may connect/.test(f.els['grp-m-devices'].textContent) && /speed limits/.test(f.els['grp-m-clients'].textContent) && !/minimum signal/.test(f.els['grp-m-clients'].textContent) && /minimum signal/.test(f.els['grp-m-rssi'].textContent));
    assert(/restarts a few minutes after/.test(f.els['grp-m-restart'].textContent));
    let guardQ = '';
    f.ctx.window.confirm = q => { guardQ = q; return false; };
    f.els['telnet-mode'].value = 'off';
    await f.els['telnet-save'].listeners.click();
    assert(!f.posts().length && /From the group: maintenance and logging\. The controller replaces/.test(guardQ), guardQ);
    assert.strictEqual(f.els['telnet-msg'].textContent, 'Not saved.');
    f.ctx.window.confirm = () => true;
    await f.els['telnet-save'].listeners.click();
    assert.strictEqual(f.posts().pop().options.body.get('ACTION'), 'telnet', 'confirmed: saved');
    f = await fixture(Object.assign({}, base, {group_role: 'controller', group_managed: ''}));
    assert(['networks', 'firewall', 'clients', 'devices', 'time', 'leds', 'buttons', 'admin', 'restart', 'log', 'telnet'].every(k => f.els['grp-m-' + k].hidden), 'no banners outside a member');
    /* a member: what the group manages is locked until "Edit anyway" */
    {
      const panes = ['networks', 'rssi', 'clients', 'devices', 'firewall', 'time', 'leds', 'buttons', 'admin', 'restart', 'log', 'telnet'];
      const locked = g => panes.filter(k => k !== 'networks' && k !== 'rssi' && g.els['grp-f-' + k].disabled);
      const net1Locks = ['guest', 'ssid', 'security', 'password', 'isolate'];
      const netLocks = g => {
        const one = net1Locks.filter(k => g.els['net1-lock-' + k].disabled).length;
        assert(!g.els['net1-body'].disabled && (one === 0 || one === net1Locks.length), 'network 1: the shared fields together, never the box');
        return [1, 2, 3].filter(n => n === 1 ? one : g.els['net' + n + '-lock-top'].disabled && g.els['net' + n + '-lock-bottom'].disabled);
      };
      panes.forEach(k => {
        const label = {networks: 'Edit networks anyway', rssi: 'Edit minimum signal anyway'}[k] || 'Edit anyway';
        assert(page.includes('id="grp-e-' + k + '" aria-describedby="grp-m-' + k + '" hidden>' + label + '</button>'), k);
        if (k !== 'networks' && k !== 'rssi') assert(page.includes('<fieldset class="lock" id="grp-f-' + k + '">'), k);
      });
      /* actions that are not settings stay outside the locks */
      const inLock = id => [...page.matchAll(/<fieldset class="lock"[\s\S]*?<\/fieldset>/g)].some(m => m[0].includes('id="' + id + '"'));
      ['reboot-save', 'uplink-wd-save', 'telnet-save', 'log-save', 'tz-save', 'acl-save', 'dv-save', 'climits-save'].forEach(id => assert(inLock(id), id));
      ['log-refresh', 'log-download', 'logging-save', 'mdns-save', 'region-save', 'apply', 'scan', 'diag-run'].forEach(id => assert(!inLock(id), id));
      const member = {group_role: 'member', group_managed: 'wifi:1,3;clients;fw;time;admin;maint', admin_password_set: 1};
      /* the settings as the device reports them, read again by the periodic refresh */
      let live = Object.assign({}, base, member);
      f = await fixture(live, {json: {'/wifi_state.html': () => live}});
      const reread = async managed => {
        live = Object.assign({}, live, managed === undefined ? {} : {group_managed: managed});
        await f.els['refresh-now'].listeners.click(); await tick(); await tick();
      };
      assert.deepStrictEqual(locked(f), panes.slice(2));
      assert.deepStrictEqual(netLocks(f), [1, 3], 'only the shared networks');
      assert(f.els['net1-on'].disabled && !f.els['net2-on'].disabled && f.els['net2-rssi-lock'].disabled);
      assert(!f.els['net1-head'].disabled, 'the box still opens');
      /* network 1: each shared field inside a lock, the address settings outside all of them */
      const inNet1 = id => net1Locks.some(k => f.els['net1-lock-' + k].contains(f.els[id]));
      ['net1-guest', 'net1-ssid', 'net1-security', 'net1-password', 'net1-isolate'].forEach(id => assert(inNet1(id), id));
      ['net1-type', 'net1-address', 'net1-dhcp', 'net1-inet', 'net1-reach'].forEach(id => assert(f.els[id] && !inNet1(id), id));
      assert(/and the address settings of network 1 stay/.test(f.els['grp-m-networks'].textContent));
      assert(panes.every(k => !f.els['grp-e-' + k].hidden));
      assert(!f.els['grp-m-rssi'].hidden);
      /* a new reading of the status keeps the locks */
      await reread();
      assert.deepStrictEqual([locked(f), netLocks(f)], [panes.slice(2), [1, 3]]);
      f.els['grp-e-devices'].listeners.click();
      assert(!f.els['grp-f-devices'].disabled && f.els['grp-e-devices'].hidden && !f.els['grp-m-devices'].hidden, 'unlocked, the banner stays');
      assert(f.els['dv-open'].focused && f.els['grp-f-clients'].disabled);
      f.els['grp-e-networks'].listeners.click();
      assert.deepStrictEqual(netLocks(f), []); assert(!f.els['net1-on'].disabled && f.els['net1-head'].focused);
      assert([1, 2, 3].every(n => !f.els['net' + n + '-rssi-lock'].disabled) && f.els['grp-f-clients'].disabled, 'the minimum signal opens with the networks, the speed limit does not');
      f.els['grp-e-clients'].listeners.click();
      assert(!f.els['net1-rssi-lock'].disabled && !f.els['grp-f-clients'].disabled && f.els['grp-e-rssi'].hidden);
      await reread();
      assert(!f.els['grp-f-devices'].disabled && netLocks(f).length === 0, 'unlocked for this visit');
      /* the save-time question stays */
      let asked = 0; f.ctx.window.confirm = () => { asked++; return false; };
      await f.els['dv-save'].listeners.click();
      assert(asked === 1 && !f.posts().length);
      /* the group manages something else: locked again */
      await reread('wifi:2;clients');
      assert.deepStrictEqual([locked(f), netLocks(f)], [['clients', 'devices'], [2]]);
      assert(!f.els['net1-on'].disabled && f.els['net2-on'].disabled);
      assert(f.els['net1-rssi-lock'].disabled && !/address settings of network 1/.test(f.els['grp-m-networks'].textContent));
      /* only the client settings: each note has its own button */
      await reread('clients');
      assert(f.els['net1-rssi-lock'].disabled && f.els['grp-e-networks'].hidden);
      f.els['grp-e-clients'].listeners.click();
      assert(f.els['net1-rssi-lock'].disabled && !f.els['grp-f-clients'].disabled, 'the speed limit button leaves the minimum signal locked');
      assert(!f.els['grp-e-rssi'].hidden);
      f.els['grp-e-rssi'].listeners.click();
      assert(!f.els['net1-rssi-lock'].disabled && f.els['net1-head'].focused && f.els['grp-e-rssi'].hidden);
      await reread('wifi:2;clients');
      /* out of the group, the controller: nothing locked */
      await reread('');
      assert.deepStrictEqual([locked(f), netLocks(f), f.els['net2-on'].disabled], [[], [], false]);
      assert(panes.every(k => f.els['grp-e-' + k].hidden));
      f = await fixture(Object.assign({}, base, {group_role: 'controller', group_managed: ''}));
      assert.deepStrictEqual([locked(f), netLocks(f)], [[], []]);
      assert(panes.every(k => f.els['grp-e-' + k].hidden));
    }
    const gs = {role: 'controller', key: true, port: 4388, state: 'controller', set: 'wifi:1;clients', managed: '', gen: 4, hash: 'aabbccdd', gap: 0, last: '',
      accept: 'wifi:1,2,3,4,5,6,7;clients;fw;time',
      peers: [{mac: '00:11:22:33:44:55', ip: '192.168.1.20', name: 'kitchen', fw: '3.6.7', role: 'member', uplink: 'wifi', gen: 4, hash: 'aabbccdd', age: 3, sync: true,
        state: 'in sync (partial)', accept: 'wifi:1;time', uptime: 93780, rssi: -61, rate: 144, clients: 3, channel: 6, cpu: 12, mem_kb: 2100, pending: ''},
      {mac: '00:11:22:33:44:66', ip: '192.168.1.21', name: 'pc', fw: 'pc', role: 'member', uplink: 'cable', gen: 4, hash: 'aabbccdd', age: 3, sync: true,
        state: 'in sync', accept: 'wifi:1', uptime: 5, cpu: 7, pending: ''}]};
    const o = {json: {'/group_state.html': gs}, hash: '#group'};
    /* read when the Group tab is shown, not before */
    f = await fixture(Object.assign({}, base, {admin_password_set: 1}), Object.assign({}, o, {hash: ''}));
    await tick(); await tick();
    assert(!f.calls.some(c => c.url.startsWith('/group_state.html')) && !f.scripts.length, 'not read (and group.js not loaded) outside the Group tab');
    f = await fixture(Object.assign({}, base, {admin_password_set: 1}), o);
    await tick(); await tick();
    assert(!f.els['tab-group'].hidden && f.els['tab-system'].hidden, '#group opens the Group tab');
    assert.deepStrictEqual(f.scripts, ['/group.js'], 'group.js loaded once, with the tab');
    assert.strictEqual(f.els['grp-role'].value, 'controller');
    assert(f.els['grp-c-wifi'].checked && f.els['grp-c-clients'].checked && !f.els['grp-c-fw'].checked);
    assert(f.els['grp-nets'].children[0].children[0].checked && !f.els['grp-nets'].children[2].children[0].checked);
    assert(/Shares Wi-Fi network 1, devices and client limits./.test(f.els['grp-state'].textContent), f.els['grp-state'].textContent);
    assert.strictEqual(f.els['grp-summary'].textContent, '3 devices, all in sync (some partially)');
    const row = card(f, 0);
    assert.deepStrictEqual([row.name, row.role, row.badge, row.uplink, row.clients, row.fw, row.up].map(e => e.textContent),
      ['kitchen', 'member', 'Partial', 'Wi-Fi -61 dBm, 144 Mbps', '3', '3.6.7', '1 d 2 h']);
    assert.deepStrictEqual([row.dd.ip, row.dd.channel, row.dd.cpu, row.dd.mem, row.dd.accept].map(e => e.textContent),
      ['192.168.1.20', '6', '12%', '2.1 MB', 'Wi-Fi network 1, time, LEDs and buttons']);
    assert.strictEqual(card(f, 1).dd.mem.textContent, '–', 'a peer without a memory value: no "undefined KB"');
    assert.strictEqual(row.name.title, '00:11:22:33:44:55');
    assert(/good/.test(row.badge.className));
    /* actions: open the member's page; on the controller Identify, Sync, Restart */
    assert(row.open.href === 'http://192.168.1.20/' && row.open.textContent === 'Open' && row.open.rel === 'noopener' && row.open.className === 'mini-link');
    const btns = [row.btns.identify, row.btns.sync, row.btns.restart];
    assert.deepStrictEqual(btns.map(b => b.textContent), ['Identify', 'Sync', 'Restart']);
    assert(btns.every(b => !b.hidden && b.type === 'button') && btns[2].attrs['aria-label'] === 'Restart kitchen');
    assert.deepStrictEqual(btns.map(b => b.className), ['mini secondary', 'mini secondary', 'mini danger'], 'Restart in red like Block');
    await btns[0].listeners.click();
    let cp = f.posts().pop();
    assert(cp.url === '/group_apply.html' && cp.options.body.get('COMMAND') === 'identify' && cp.options.body.get('MAC') === '00:11:22:33:44:55');
    assert(/Identify sent to kitchen/.test(f.els['grp-peers-msg'].textContent));
    f.ctx.window.confirm = () => false;
    const nPosts = f.posts().length;
    await btns[2].listeners.click();
    assert.strictEqual(f.posts().length, nPosts, 'Restart asks first');
    f.ctx.window.confirm = () => true;
    await btns[2].listeners.click();
    assert.strictEqual(f.posts().pop().options.body.get('COMMAND'), 'restart');
    assert(!f.els['grp-peers'].hidden && f.els['grp-none'].hidden);
    assert(!f.els['grp-share'].hidden && !f.els['grp-share-actions'].hidden && f.els['grp-sync'].hidden && !f.els['grp-cfg'].hidden);
    assert(/copy what is ticked here \(each only the part it accepts\)/.test(f.els['grp-share-info'].textContent));
    /* networks 1 and 3 and the traffic rules, no more client access; another tab and back keeps the choice */
    f.els['grp-c-fw'].checked = true; f.els['grp-c-clients'].checked = false;
    f.els['grp-nets'].children[2].children[0].checked = true;
    assert(code.includes("s.src = '/group.js'") && /function tab\(\) \{[\s\S]*?load\(!data\);/.test(groupCode) && code.replace(/\r\n/g, '\n').includes('  fwOpen();\n  grpTab();\n  modOpen();\n}'), 'read at each tab change; the form filled the first time only');
    let asked = '';
    f.ctx.window.confirm = q => { asked = q; return true; };
    await f.els['grp-share-save'].listeners.click();
    let p = f.posts().pop();
    assert.strictEqual(p.url, '/group_apply.html');
    assert.strictEqual(p.options.body.get('ROLE'), 'controller');
    assert.strictEqual(p.options.body.get('SET'), 'wifi:1,3;fw');
    assert(!p.options.body.has('KEY'), 'an empty passphrase keeps the saved one');
    assert(/replace their Wi-Fi network 3, traffic rules with this device’s \(each member only if it accepts them\)/.test(asked), asked);
    assert(/members copy: Wi-Fi networks 1, 3, traffic rules\./.test(f.els['grp-share-msg'].textContent), f.els['grp-share-msg'].textContent);
    /* Wi-Fi ticked without a network */
    f.els['grp-nets'].children.forEach(l => { l.children[0].checked = false; });
    const before = f.posts().length;
    await f.els['grp-share-save'].listeners.click();
    assert(f.posts().length === before && /at least one Wi-Fi network/.test(f.els['grp-share-msg'].textContent));
    /* nothing shared at all (after a save the form shows what the device answers again) */
    ['wifi', 'clients', 'fw', 'time', 'admin', 'maint'].forEach(c => { f.els['grp-c-' + c].checked = false; });
    await f.els['grp-share-save'].listeners.click();
    assert.strictEqual(f.posts().pop().options.body.get('SET'), 'none');
    /* the new categories (the form shows the device's answer again after a save) */
    ['wifi', 'clients', 'fw', 'time', 'admin', 'maint'].forEach(c => { f.els['grp-c-' + c].checked = false; });
    f.els['grp-c-clients'].checked = true; f.els['grp-c-maint'].checked = true; f.els['grp-c-time'].checked = true;
    await f.els['grp-share-save'].listeners.click();
    assert.strictEqual(f.posts().pop().options.body.get('SET'), 'clients;time;maint');
    /* the shared-settings list: no DHCP reservations; the clients box is named for the devices */
    assert(!ids.includes('grp-c-dhcp') && !ids.includes('grp-a-dhcp') && !/DHCP reservations/.test(page), 'no DHCP reservations category');
    assert(page.includes('id="grp-c-clients"> Devices (names, fixed addresses, access) and client limits</label>'));
    assert.deepStrictEqual(ids.filter(i => /^grp-c-/.test(i)), ['grp-c-wifi', 'grp-c-clients', 'grp-c-fw', 'grp-c-time', 'grp-c-admin', 'grp-c-maint']);
    /* a member chooses when it restarts for Wi-Fi changes; a pending restart is shown */
    {
      const ms = Object.assign({}, gs, {role: 'member', state: 'in sync', managed: 'wifi:1', restart_when: 1, restart_pending: true});
      const asked = [], mo = {json: {'/group_state.html': ms}, hash: '#group', confirms: asked};
      let m = await fixture(Object.assign({}, base, {group_role: 'member', group_managed: 'wifi:1', admin_password_set: 1, reboot_at: ''}), mo);
      await tick(); await tick();
      assert(!m.els['grp-restart-cfg'].hidden && m.els['grp-restart-when'].value === '1');
      assert(!m.els['grp-restart-noat'].hidden, 'scheduled, but no daily restart is set');
      assert(!m.els['grp-pending'].hidden && /old Wi-Fi names and passwords/.test(page));
      m.els['grp-restart-when'].value = '2'; m.els['grp-restart-when'].listeners.change();
      assert(m.els['grp-restart-noat'].hidden);
      await m.els['grp-share-save'].listeners.click();
      assert.strictEqual(m.posts().pop().options.body.get('RESTART'), '2');
      m.ctx.window.confirm = () => false;
      const n = m.posts().length;
      m.els['grp-restart-now'].listeners.click();
      assert.strictEqual(m.posts().length, n, 'Restart now asks first');
      m.ctx.window.confirm = q => { asked.push(q); return true; };
      m.els['grp-restart-now'].listeners.click();
      await tick();
      const rp = m.posts().pop();
      assert(rp.url === '/system_apply.html' && rp.options.body.get('ACTION') === 'reboot' && asked.pop() === 'Restart the device now? It is unreachable for about a minute.');
      /* with a daily restart set: no warning; nothing pending: no notice */
      mo.json['/group_state.html'] = Object.assign({}, ms, {restart_pending: false});
      m = await fixture(Object.assign({}, base, {group_role: 'member', group_managed: 'wifi:1', admin_password_set: 1, reboot_at: '04:00'}), mo);
      await tick(); await tick();
      assert(m.els['grp-restart-noat'].hidden && m.els['grp-pending'].hidden);
      /* Status: a short notice with the way to the Group tab */
      m = await fixture(Object.assign({}, base, {group_role: 'member', group_restart_pending: 1}), {});
      assert(!m.els['st-grp-restart'].hidden && /id="st-grp-restart"[^>]*>[^\n]*href="#group-role"/.test(page));
      m = await fixture(Object.assign({}, base, {group_restart_pending: 0}), {});
      assert(m.els['st-grp-restart'].hidden);
      /* a controller has no such choice */
      mo.json['/group_state.html'] = gs;
      m = await fixture(Object.assign({}, base, {admin_password_set: 1}), mo);
      await tick(); await tick();
      assert(m.els['grp-restart-cfg'].hidden && m.els['grp-pending'].hidden);
    }
    /* a new member: passphrase required and checked, generated, shown and hidden */
    o.json['/group_state.html'] = Object.assign({}, gs, {role: 'off', key: false, peers: [], state: 'off'});
    f = await fixture(Object.assign({}, base, {admin_password_set: 1}), o);
    await tick(); await tick();
    assert(f.els['grp-cfg'].hidden && f.els['grp-summary'].textContent === 'Not in a group.' && f.els['grp-state'].hidden);
    assert(f.els['grp-peers'].hidden && !f.els['grp-none'].hidden && /^Not in a group\./.test(f.els['grp-none'].textContent));
    assert(/Only the controller/.test(f.els['grp-share-info'].textContent) && f.els['grp-share'].hidden && f.els['grp-share-actions'].hidden);
    /* choosing Controller opens Shared settings */
    f.pane('h-grp-share').open = false;
    f.els['grp-role'].value = 'controller'; f.els['grp-role'].listeners.change();
    assert(f.pane('h-grp-share').open && !f.els['grp-share'].hidden && f.els['grp-accept'].hidden, 'a new controller sees what it shares');
    f.els['grp-role'].value = 'member'; f.els['grp-role'].listeners.change();
    assert(!f.els['grp-cfg'].hidden && f.els['grp-share'].hidden && /nothing received yet/.test(f.els['grp-share-info'].textContent));
    await f.els['grp-save'].listeners.click();
    assert(/Enter the group passphrase/.test(f.els['grp-msg'].textContent) && !f.posts().length);
    f.els['grp-key'].value = 'short';
    await f.els['grp-save'].listeners.click();
    assert(/12–63 printable/.test(f.els['grp-msg'].textContent) && !f.posts().length);
    f.els['grp-key'].value = 'abcdefghijk';
    await f.els['grp-save'].listeners.click();
    assert(/12–63 printable/.test(f.els['grp-msg'].textContent) && !f.posts().length, 'eleven characters are refused, not only warned about');
    /* weak: a warning, not a refusal */
    f.els['grp-key'].value = 'pass word1'; f.els['grp-key'].listeners.input();
    assert(!f.els['grp-key-warn'].hidden && /short: 12 characters/.test(f.els['grp-key-warn'].textContent) && /easy to mistype/.test(f.els['grp-key-warn'].textContent));
    f.els['grp-key'].value = 'abcdefghjkmnpq'; f.els['grp-key'].listeners.input();
    assert(f.els['grp-key-warn'].hidden);
    f.els['grp-key'].value = 'short';
    await f.els['grp-share-save'].listeners.click();	/* its error is not in the message Generate writes to */
    assert.strictEqual(f.els['grp-key'].attrs['aria-invalid'], 'true');
    f.ctx.window.crypto = undefined;
    f.els['grp-key-gen'].listeners.click();
    assert(/no secure random generator/.test(f.els['grp-msg'].textContent) && f.els['grp-key'].value === 'short');
    let n = 0;
    f.ctx.window.crypto = {getRandomValues(b) { b[0] = [230, 0, 55, 1][n++ % 4]; }};	/* 230: dropped, no bias */
    f.els['grp-key-gen'].listeners.click();
    assert.strictEqual(f.els['grp-key'].value, 'a9ba9ba9ba9ba9ba9ba9');
    assert(!('aria-invalid' in f.els['grp-key'].attrs), 'a generated passphrase removes the error of the old one');
    assert(f.els['grp-key'].type === 'text' && f.els['grp-key-show'].textContent === 'Hide', 'a generated passphrase is shown');
    assert(f.els['grp-key-warn'].hidden, 'a generated passphrase is not weak');
    assert(/copy or note it, type it on the other devices/.test(f.els['grp-msg'].textContent));
    /* copy: clipboard API, or the hidden text box on plain http */
    await f.els['grp-key-copy'].listeners.click();
    assert(f.copied.includes('copy') && /copied/.test(f.els['grp-msg'].textContent));
    f.els['grp-key-show'].listeners.click();
    assert(f.els['grp-key'].type === 'password' && f.els['grp-key-show'].textContent === 'Show');
    f.els['grp-key-show'].listeners.click();
    assert.strictEqual(f.els['grp-key'].type, 'text');
    await f.els['grp-save'].listeners.click();
    p = f.posts().pop();
    assert(p.options.body.get('ROLE') === 'member' && p.options.body.get('KEY') === 'a9ba9ba9ba9ba9ba9ba9' && !p.options.body.has('SET'));
    assert.strictEqual(p.options.body.get('ACCEPT'), '', 'the default ticked: empty ACCEPT (the default, also later categories)');
    assert(/fetches the controller/.test(f.els['grp-msg'].textContent));
    assert(f.els['grp-key'].type === 'password' && f.els['grp-key'].value === '', 'hidden and emptied once saved');
    /* the generator: 20 characters, only from the 56 easy to retype */
    const genSrc = /var GRP_KEY_CHARS = [^\n]*\n(?:\/\*[^\n]*\n)?function grpKeyGenerate\(rand\) \{[\s\S]*?\n\}\n/.exec(groupCode.replace(/\r\n/g, '\n'))[0];
    const gen = vm.runInNewContext(genSrc + 'grpKeyGenerate', {Uint8Array})(b => { b[0] = Math.floor(Math.random() * 256); });
    assert(/^[a-km-np-zA-HJ-NP-Z2-9]{20}$/.test(gen), gen);
    /* a refused save shows the device's reason */
    o.reply = 'ERROR: set an admin password before joining a group';
    f.els['grp-key'].value = 'long enough pass';
    await f.els['grp-save'].listeners.click();
    assert.strictEqual(f.els['grp-msg'].textContent, 'set an admin password before joining a group');
    delete o.reply;
    /* no admin password: refused in the page */
    f = await fixture(Object.assign({}, base, {admin_password_set: 0}), o);
    await tick(); await tick();
    f.els['grp-role'].value = 'controller'; f.els['grp-key'].value = 'long enough pass';
    await f.els['grp-save'].listeners.click();
    assert(/admin password first/.test(f.els['grp-msg'].textContent) && !f.posts().length);
    /* 3.6.15: the passphrase is 12-63 printable ASCII characters, checked in the page */
    f = await fixture(Object.assign({}, base, {admin_password_set: 1}), o);
    await tick(); await tick();
    for (const [key, ok] of [['a'.repeat(11), false], ['a'.repeat(12), true], ['b c'.repeat(21), true], ['a'.repeat(64), false], ['pässword-long-enough', false], ['tab\tinside-long-enough', false]]) {
      f.els['grp-role'].value = 'member';
      f.els['grp-key'].value = key;
      const sent = f.posts().length;
      await f.els['grp-save'].listeners.click();
      assert.strictEqual(f.posts().length, sent + (ok ? 1 : 0), 'passphrase of ' + key.length + ' characters: ' + (ok ? 'sent' : 'refused'));
      if (ok) assert.strictEqual(f.posts().pop().options.body.get('KEY'), key);
      else assert(/12–63 printable ASCII characters/.test(f.els['grp-msg'].textContent) && /bad/.test(f.els['grp-msg'].className), f.els['grp-msg'].textContent);
    }
    /* a member shows what it receives and what could not follow, and offers Sync now */
    o.json['/group_state.html'] = Object.assign({}, gs, {role: 'member', set: '', managed: 'wifi:2,3', gap: 4, state: 'in sync, some networks could not follow', last: 'generation 4 applied (wifi:2,3)'});
    f = await fixture(Object.assign({}, base, {admin_password_set: 1}), o);
    await tick(); await tick();
    assert(/From the group: Wi-Fi networks 2, 3\. Wi-Fi network 3: not switched on or off/.test(f.els['grp-state'].textContent), f.els['grp-state'].textContent);
    assert(/applies Wi-Fi networks 2, 3 from the controller/.test(f.els['grp-share-info'].textContent), f.els['grp-share-info'].textContent);
    assert(!f.els['grp-sync'].hidden);
    await f.els['grp-sync'].listeners.click();
    assert.strictEqual(f.posts().pop().options.body.get('SYNC'), '1');
    /* a member chooses what it accepts: part, nothing (paused), and a confirmation when it takes more */
    assert(!f.els['grp-accept'].hidden && f.els['grp-share'].hidden && !f.els['grp-share-actions'].hidden);
    /* the default: everything but admin and maintenance, which a member opts in to */
    assert(f.els['grp-a-wifi'].checked && f.els['grp-a-clients'].checked && f.els['grp-a-nets'].children[6].children[0].checked);
    assert(!f.els['grp-a-admin'].checked && !f.els['grp-a-maint'].checked, 'admin and maintenance not accepted by default');
    assert(!/Accepts:/.test(f.els['grp-state'].textContent), 'the default is not spelled out');
    /* opting in to admin and maintenance: sent in full, with a confirmation */
    asked = '';
    f.ctx.window.confirm = q => { asked = q; return true; };
    f.els['grp-a-admin'].checked = true; f.els['grp-a-maint'].checked = true;
    await f.els['grp-share-save'].listeners.click();
    assert.strictEqual(f.posts().pop().options.body.get('ACCEPT'), 'wifi:1,2,3,4,5,6,7;clients;fw;time;admin;maint');
    assert(/admin credentials, maintenance and logging/.test(asked), asked);
    ['clients', 'fw', 'admin', 'maint'].forEach(c => { f.els['grp-a-' + c].checked = false; });
    f.els['grp-a-nets'].children.forEach((l, i) => { l.children[0].checked = i === 1 || i === 2; });
    await f.els['grp-share-save'].listeners.click();
    p = f.posts().pop();
    assert(p.options.body.get('ROLE') === 'member' && p.options.body.get('ACCEPT') === 'wifi:2,3;time', p.options.body.get('ACCEPT'));
    o.json['/group_state.html'] = Object.assign({}, o.json['/group_state.html'], {accept: 'wifi:2,3;time', local: true});
    f = await fixture(Object.assign({}, base, {admin_password_set: 1}), o);
    await tick(); await tick();
    assert(/Accepts: Wi-Fi networks 2, 3, time, LEDs and buttons\./.test(f.els['grp-state'].textContent) && /changed here/.test(f.els['grp-state'].textContent), f.els['grp-state'].textContent);
    assert(!f.els['grp-a-fw'].checked && f.els['grp-a-time'].checked);
    asked = '';
    f.ctx.window.confirm = q => { asked = q; return false; };
    f.els['grp-a-fw'].checked = true;
    await f.els['grp-share-save'].listeners.click();
    assert(/replace its traffic rules with the controller’s/.test(asked) && f.posts().length === 0, asked);
    f.ctx.window.confirm = () => true;
    ['wifi', 'clients', 'fw', 'time', 'admin', 'maint'].forEach(c => { f.els['grp-a-' + c].checked = false; });
    await f.els['grp-share-save'].listeners.click();
    assert.strictEqual(f.posts().pop().options.body.get('ACCEPT'), 'none');
    assert(/paused on this device/.test(f.els['grp-share-msg'].textContent));
    /* Enter in the passphrase saves (the pane is a form) */
    let prevented = false;
    await f.els['grp-form'].listeners.submit({preventDefault() { prevented = true; }});
    assert(prevented && f.posts().pop().url === '/group_apply.html');
    /* 3.6.14: Forget key: only with the role off and a saved passphrase */
    o.json['/group_state.html'] = Object.assign({}, gs, {role: 'off', key: true, state: 'off', peers: []});
    f = await fixture(Object.assign({}, base, {admin_password_set: 1}), o);
    await tick(); await tick();
    assert(f.els['admin-open-warn'].hidden, 'an admin password is set: no warning');
    assert(!f.els['grp-forget'].hidden && !f.els['grp-forget-info'].hidden && /Forget key/.test(page), 'role off with a key: Forget key shown');
    f.ctx.window.confirm = () => false;
    const nForget = f.posts().length;
    await f.els['grp-forget'].listeners.click();
    assert.strictEqual(f.posts().length, nForget, 'refused: nothing sent');
    f.ctx.window.confirm = () => true;
    await f.els['grp-forget'].listeners.click();
    const fp = f.posts().pop();
    assert(fp.url === '/group_apply.html' && fp.options.body.get('ROLE') === 'off' && fp.options.body.get('FORGET') === '1' && !fp.options.body.has('KEY'), 'ROLE=off and FORGET=1');
    assert(/forgotten/.test(f.els['grp-msg'].textContent), f.els['grp-msg'].textContent);
    /* a refusal of the device is shown */
    f = await fixture(Object.assign({}, base, {admin_password_set: 1}), Object.assign({}, o, {reply: 'ERROR: FORGET=1 needs ROLE=off'}));
    await tick(); await tick();
    await f.els['grp-forget'].listeners.click();
    assert(/FORGET=1 needs ROLE=off/.test(f.els['grp-msg'].textContent) && /bad/.test(f.els['grp-msg'].className), 'device error shown');
    /* no key saved, or a role: no button */
    o.json['/group_state.html'] = Object.assign({}, gs, {role: 'off', key: false, state: 'off', peers: []});
    f = await fixture(Object.assign({}, base, {admin_password_set: 1}), o);
    await tick(); await tick();
    assert(f.els['grp-forget'].hidden && f.els['grp-forget-info'].hidden, 'role off without a key: no Forget key');
    o.json['/group_state.html'] = Object.assign({}, gs, {role: 'member', key: true});
    f = await fixture(Object.assign({}, base, {admin_password_set: 1}), o);
    await tick(); await tick();
    assert(f.els['grp-forget'].hidden, 'with a role: no Forget key');
    f.els['grp-role'].value = 'off';
    await f.els['grp-role'].listeners.change();
    assert(f.els['grp-forget'].hidden, 'role chosen off but still a member on the device: Save first, no Forget key');
    /* 3.6.15 (LVG3): Forget key removes the key made from the passphrase and its salt */
    assert(/key made from the passphrase \(with its salt\)/.test(page) && /Forget key removes both/.test(page), 'Forget key: the salt goes with the key');

    /* 3.6.15 (LVG3): the key is made in the group thread and a member searches for its group, so the
     * page shows what the device is doing, and keeps asking while it does */
    const joinState = async extra => {
      o.json['/group_state.html'] = Object.assign({}, gs, {role: 'member', key: true, peers: [], set: '', managed: '', state: 'in sync', last: '', join: '', heard: 0, old_protocol: false, other_group: false}, extra);
      const g = await fixture(Object.assign({}, base, {admin_password_set: 1}), o);
      await tick(); await tick();
      return g;
    };
    const says = (g, re, why) => assert(re.test(g.els['grp-state'].textContent), why + ': ' + g.els['grp-state'].textContent);
    f = await joinState({key: false, join: 'searching', heard: 2, state: 'searching for the group'});
    says(f, /State: searching for the group\./, 'searching');
    says(f, /Searching for the group this passphrase opens \(up to a minute\)/, 'searching');
    says(f, /Groups heard so far: 2\./, 'searching');
    assert(!/No valid group key/.test(f.els['grp-state'].textContent), 'a search is not a missing key');
    assert.strictEqual(f.els['grp-key'].placeholder, 'required', 'no valid key: the passphrase is required');
    f = await joinState({role: 'controller', key: false, join: 'deriving', state: 'deriving the group key', set: 'wifi:1;clients'});
    says(f, /Making the group key from the passphrase \(about a second\)/, 'deriving');
    f = await joinState({key: false, join: 'nomatch', heard: 3, state: 'no group passphrase', last: 'no group matches this passphrase (heard 3 groups)'});
    says(f, /No group heard matches this passphrase \(groups heard: 3\)/, 'nomatch');
    says(f, /Last: no group matches this passphrase \(heard 3 groups\)\./, 'nomatch');
    f = await joinState({key: false, join: 'nogroup', heard: 0, state: 'no group passphrase', last: 'no group heard'});
    says(f, /No group heard: check that the controller is on and on the same network, then save again\./, 'nogroup');
    /* a key of the older protocol (no salt): not valid, the passphrase is asked again */
    f = await joinState({key: false, join: '', state: 'no group passphrase'});
    says(f, /No valid group key: enter the group passphrase and save/, 'key without a salt');
    assert.strictEqual(f.els['grp-key'].placeholder, 'required');
    /* a device of the old protocol, or of another group, on the LAN */
    f = await joinState({old_protocol: true});
    says(f, /A device with the old group protocol \(LVG2\) is on the LAN: update every device of the group together\./, 'old_protocol');
    f = await joinState({role: 'controller', state: 'controller', old_protocol: true, other_group: true});
    says(f, /old group protocol \(LVG2\)/, 'old_protocol on a controller');
    says(f, /Another group \(other passphrase or salt\) is heard on the LAN\./, 'other_group');
    /* nothing to report: nothing said */
    f = await joinState({});
    assert(!/Searching|Making the group key|No group heard|No valid group key|LVG2|Another group/.test(f.els['grp-state'].textContent), f.els['grp-state'].textContent);
    assert.strictEqual(f.els['grp-key'].placeholder, 'saved (unchanged)');
    /* a role off says only that, whatever the old fields hold */
    f = await joinState({role: 'off', key: false, state: 'off'});
    assert.strictEqual(f.els['grp-summary'].textContent, 'Not in a group.');
    /* an error answer of the device (state too large, insufficient memory) is shown, not "State: undefined" */
    f = await joinState({error: 'state too large'});
    assert(/Could not read the group state: state too large/.test(f.els['grp-msg'].textContent) && !/undefined/.test(f.els['grp-state'].textContent), f.els['grp-msg'].textContent + ' / ' + f.els['grp-state'].textContent);
    f = await joinState({error: 'insufficient memory'});
    assert(/Could not read the group state: insufficient memory/.test(f.els['grp-msg'].textContent));
    /* one state request at a time; the read error goes with the first good answer */
    {
      const asks = [], timers = [];
      const good = {role: 'off', key: false, peers: [], state: 'off'};
      const po = {hash: '#group', intervals: timers, json: {'/group_state.html': () => new Promise((resolve, reject) => asks.push({resolve, reject}))}};
      const g = await fixture(Object.assign({}, base, {admin_password_set: 1}), po);
      const tick = async () => { await new Promise(r => setImmediate(r)); await new Promise(r => setImmediate(r)); };
      await tick();
      const fire = () => timers.forEach(fn => fn());
      assert.strictEqual(asks.length, 1);
      fire(); fire(); await tick();
      assert.strictEqual(asks.length, 1, 'no second request while one is in flight');
      asks[0].reject(new Error('timeout')); await tick();
      assert(/Could not read the group state: timeout/.test(g.els['grp-msg'].textContent));
      fire(); await tick();
      assert(asks.length === 2, 'asked again after a failure: ' + asks.length);
      asks[1].resolve(good); await tick();
      assert.strictEqual(g.els['grp-msg'].textContent, '', 'the error goes with the first good answer');
    }
    /* asked again every 2 s while the key is made or the group searched for (setInterval is a stub here) */
    assert(groupCode.includes("setInterval(function () { if (!document.hidden && ui.visible()) poll(); }, 2000)") && /d\.join === 'deriving' \|\| d\.join === 'searching'/.test(groupCode), 'fast polling while joining');
    /* group.js is ES5 as the rest of the page's code: no async functions, arrow functions, template strings, let, const or globalThis */
    assert(!/\basync\b|\bawait\b|=>|`|\blet\b|\bconst\b|globalThis/.test(groupCode), 'group.js is ES5');
  }

  /* Group tab: cards, summary, command outcomes, Restart all, Overview */
  {
    const me = (o) => Object.assign({mac: '02:00:00:00:00:01', ip: '192.0.2.1', name: 'office', fw: '3.6.33', role: 'controller', uplink: 'cable', age: 0, state: 'controller', uptime: 90000, self: true, link: 'online', cmd: '', cmd_state: '', cmd_age: 0}, o);
    const member = (n, name, o) => Object.assign({mac: '02:00:00:00:00:0' + n, ip: '192.0.2.' + n, name, fw: '3.6.33', role: 'member', uplink: 'wifi', rssi: -58, age: 6, sync: true, state: 'in sync', accept: '', uptime: 86000, self: false, link: 'online', cmd: '', cmd_state: '', cmd_age: 0}, o);
    const state = (peers, o) => Object.assign({role: 'controller', key: true, state: 'controller', set: 'wifi:1', gen: 4, gap: 0, accept: '', controllers: 0, no_controller: false, peers}, o);
    const admin = Object.assign({}, base, {admin_password_set: 1, group_role: 'controller'});
    const show = async (gs, extra) => {
      const g = await fixture(admin, Object.assign({json: {'/group_state.html': gs}, hash: '#group'}, extra));
      await tick(); await tick(); return g;
    };
    /* every state, and "link" over "state" */
    const cases = [['in sync', 'online', 'In sync', 'good'], ['in sync (partial)', 'online', 'Partial', 'good'], ['waiting', 'online', 'Syncing', 'warn'], ['changed here', 'online', 'Changed locally', 'warn'],
      ['paused', 'online', 'Paused', 'warn'], ['error', 'online', 'Error', 'bad'], ['controller', 'online', 'Online', 'good'], ['in sync', 'silent', 'Not responding', 'warn'], ['error', 'offline', 'Offline', 'bad']];
    for (const [st, link, label, cls] of cases) {
      const g = await show(state([me(), member(2, 'hall', {state: st, link, age: link === 'online' ? 6 : link === 'silent' ? 80 : 700})]));
      const c = card(g, 1);
      assert(c.badge.textContent === label && c.badge.className === 'fwr-badge ' + cls, st + ' ' + link + ': ' + c.badge.textContent);
      const gone = link !== 'online';
      assert.strictEqual(c.seen.hidden, !gone);
      assert.strictEqual(c.btns.restart.hidden, gone, 'no unusable buttons on a device not heard');
      assert.strictEqual(c.open.hidden, link === 'offline');
      assert.strictEqual(c.note.hidden, link !== 'offline');
      assert.strictEqual(c.el.className.includes('down'), gone);
    }
    /* summary in every case; banners */
    const sum = async (peers, o) => (await show(state(peers, o))).els['grp-summary'].textContent;
    assert.strictEqual(await sum([me()]), 'No other device of the group heard yet.');
    assert.strictEqual(await sum([me(), member(2, 'hall')]), '2 devices, all in sync');
    assert.strictEqual(await sum([me(), member(2, 'hall', {link: 'silent', age: 80}), member(3, 'attic')]), '1 of 3 devices not responding');
    assert.strictEqual(await sum([me(), member(2, 'hall', {state: 'waiting'})]), '2 devices, 1 not in sync');
    assert.strictEqual(await sum([me(), member(2, 'hall', {state: 'error'})]), '2 devices, 1 with a sync error');
    assert.strictEqual(await sum([], {role: 'off', state: 'off'}), 'Not in a group.');
    let g = await show(state([me(), member(2, 'hall', {link: 'silent', age: 80})]));
    assert(/^Last heard 80 s ago\./.test(card(g, 1).seen.textContent) && g.els['grp-alert'].hidden);
    g = await show(state([me(), member(2, 'hall', {link: 'offline', age: 700})]));
    assert(/^Last heard 11 min ago\./.test(card(g, 1).seen.textContent) && /until this device restarts/.test(card(g, 1).note.textContent));
    g = await show(state([me({role: 'member', state: 'in sync'})], {role: 'member', no_controller: true}));
    assert(g.els['grp-alert'].textContent === 'Controller not heard. This device keeps its settings; changes and commands wait.' && !g.els['grp-alert'].hidden);
    assert.strictEqual((await show(state([me()], {controllers: 1}))).els['grp-alert'].textContent, 'Two controllers in this group.');
    assert.strictEqual((await show(state([me()], {role: 'member', controllers: 2}))).els['grp-alert'].textContent, 'Two controllers in this group.');
    assert((await show(state([me()], {role: 'member', controllers: 1}))).els['grp-alert'].hidden);
    /* self first, marked, without buttons; only others count for the save question and "No other device" */
    g = await show(state([member(2, 'hall', {fw: '3.6.32'}), me()]));
    assert(card(g, 0).role.textContent === 'this device · controller' && card(g, 0).acts.hidden && card(g, 0).result.hidden);
    assert(card(g, 1).fw.textContent === '3.6.32, different' && card(g, 1).fw.className === 'warn-text' && card(g, 0).fw.textContent === '3.6.33');
    assert(g.els['grp-sync'].hidden && !g.els['grp-restart-all'].hidden);
    {
      const asked = [];
      g = await show(state([me()]), {confirms: asked});
      assert(!g.els['grp-none'].hidden && g.els['grp-restart-all'].hidden);
      g.els['grp-c-fw'].checked = true;
      await g.els['grp-share-save'].listeners.click();
      assert(!asked.length && g.posts().length === 1, 'no member: nothing to replace');
    }
    /* a member: Sync now in the summary, no commands on the cards */
    g = await show(state([me({role: 'member', state: 'in sync'}), member(2, 'hall', {role: 'controller', state: 'controller'})], {role: 'member', managed: 'wifi:1'}));
    assert(!g.els['grp-sync'].hidden && g.els['grp-restart-all'].hidden && card(g, 1).btns.restart.hidden && !card(g, 1).open.hidden && card(g, 1).dd.accept.hidden);
    /* names and addresses received from other devices are text; Open only with a valid address */
    const evil = '<img src=x onerror=alert(1)>';
    g = await show(state([me(), member(2, evil, {ip: 'javascript:alert(1)'}), member(3, 'x', {ip: '999.0.0.1'})]));
    assert(card(g, 1).name.textContent === evil && !card(g, 1).name.children.length && card(g, 1).open.hidden && !card(g, 1).open.href && card(g, 2).open.hidden);
    assert(!/innerHTML|insertAdjacentHTML|outerHTML|document\.write/.test(groupCode));
    /* command outcomes */
    const res = async o => card(await show(state([me(), member(2, 'hall', o)])), 1).result;
    const out = async o => (await res(o)).textContent;
    assert.strictEqual(await out({}), '');
    assert.strictEqual(await out({cmd: 'identify', cmd_state: 'waiting', cmd_age: 2}), 'Identify sent, waiting for the device…');
    assert.strictEqual(await out({cmd: 'identify', cmd_state: 'taken', cmd_age: 8}), 'Identify: the LEDs blink for 30 s.');
    assert.strictEqual(await out({cmd: 'sync', cmd_state: 'taken', cmd_age: 8}), 'Sync: done.');
    assert.strictEqual(await out({cmd: 'sync', cmd_state: 'taken', cmd_age: 8, state: 'waiting'}), 'Sync taken by the device.');
    const expired = await res({cmd: 'sync', cmd_state: 'expired', cmd_age: 70});
    assert(/^Sync: no answer/.test(expired.textContent) && expired.className === 'msg bad');
    assert.strictEqual(await out({cmd: 'restart', cmd_state: 'taken', cmd_age: 8}), 'Restarting…');
    assert.strictEqual(await out({cmd: 'restart', cmd_state: 'taken', cmd_age: 90, uptime: 30, age: 3}), 'Restarted, in sync.');
    assert.strictEqual(await out({cmd: 'restart', cmd_state: 'taken', cmd_age: 90, uptime: 30, age: 3, state: 'waiting'}), 'Restarted.');
    assert(/not seen restarting/.test(await out({cmd: 'restart', cmd_state: 'taken', cmd_age: 200, link: 'offline', age: 200})));
    /* a reading keeps the open Details, the cards and the focused button */
    {
      let peers = [me(), member(2, 'hall'), member(3, 'attic')];
      g = await show(() => state(peers), {intervals: []});
      const before = card(g, 1);
      before.det.open = true;
      peers = [me(), member(2, 'hall', {clients: 4}), member(3, 'attic')];
      g.timers.forEach(fn => fn()); await tick(); await tick();
      assert(card(g, 1).el === before.el && card(g, 1).det.open && card(g, 1).clients.textContent === '4');
      /* a device more: the box is filled again with the same cards, the focus goes back */
      g.doc.activeElement = before.btns.sync;
      before.btns.sync.focused = false;
      peers = peers.concat(member(4, 'garage'));
      g.timers.forEach(fn => fn()); await tick(); await tick();
      assert(g.els['grp-peers'].children.length === 4 && card(g, 1).el === before.el && card(g, 1).det.open && before.btns.sync.focused);
    }
    /* Restart all: members one at a time, this device last */
    const settle = async g => { for (let i = 0; i < 40; i++) await tick(); return g; };
    const restartAll = async (opts) => {
      const nodes = {2: member(2, 'hall', opts.hall), 3: member(3, 'attic', Object.assign({uplink: 'cable'}, opts.attic)), 4: member(4, 'shed', {link: 'offline', age: 900})};
      const asked = [], log = [];
      let up = 0, g2, reads = 0, clock = 1000000;
      const json = {
        '/group_state.html': () => {
          if (g2) {
            /* a clock of this page only: 3 s a reading, opts.sleep adds a suspension */
            g2.ctx.Date = class extends Date { static now() { return clock; } };
            clock += 3000 + (opts.sleep ? opts.sleep(++reads, log) : 0);
            const posts = g2.posts().filter(p => p.url === '/group_apply.html');
            if (posts.length) {
              const mac = posts[posts.length - 1].options.body.get('MAC'), n = +mac.slice(-1);
              if (!log.includes(n)) log.push(n);
              Object.assign(nodes[n], {cmd: 'restart', cmd_state: 'taken', cmd_age: 100}, opts.after ? opts.after(n, g2) : {uptime: 30, age: 3});
            }
            if (opts.read) opts.read(nodes, log, g2);
          }
          return state([me(), nodes[2], nodes[3], nodes[4]]);
        },
        '/device_state.html': () => {
          if (g2 && opts.own && g2.posts().some(p => p.options.body.get('ACTION') === 'reboot')) opts.own(g2);
          return {uptime: up++ ? 10 : 90000};
        }
      };
      g2 = await show(json['/group_state.html'], {confirms: asked, confirm: opts.confirm, json});
      await g2.els['grp-restart-all'].listeners.click();
      await settle(g2);
      return {g: g2, asked, log, msg: g2.els['grp-all-msg'].textContent, posts: g2.posts().map(p => p.options.body.get('COMMAND') || p.options.body.get('ACTION'))};
    };
    let r = await restartAll({});
    assert(/in this order: hall, then attic, then this device \(office\)\. Skipped, not responding: shed\./.test(r.asked[0]) && /Keep this page open/.test(r.asked[0]), r.asked[0]);
    assert.deepStrictEqual(r.posts, ['restart', 'restart', 'reboot'], r.msg);
    assert.deepStrictEqual(r.log, [2, 3], 'Wi-Fi uplink first, then cable; the offline one not touched');
    assert(r.g.loc.reloads === 1 && r.g.els['grp-restart-cancel'].hidden, r.msg);
    r = await restartAll({confirm: false});
    assert.strictEqual(r.posts.length, 0, 'nothing without a confirmation');
    /* a member that does not come back */
    r = await restartAll({after: () => ({})});
    assert.deepStrictEqual(r.posts, ['restart']);
    assert(/Restart all stopped: hall did not come back within 3 minutes\./.test(r.msg) && /Skipped, not responding: shed/.test(r.msg), r.msg);
    assert(!r.g.els['grp-restart-all'].disabled && r.g.els['grp-restart-cancel'].hidden && !card(r.g, 1).btns.restart.disabled);
    /* back but not in sync */
    r = await restartAll({after: () => ({uptime: 30, age: 3, state: 'error'})});
    assert(/hall restarted but is not in sync \(Error\)/.test(r.msg) && r.posts.length === 1, r.msg);
    r = await restartAll({after: () => ({uptime: 30, age: 3, state: 'waiting'})});
    assert(/hall restarted but was not back in sync within 3 minutes/.test(r.msg) && r.posts.length === 1, r.msg);
    /* paused or changed there before the restart: back online is enough, an error still stops */
    for (const was of ['paused', 'changed here']) {
      r = await restartAll({hall: {state: was}, after: () => ({uptime: 30, age: 3})});
      assert.deepStrictEqual(r.posts, ['restart', 'restart', 'reboot'], was + ': ' + r.msg);
      r = await restartAll({hall: {state: was}, after: n => n === 2 ? {uptime: 30, age: 3, state: 'error'} : {uptime: 30, age: 3}});
      assert(/hall restarted but is not in sync \(Error\)/.test(r.msg) && r.posts.length === 1, r.msg);
      r = await restartAll({hall: {state: was}, after: () => ({})});
      assert(/hall did not come back within 3 minutes/.test(r.msg) && r.posts.length === 1, r.msg);
    }
    r = await restartAll({after: () => ({cmd_state: 'expired'})});
    assert(/hall did not take the command/.test(r.msg) && r.posts.length === 1, r.msg);
    /* cancelled while the first restarts: no other one */
    r = await restartAll({after: (n, g2) => { g2.els['grp-restart-cancel'].listeners.click(); return {uptime: 30, age: 3}; }});
    assert.deepStrictEqual(r.posts, ['restart']);
    assert(/^Restart all cancelled.*Restarted: hall\./.test(r.msg), r.msg);
    /* a restart already in progress on a member: refused at the click */
    for (const busy of [{cmd: 'restart', cmd_state: 'waiting', cmd_age: 2}, {cmd: 'restart', cmd_state: 'taken', cmd_age: 20}]) {
      r = await restartAll({attic: busy});
      assert(!r.asked.length && !r.posts.length && /A restart is already in progress/.test(r.msg), r.msg);
    }
    /* started after the click, before the first step */
    let left = 0;
    r = await restartAll({sleep: () => 0, read: (nodes) => { Object.assign(nodes[3], {cmd: 'restart', cmd_state: 'waiting', cmd_age: 2}); }});
    assert(!r.posts.length && /A restart is already in progress: nothing was restarted/.test(r.msg), r.msg);
    /* started in the middle: waited for, nobody skipped */
    r = await restartAll({read: (nodes, log) => { if (log.length === 1 && ++left < 8) Object.assign(nodes[3], {cmd: 'restart', cmd_state: 'taken', cmd_age: 20}); else if (log.length === 1) Object.assign(nodes[3], {uptime: 5, age: 1, cmd_age: 60}); }});
    assert(left >= 8, 'waited');
    assert.deepStrictEqual(r.posts, ['restart', 'restart', 'reboot'], r.msg);
    /* a member online at the confirmation, not heard for a while: waited for */
    left = 0;
    r = await restartAll({read: (nodes, log) => { if (log.length === 1) Object.assign(nodes[3], ++left < 15 ? {link: 'silent', age: 50} : {link: 'online', age: 3}); }});
    assert.deepStrictEqual(r.posts, ['restart', 'restart', 'reboot'], r.msg);
    /* never back: skipped after 90 s, this device not restarted */
    left = 0;
    r = await restartAll({read: (nodes, log) => { if (log.length === 1) { left++; Object.assign(nodes[3], {link: 'silent', age: 50}); } }});
    assert(left >= 30, 'not skipped at once');
    assert.deepStrictEqual(r.posts, ['restart'], r.msg);
    assert(/attic did not answer, so this device was not restarted\..*Skipped, not responding: shed, attic\./.test(r.msg), r.msg);
    assert(!r.g.loc.reloads && !r.g.els['grp-restart-all'].disabled);
    /* the page suspended between two checks: the sequence stops; 100 s is not enough */
    for (const [ms, stops] of [[200000, true], [100000, false]]) {
      let slept = false;
      r = await restartAll({sleep: (n, log) => { if (slept || !log.length && n < 2) return 0; slept = true; return ms; }, after: () => ({uptime: 30, age: 3})});
      if (stops) assert(/this page was suspended for more than 3 minutes/.test(r.msg) && r.posts.length < 2 && !r.g.loc.reloads, r.msg);
      else assert.deepStrictEqual(r.posts, ['restart', 'restart', 'reboot'], r.msg);
    }
    /* leaving the page stops the sequence: asked while devices are still to be restarted */
    for (const [name, after, posts] of [
      ['all back', undefined, 3],
      ['a member not in sync', () => ({uptime: 30, age: 3, state: 'error'}), 1],
      ['a member that does not come back', () => ({}), 1]]) {
      const during = [], own = [];
      r = await restartAll({after, read: (nodes, log, g) => { if (log.length) during.push(g.warns()); }, own: g => own.push(g.warns())});
      assert.strictEqual(r.posts.length, posts, name + ': ' + r.msg);
      assert(during.length && during.every(Boolean), name + ': asked while the members are restarting');
      assert(!r.g.warns(), name + ': not once the sequence is over');
      if (posts === 3) assert(own.length && !own[own.length - 1] && r.g.loc.reloads === 1, 'not while waiting for the restart of this device');
    }
    {
      const during = [];
      let n = 0;
      r = await restartAll({after: (k, g) => { g.els['grp-restart-cancel'].listeners.click(); return {}; },
        read: (nodes, log, g) => { if (log.length && ++n > 1) during.push(g.warns()); }});
      assert(during.length > 1 && !during.some(Boolean), 'cancelled: no further device to restart, not asked while the last one restarts');
    }
    /* Overview */
    g = await fixture(Object.assign({}, admin, {group_offline: 2, group_no_controller: 0}));
    assert(!g.els['st-grp-lost'].hidden && g.els['st-grp-lost-text'].textContent === '2 devices of the group offline.');
    g = await fixture(Object.assign({}, admin, {group_offline: 0, group_no_controller: 1}));
    assert.strictEqual(g.els['st-grp-lost-text'].textContent, 'Group controller not heard.');
    g = await fixture(Object.assign({}, admin, {group_offline: 0, group_no_controller: 0}));
    assert(g.els['st-grp-lost'].hidden && /id="st-grp-lost"[^>]*>[^\n]*href="#group-devices"/.test(page));
  }

  /* Field errors: the text after the field and its help, aria-invalid and aria-describedby on the field */
  {
    /* puts the field and what follows it in a parent, as in the page: a newline text node after each element */
    const wrap = (f, id, ...after) => {
      const box = f.doc.createElement('div'), link = () => box.children.forEach((c, i) => {
        c.parentNode = box; c.nextSibling = box.children[i + 1] || null;
        c.nextElementSibling = box.children.slice(i + 1).find(n => !n.isText) || null;
      });
      box.children = [].concat(...[f.els[id], ...after].map(c => [c, {isText: true, textContent: '\n'}]));
      box.insertBefore = (c, next) => { box.children.splice(next ? box.children.indexOf(next) : box.children.length, 0, c); link(); };
      box.removeChild = c => { box.children = box.children.filter(x => x !== c); c.parentNode = null; link(); };
      link();
      return box;
    };
    const small = f => Object.assign(f.doc.createElement('small'), {tagName: 'SMALL'});
    let f = await fixture(fbase);
    const field = f.els['net1-address'], help = small(f), other = f.doc.createElement('div'), box = wrap(f, 'net1-address', help, other), out = f.els['setup-msg'];
    const lines = () => box.children.filter(c => c.className === 'field-err');
    field.setAttribute('aria-describedby', 'net1-address-help');
    field.value = '<b>x';
    await submit(f);
    assert.strictEqual(lines().length, 1);
    assert.deepStrictEqual(box.children.filter(c => !c.isText), [field, help, lines()[0], other], 'after the field and its help');
    assert(lines()[0].textContent.startsWith('Network 1: address/prefix') && lines()[0].textContent === out.textContent);
    assert.strictEqual(field.attrs['aria-invalid'], 'true');
    assert.strictEqual(field.attrs['aria-describedby'], 'net1-address-help net1-address-err');
    assert(field.focused && out.attrs['aria-live'] === 'off', 'read once: as the description of the focused field');
    await submit(f);
    assert.strictEqual(lines().length, 1, 'one line per field');
    assert.strictEqual(field.attrs['aria-describedby'], 'net1-address-help net1-address-err');
    f.doc.activeElement = field;
    await submit(f);
    assert.strictEqual(out.attrs['aria-live'], 'polite', 'the field already has the focus: the form message is read');
    f.doc.activeElement = null;
    f.fireDoc('input', field);
    assert.strictEqual(lines().length, 0, 'removed when the field is edited');
    assert(!('aria-invalid' in field.attrs));
    assert.strictEqual(field.attrs['aria-describedby'], 'net1-address-help');
    assert.strictEqual(out.attrs['aria-live'], 'polite');
    /* saving again with the field right removes it too */
    await submit(f);
    field.value = '192.168.11.1/24';
    await submit(f);
    assert(!lines().length && !('aria-invalid' in field.attrs) && f.posts().length === 1);

    /* the message under the button goes with the field error, another message stays */
    field.value = '<b>x';
    await submit(f);
    f.fireDoc('input', field);
    assert(out.textContent === '' && out.className === 'msg', 'form message removed with the field error');
    await submit(f);
    out.textContent = 'Something else.';
    f.fireDoc('input', field);
    assert(!lines().length && out.textContent === 'Something else.', 'another message stays');

    /* only the field's own help is skipped, not a hint that heads what follows */
    for (const own of [false, true]) {
      f = await fixture(fbase);
      const fld = f.els['net1-address'], mine = Object.assign(f.doc.createElement('p'), {tagName: 'P', className: 'hint', id: 'own-help'}),
        title = Object.assign(f.doc.createElement('p'), {tagName: 'P', className: 'hint', id: 'next-title'});
      const b = wrap(f, 'net1-address', ...(own ? [small(f), mine, title] : [title]));
      if (own) fld.setAttribute('aria-describedby', 'own-help');
      fld.value = '<b>x';
      await submit(f);
      const kids = b.children.filter(c => !c.isText);
      assert.strictEqual(kids[kids.length - 2].className, 'field-err', 'before the next title');
      assert.strictEqual(kids[kids.length - 1], title);
    }

    /* a device error naming a field */
    f = await fixture(fbase, {reply: 'ERROR: ADDRESS1 overlaps the LAN'});
    const b2 = wrap(f, 'net1-address');
    await submit(f);
    assert.strictEqual(b2.children.filter(c => !c.isText).length, 2);
    assert.strictEqual(b2.children.filter(c => !c.isText)[1].textContent, 'ADDRESS1 overlaps the LAN');
    assert.strictEqual(f.els['net1-address'].attrs['aria-invalid'], 'true');
    assert(!('aria-describedby' in f.els['net2-address'].attrs));
    /* one that names no field stays in the form message only */
    f = await fixture(fbase, {reply: 'ERROR: COUNT must be 1-7'});
    await submit(f);
    assert.strictEqual(f.els['setup-msg'].textContent, 'COUNT must be 1-7');
    assert(!Object.values(f.els).some(e => e.attrs && e.attrs['aria-invalid']));

    /* a module other than the setup form, with the field in a row with its button */
    f = await fixture(fbase);
    const row = wrap(f, 'rescue-addr'), pane2 = f.doc.createElement('div');
    row.className = 'inline';
    pane2.children = [row];
    pane2.insertBefore = c => pane2.children.push(c);
    row.parentNode = pane2; row.nextSibling = null; row.nextElementSibling = null;
    f.els['rescue-addr'].value = '1.2.3';
    await f.els['rescue-save'].listeners.click();
    assert.strictEqual(pane2.children.length, 2);
    assert.strictEqual(pane2.children[1].id, 'rescue-addr-err');
    assert.strictEqual(f.els['rescue-addr'].attrs['aria-describedby'], 'rescue-addr-err');

    /* another control of the same form solves it: network off, another mode */
    f = await fixture(fbase);
    const bad = f.els['net1-address'], off = f.doc.createElement('input'), mode = f.doc.createElement('input'),
      text = f.doc.createElement('input'), area = f.doc.createElement('textarea'), elsewhere = f.doc.createElement('input');
    off.tagName = mode.tagName = text.tagName = elsewhere.tagName = bad.tagName = 'INPUT';
    off.type = 'checkbox'; mode.type = 'radio'; area.tagName = 'TEXTAREA';
    const form = f.doc.createElement('form'), card = bad.closest;
    form.children = [bad, off, mode, text, area];
    bad.closest = sel => sel === 'form' ? form : card(sel);
    const shown = () => bad.attrs['aria-invalid'] === 'true';
    bad.value = 'x';
    for (const [type, target] of [['input', off], ['change', off], ['change', mode], ['input', text], ['input', area]]) {
      await submit(f);
      assert(shown());
      f.fireDoc(type, target);
      assert(!shown() && !('aria-describedby' in bad.attrs) && f.els['setup-msg'].attrs['aria-live'] === 'polite', type + ' of another control');
    }
    await submit(f);
    f.fireDoc('input', elsewhere);
    assert(shown(), 'a control of another form leaves it');
    /* the change of a text box comes when it loses the focus, moved by the error itself */
    for (const target of [text, area, bad]) f.fireDoc('change', target);
    assert(shown(), 'it does not go away by itself');

    /* WireGuard: the client checks, then the device errors */
    const WK = 'YrZ7dX/8XFcP54QatyBWLDXipzhGnLWtvf1iPwG9bCA=';
    const wgForm = async (values, o) => {
      const g = await fixture(withWg({}), o);
      const all = Object.assign({'wg-address': '10.8.0.30/24', 'wg-peer': WK, 'wg-endpoint': 'br.example'}, values);
      for (const id in all) { if (id === 'wg-wss' || id === 'wg-enabled') g.els[id].checked = all[id]; else g.els[id].value = all[id]; }
      await g.els['wg-form'].listeners.submit({preventDefault() {}});
      return g;
    };
    const marked = g => Object.keys(g.els).filter(id => g.els[id] && g.els[id].attrs && g.els[id].attrs['aria-invalid']);
    for (const [values, id] of [[{'wg-address': '10.8.0.30'}, 'wg-address'], [{'wg-peer': 'short'}, 'wg-peer'], [{'wg-endpoint': 'a b'}, 'wg-endpoint'],
        [{'wg-port': '0'}, 'wg-port'], [{'wg-keepalive': '4000'}, 'wg-keepalive'], [{'wg-psk': 'short'}, 'wg-psk'], [{'wg-watchdog': '3'}, 'wg-watchdog'],
        [{'wg-dns': 'dns'}, 'wg-dns'], [{'wg-enabled': true, 'wg-endpoint': ''}, 'wg-endpoint'], [{'wg-wss': true, 'wg-wss-path': 'x'}, 'wg-wss-path'],
        [{'wg-wss': true, 'wg-wss-name': 'a b'}, 'wg-wss-name'], [{'wg-wss': true, 'wg-wss-key': 'ab'}, 'wg-wss-key']]) {
      f = await wgForm(values);
      assert.deepStrictEqual(marked(f), [id]);
      assert.strictEqual(f.els[id].attrs['aria-describedby'], id + '-err');
      assert(f.els['wg-msg'].textContent && f.posts().length === 0);
    }
    /* a hidden field cannot show its error */
    f = await wgForm({'wg-wss': false, 'wg-wss-key': 'ab'});
    assert.deepStrictEqual(marked(f), []);
    assert(/Server TLS key/.test(f.els['wg-msg'].textContent));
    for (const [error, id] of [['address must be IPv4/prefix', 'wg-address'], ['peer public key must be a WireGuard key', 'wg-peer'],
        ['endpoint must be a host name', 'wg-endpoint'], ['port must be 1-65535', 'wg-port'], ['keepalive must be 0-3600 seconds', 'wg-keepalive'],
        ['preshared key must be 44 base64 characters', 'wg-psk'], ['WATCHDOG must be 0 (off)', 'wg-watchdog'], ['DNS must be an IPv4 address', 'wg-dns'],
        ['WSS path must start with /', 'wg-wss-path'], ['WSS needs a path', 'wg-wss-path'], ['WSS TLS name must be a host name', 'wg-wss-name'],
        ["WSS key must be the server's key", 'wg-wss-key'], ["WSS needs the server's Ed25519 key", 'wg-wss-key'], ['saving to flash failed', null]]) {
      f = await wgForm({'wg-wss': true, 'wg-wss-key': 'a'.repeat(64)}, {reply: 'ERROR: ' + error});
      assert.deepStrictEqual(marked(f), id ? [id] : [], error);
      assert.strictEqual(f.els['wg-msg'].textContent, error);
    }
  }
  /* BU139: a save carries the revision of the settings the page was filled from */
  {
    let rev = 'aaaa0002';
    const grab = {'/system.js': src => src.replace('init: function (P) {', 'init: function (P) { globalThis.testP = P;')};
    const o = {modPatch: grab, json: {'/device_state.html': () => ({uptime: 100, settings_rev: rev})}};
    const s = await fixture(Object.assign({}, base, {settings_rev: 'aaaa0001', device_name: 'x'}), o);
    const tick = () => new Promise(r => setImmediate(r));
    const sent = () => s.posts().pop().options.headers['X-Settings-Rev'];
    const act = a => s.ctx.testP.post('/system_apply.html', new URLSearchParams({ACTION: a}));
    assert.strictEqual(await act('name'), 'OK'); assert.strictEqual(sent(), 'aaaa0001');
    await tick();
    const both = [act('time'), act('log')];	/* the second waits for the revision of the first */
    await Promise.all(both); await tick();
    assert.deepStrictEqual(s.posts().slice(-2).map(c => c.options.headers['X-Settings-Rev']), ['aaaa0002', 'aaaa0002']);
    for (const a of ['reboot', 'diag', 'trace', 'counters', 'factory']) { await act(a); assert.strictEqual(sent(), undefined, a); }
    await s.ctx.testP.post('/firmware_apply.html?ACTION=check', 'x'); assert.strictEqual(sent(), undefined);
    o.reply = 'ERROR: the settings changed since this page was loaded: reload the page, then make the change again';
    rev = 'aaaa0003';
    assert(s.els['session-banner'].hidden !== false || !s.els['session-text'].textContent.includes('changed on the device'));
    await act('name'); await tick();
    assert(!s.els['session-banner'].hidden && /changed on the device.*reload the page/.test(s.els['session-text'].textContent));
    assert.strictEqual(s.els['session-reload'].textContent, 'Reload');
    await act('name'); assert.strictEqual(sent(), 'aaaa0002', 'after a refusal the page stays on its old revision');
    /* a save without an answer: said so, the revision read again, and a revision changed
     * meanwhile is taken only when the user says so */
    for (const stored of [true, false, null]) {	/* null: the revision cannot be read either */
      let drev = 'bbbb0001', down = false, lose = false;
      const confirms = [];
      const lost = {modPatch: grab, confirms, json: {'/device_state.html': () => { if (down) throw new TypeError('Failed to fetch'); return {uptime: 100, settings_rev: drev}; }},
        postFail: () => lose ? new TypeError('Failed to fetch') : null};
      const u = await fixture(Object.assign({}, base, {settings_rev: 'bbbb0001', device_name: 'x'}), lost);
      const send = () => u.ctx.testP.post('/system_apply.html', new URLSearchParams({ACTION: 'name'}));
      const last = () => u.posts().pop().options.headers['X-Settings-Rev'];
      const banner = () => u.els['session-banner'].hidden ? '' : u.els['session-text'].textContent;
      lose = true;
      if (stored) drev = 'bbbb0002';
      down = stored === null;
      await assert.rejects(send(), /Failed to fetch/); await tick(); await tick();
      assert(/not confirmed/.test(banner()), 'the lost answer is told');
      assert(stored === null ? /could not be read/.test(banner()) : stored ? /have changed.*someone else/.test(banner()) : /have not changed/.test(banner()), banner());
      assert.strictEqual(u.loc.reloads, 0);
      lose = false;
      if (stored === null) {
        assert(/^ERROR: Not saved: the device does not answer/.test(await send()));
        assert.strictEqual(u.posts().length, 1, 'nothing sent without the revision');
        down = false; drev = 'bbbb0002';
      }
      if (stored !== false) {
        lost.confirm = false;
        assert.strictEqual(await send(), 'ERROR: Not saved.');
        assert.strictEqual(u.posts().length, 1, 'a change on the device is not taken in silence');
        lost.confirm = true;
      }
      const asked = confirms.length;
      assert.strictEqual(await send(), 'OK'); await tick(); await tick();
      assert.strictEqual(last(), stored === false ? 'bbbb0001' : 'bbbb0002');
      assert.strictEqual(confirms.length, stored === false ? 0 : asked + 1);
      assert.strictEqual(banner(), '', 'gone after a confirmed save');
    }
    /* answered, but the new revision could not be read: the next save asks, it is not refused */
    {
      let drev = 'cccc0001', down = true;
      const confirms = [];
      const u = await fixture(Object.assign({}, base, {settings_rev: 'cccc0001', device_name: 'x'}),
        {modPatch: grab, confirms, json: {'/device_state.html': () => { if (down) throw new TypeError('Failed to fetch'); return {uptime: 100, settings_rev: drev}; }}});
      const send = () => u.ctx.testP.post('/system_apply.html', new URLSearchParams({ACTION: 'name'}));
      assert.strictEqual(await send(), 'OK'); await tick(); await tick();
      down = false; drev = 'cccc0002';
      assert.strictEqual(await send(), 'OK');
      assert.strictEqual(confirms.length, 1);
      assert.strictEqual(u.posts().pop().options.headers['X-Settings-Rev'], 'cccc0002');
    }
    const n = await fixture(Object.assign({}, base, {device_name: 'x'}), {modPatch: grab});
    await n.ctx.testP.post('/system_apply.html', new URLSearchParams({ACTION: 'name'})); assert.strictEqual(n.posts()[0].options.headers['X-Settings-Rev'], undefined);
    /* group commands and Sync are not saves: no revision, so a change made elsewhere cannot refuse them */
    const c = await fixture(Object.assign({}, base, {settings_rev: 'dddd0001'}), {modPatch: grab});
    for (const body of [{COMMAND: 'restart', MAC: '02:00:00:00:00:02'}, {SYNC: '1'}, {ROLE: 'off'}]) await c.ctx.testP.post('/group_apply.html', new URLSearchParams(body));
    assert.deepStrictEqual(c.posts().map(p => p.options.headers && p.options.headers['X-Settings-Rev']), [undefined, undefined, 'dddd0001']);
  }
  console.log('PASS: field errors next to the field (text, ARIA, removal, device errors)');

  console.log('PASS: channel occupancy, port forwarding, static routes and LED cards (night setting, LED functions)');
  console.log('PASS: Group tab (group.js loaded with the tab, banners and save confirmation on a member, role, passphrase shown, generated, copied and checked, what the controller shares and a member accepts, state, devices heard with their data and commands)');
  console.log('PASS: status rendering, mode, scan parsing and selection, tabs and collapsible panes (defaults, remembered state, links, attention, validation), client limits, Internet (cable/Wi-Fi) and networks (NAT/bridge) setup, admin, WireGuard and startup script validation, POST fields, system actions');
  /* "Whole group" in the Wi-Fi clients card */
  {
    const tick = () => new Promise(r => setImmediate(r)), flush = async () => { for (let i = 0; i < 4; i++) await tick(); };
    const mem = init => { const kept = Object.assign({}, init); return {kept, getItem: k => k in kept ? kept[k] : null, setItem: (k, v) => { kept[k] = String(v); }}; };
    const sta = (mac, more) => Object.assign({mac, network: 1, ssid: 'Home', ip: '', name: '', rssi: -50, connected: 61, idle: 0, tx: 0, rx: 0, tx_total: 0, rx_total: 0}, more);
    const here = sta('02:11:00:00:00:01', {name: 'laptop'}), moved = sta('02:11:00:00:00:02', {name: 'phone'});
    const far = (mac, node, more) => Object.assign({mac, node, self: false, network: 2, ssid: 'Guest', ip: '192.168.20.9', name: '', rssi: -60, connected: 620, idle: 3}, more);
    const self = {name: 'repeater-a', mac: '02:00:00:00:00:01', self: true, state: 'ok', age: 0};
    const peer = (name, n, state) => ({name, mac: '02:00:00:00:00:0' + n, self: false, state, age: 4});
    const answer = {error: '', group: true, complete: true, nodes: [self, peer('repeater-b', 2, 'ok')], clients: [
      {mac: here.mac, node: self.mac, self: true}, far(moved.mac.toUpperCase(), '02:00:00:00:00:02', {name: 'phone'}),
      far('02:11:00:00:00:03', '02:00:00:00:00:02', {name: '<img src=x onerror=alert(1)>', ssid: '<b>Guest</b>'})]};
    const o = {json: {'/clients.html': () => ({clients: [here, moved]}), '/group_clients.html': () => o.group()}, group: () => answer};
    const member = Object.assign({}, base, {group_role: 'controller'});
    const load = async f => { f.els['refresh-now'].listeners.click(); await flush(); };
    const flip = async (f, on) => { const box = f.els['cl-group']; box.checked = on; box.listeners.change.call(box); await flush(); };
    const rows = f => f.els['cl-list'].children;
    const text = e => e.textContent + (e.children || []).map(text).join('|');
    const asked = f => f.calls.filter(c => c.url.startsWith('/group_clients.html')).length;

    /* back on the browser tab: the sequence of "Refresh now", once, after half an interval away */
    {
      let clock = 1000000;
      const timed = async (every, more) => {
        const f = await fixture(member, Object.assign({storage: mem({clGroup: '1', refreshEvery: every}), manualTimers: true}, o, more));
        f.ctx.Date = class extends Date { static now() { return clock; } };
        f.fire(); await flush();
        return f;
      };
      const pages = f => ['/device_state', '/clients', '/group_clients', '/wifi_state'].map(p => f.calls.filter(c => c.url.startsWith(p + '.html')).length);
      const gained = (f, from) => pages(f).map((n, i) => n - from[i]);
      const see = (f, hidden) => { f.doc.hidden = hidden; f.fireDoc('visibilitychange'); };
      const back = async (f, away) => { const from = pages(f); see(f, true); clock += away; assert.deepStrictEqual(gained(f, from), [0, 0, 0, 0], 'nothing while hidden'); see(f, false); f.fire(); await flush(); return gained(f, from); };
      let f = await timed('30');
      assert.deepStrictEqual(await back(f, 600000), [1, 1, 1, 1], 'after a long absence: one round, the whole group too');
      assert.deepStrictEqual(await back(f, 14999), [0, 0, 0, 0], 'a short absence');
      assert.deepStrictEqual(await back(f, 15000), [1, 1, 1, 1], 'half the interval is enough');
      assert.deepStrictEqual(await back(f, 1000), [0, 0, 0, 0], 'a second return just after');
      let from = pages(f); see(f, false); f.fire(); await flush();
      assert.deepStrictEqual(gained(f, from), [0, 0, 0, 0], 'visible without having been hidden');
      see(f, true); clock += 60000; see(f, false); from = pages(f); see(f, true); f.fire(); await flush();
      assert.deepStrictEqual(gained(f, from), [0, 0, 0, 0], 'hidden again at once: the later requests are dropped');
      await f.tab('system'); f.fire(); await flush();
      assert.deepStrictEqual(await back(f, 600000), [0, 0, 0, 0], 'another view open');
      f = await timed('0');
      assert.deepStrictEqual(await back(f, 600000), [0, 0, 0, 0], 'auto-refresh off');
    }

    let f = await fixture(Object.assign({}, base, {group_role: 'off'}), Object.assign({storage: mem({clGroup: '1'})}, o));
    await load(f);
    assert(f.els['cl-group-row'].hidden && f.els['cl-group-note'].hidden, 'no switch outside a group');
    assert.strictEqual(asked(f), 0, 'and no new request');
    assert.strictEqual(rows(f).length, 2); assert.strictEqual(f.els['h-clients'].textContent, 'Wi-Fi clients (2)');
    assert(!text(rows(f)[0]).includes('this device'));

    const st = mem({});
    f = await fixture(member, Object.assign({storage: st}, o)); await load(f);
    assert(!f.els['cl-group-row'].hidden && !f.els['cl-group'].checked, 'off the first time');
    assert.strictEqual(asked(f), 0);
    await flip(f, true);
    assert.strictEqual(st.kept.clGroup, '1');
    assert.strictEqual(asked(f), 1);
    assert.strictEqual(rows(f).length, 3, 'a client the group moved is not listed twice');
    assert.deepStrictEqual(rows(f).map(r => r.className || ''), ['', 'remote', 'remote']);
    assert(text(rows(f)[0]).includes('this device') && text(rows(f)[1]).includes('on repeater-b') && text(rows(f)[1]).includes(moved.mac.toUpperCase()));
    assert(text(rows(f)[2]).includes('<img src=x onerror=alert(1)>') && text(rows(f)[2]).includes('<b>Guest</b>'), 'as text');
    assert(!/innerHTML[^;]*(c\.|r\.on|\.name|ssid)/.test(code), 'no text of a peer goes through innerHTML');
    assert.strictEqual(rows(f)[1].children[6].children.length, 0, 'no actions on a remote row');
    assert.strictEqual(f.els['h-clients'].textContent, 'Wi-Fi clients (1 here, 3 in the group)');
    assert(f.els['cl-group-note'].hidden);
    await flip(f, false);
    assert.strictEqual(st.kept.clGroup, '0'); assert.strictEqual(rows(f).length, 2); assert.strictEqual(f.els['h-clients'].textContent, 'Wi-Fi clients (2)');

    f = await fixture(member, Object.assign({storage: mem({clGroup: '1'})}, o));
    assert(f.els['cl-group'].checked, 'the choice is remembered');
    o.group = () => Object.assign({}, answer, {nodes: [self, peer('repeater-b', 2, 'stale'), peer('repeater-c', 3, 'no_data')]});
    await load(f);
    assert.strictEqual(f.els['cl-group-note'].textContent, 'repeater-b: client list out of date. repeater-c: client list not available.');
    assert(!f.els['cl-group-note'].hidden);
    assert.strictEqual(rows(f).length, 3, 'a stale device does not take a client that is here');
    for (const failing of [() => { throw new Error('timeout'); }, () => ({error: 'busy'})]) {
      o.group = failing; await load(f);
      assert.strictEqual(rows(f).length, 2, 'the local clients stay'); assert(/only this device/.test(f.els['cl-group-note'].textContent) && !f.els['cl-group-note'].hidden);
      assert.strictEqual(f.els['h-clients'].textContent, 'Wi-Fi clients (2)');
    }
    f = await fixture(member, Object.assign({}, o, {storage: {getItem() { throw new Error('denied'); }, setItem() { throw new Error('denied'); }}}));
    o.group = () => answer; await flip(f, true); await load(f);
    assert.strictEqual(rows(f).length, 3, 'works without storage');

    /* repeaters in a chain: the translated rows of this device's list */
    const nodeB = Object.assign(peer('repeater-b', 2, 'ok'), {mac: '00:11:22:00:00:02'});
    const phone = '0a:33:44:aa:bb:cc';
    const locals = ['02:11:22:00:00:02' /* repeater-b itself */, '02:11:22:AA:BB:CC' /* its client */,
      '02:11:22:01:02:03' /* wired on it */, '02:11:22:aa:bb:cd' /* same prefix */, '06:55:66:aa:bb:cc' /* same end */];
    const group = state => ({error: '', group: true, complete: true, nodes: [self, Object.assign({}, nodeB, {state})],
      clients: [far(phone, nodeB.mac, {name: 'phone'})]});
    const chain = {json: {'/clients.html': () => ({clients: locals.map(m => sta(m, {}))}), '/group_clients.html': () => chain.group()}, group: () => group('ok')};
    f = await fixture(member, Object.assign({storage: mem({clGroup: '1'})}, chain)); await load(f);
    assert.strictEqual(rows(f).length, 4);
    assert(text(rows(f)[0]).includes('02:11:22:01:02:03') && text(rows(f)[1]).includes('02:11:22:aa:bb:cd') && text(rows(f)[2]).includes('06:55:66:aa:bb:cc'));
    assert(text(rows(f)[3]).includes(phone) && text(rows(f)[3]).includes('on repeater-b'));
    assert.strictEqual(f.els['h-clients'].textContent, 'Wi-Fi clients (3 here, 4 in the group)');
    await flip(f, false);
    assert.strictEqual(rows(f).length, 5, 'this device alone: the list as it is');
    chain.group = () => group('stale'); await flip(f, true); await load(f);
    assert.strictEqual(rows(f).length, 6, 'no recent list of the other device: nothing is hidden');
  }
  console.log('PASS: Whole group switch (hidden outside a group, off at first, remembered, remote rows, moved client, warnings, failed request)');

  /* API tokens in System */
  {
    const tick = () => new Promise(r => setImmediate(r)), flush = async () => { for (let i = 0; i < 6; i++) await tick(); };
    let names = ['nas'], rev = 1, fail = '';
    const confirms = [];
    const o = {confirms, json: {'/device_state.html': () => ({settings_rev: 'rev' + rev})}, reply: (url, opt) => {
      if (url !== '/token_apply.html') return 'OK';
      const a = opt.body.get('ACTION'), n = opt.body.get('NAME');
      if (a === 'status') return JSON.stringify({max: 3, tokens: names});
      if (fail) return JSON.stringify({error: fail});
      rev++;
      if (a === 'revoke') { names = names.filter(x => x !== n); return '{"ok":true}'; }
      names = names.concat(n); return '{"ok":true,"token":"0123456789abcdef0123456789abcdef"}';
    }};
    const f = await fixture(Object.assign({}, base, {admin_password_set: 1, settings_rev: 'rev1'}), o);
    const sent = () => f.posts().filter(c => c.url === '/token_apply.html');
    const listed = () => f.els['token-list'].children.map(li => li.children.length ? li.children[0].textContent : li.textContent);
    const create = async name => { f.els['token-name'].value = name; f.els['token-form'].listeners.submit({preventDefault() {}}); await flush(); };
    assert.strictEqual(sent().length, 0, 'nothing asked while the card is closed');
    f.toggle('h-token'); await flush();
    assert.deepStrictEqual(listed(), ['nas']); assert(!f.els['token-form'].hidden && f.els['token-nopass'].hidden);
    assert.strictEqual(sent()[0].options.headers['X-Settings-Rev'], undefined, 'status is not a save');
    await create('bad;name'); assert.strictEqual(sent().length, 1); assert(/^Name:/.test(f.els['token-msg'].textContent));
    await create('  Home Assistant ');
    assert.strictEqual(sent()[1].options.body.get('NAME'), 'Home Assistant');
    assert.strictEqual(sent()[1].options.headers['X-Settings-Rev'], 'rev1');
    assert(!f.els['token-new'].hidden); assert.strictEqual(f.els['token-value'].textContent, '0123456789abcdef0123456789abcdef');
    f.els['token-copy'].listeners.click(); assert.deepStrictEqual(f.copied, ['copy']); assert.strictEqual(f.els['token-msg'].textContent, 'Token copied.');
    f.els['token-done'].listeners.click(); assert(f.els['token-new'].hidden && !f.els['token-value'].textContent);
    await create('third');
    assert.strictEqual(sent().filter(c => c.options.body.get('ACTION') === 'generate')[1].options.headers['X-Settings-Rev'], 'rev2', 'revision read again after generate');
    assert.deepStrictEqual(listed(), ['nas', 'Home Assistant', 'third']);
    assert(f.els['token-create'].disabled && /revoke one/.test(f.els['token-hint'].textContent));
    const before = sent().length; await create('fourth'); assert.strictEqual(sent().length, before, 'no fourth');
    const revoke = async i => { f.els['token-list'].children[i].children[1].listeners.click(); await flush(); };
    o.confirm = false; await revoke(0); assert.strictEqual(sent().length, before, 'not confirmed');
    o.confirm = true; await revoke(2);
    assert(/third/.test(confirms[confirms.length - 1]));
    assert(f.els['token-new'].hidden && !f.els['token-value'].textContent, 'the value of a revoked token goes');
    assert.deepStrictEqual(listed(), ['nas', 'Home Assistant']); assert(!f.els['token-create'].disabled);
    fail = 'a token with this name already exists'; await create('nas');
    assert.strictEqual(f.els['token-msg'].textContent, 'Could not create the token: a token with this name already exists');
    assert.strictEqual(sent().filter(c => c.options.body.get('ACTION') === 'generate').pop().options.headers['X-Settings-Rev'], 'rev4', 'revision read again after revoke');
    /* leaving the System tab drops a value that was not dismissed with Done */
    fail = ''; names = []; await f.tab('system'); f.toggle('h-token'); f.toggle('h-token'); await flush();
    await create('left'); assert(!f.els['token-new'].hidden && f.els['token-value'].textContent);
    await f.tab('status'); await f.tab('system');
    assert(f.els['token-new'].hidden && !f.els['token-value'].textContent, 'the value does not come back with the tab');
    f.toggle('h-token'); assert(f.els['token-new'].hidden);

    const open = await fixture(base, {reply: () => '{"max":3,"tokens":[]}'});
    open.toggle('h-token'); await flush();
    assert(open.els['token-form'].hidden && !open.els['token-nopass'].hidden, 'no admin password: an explanation instead of the form');
    assert.strictEqual(open.els['token-list'].children[0].textContent, 'No tokens.');
  }
  console.log('PASS: API tokens (list, creation, copy, limit of 3, revoke, device errors, settings revision, no admin password)');

  /* Unsaved changes: the browser asks before leaving only with them, never during a save or an upload */
  {
    let answer = 'OK';
    const f = await fixture(Object.assign({}, fbase, {admin_password_set: 1}), {reply: () => answer}), el = f.els, flush = () => new Promise(r => setImmediate(r));
    const type = (id, value, ev = 'input') => { el[id].value = value; f.fireDoc(ev, el[id]); };
    const press = id => { f.fireDoc('click', el[id]); return el[id].listeners.click(); };
    assert(!f.warns(), 'nothing changed');
    type('log-filter', 'x'); type('diag-host', 'example.org'); assert(!f.warns(), 'fields that are no settings');

    /* a card saved by its own button */
    type('tz-offset', '60', 'change'); el['time-server'].value = 'pool.ntp.org'; assert(f.warns(), 'an edited setting');
    answer = 'ERROR: no'; await press('tz-save'); await flush(); assert(f.warns(), 'a refused save keeps the change');
    let done; answer = new Promise(r => { done = r; });
    let saving = press('tz-save'); await flush(); assert(f.warns(), 'asked while saving');
    type('telnet-mode', '1', 'change');
    done('OK'); await saving; await flush();
    assert(f.warns(), 'a field of another card, edited meanwhile, is still unsaved');
    answer = 'OK'; await press('telnet-save'); await flush(); assert(!f.warns(), 'all saved');

    /* the networks card: its button tells */
    const ssid = el['net1-ssid'].value, typeNet = v => { el['net1-ssid'].value = v; el['setup-form'].listeners.input({target: el['net1-ssid']}); };
    typeNet('Other'); assert(!el.apply.disabled && f.warns(), 'a changed network');
    typeNet(ssid); assert(el.apply.disabled && !f.warns(), 'put back');

    /* a list kept in the page, and an add form closed with Cancel */
    type('dv-mac', '02:11:22:33:44:55'); assert(f.warns()); f.fireDoc('click', el['dv-cancel']); assert(!f.warns(), 'Cancel drops what was typed');
    el['dv-mac'].value = '02:11:22:33:44:55'; el['dv-scope'].value = 'all'; el['dv-access'].value = 'block';
    press('dv-add'); assert(f.warns(), 'a device added to the list and not saved');
    await press('dv-save'); await flush(); assert(!f.warns(), 'list saved');

    /* a firmware upload */
    type('tz-offset', '120', 'change'); await press('tz-save'); await flush();
    type('radio-power', '50', 'change'); assert(f.warns());
    answer = new Promise(r => { done = r; });
    el['fw-file'].files = [{name: 'x.img', size: 900000}];
    saving = press('fw-check'); await flush(); await flush();
    assert(f.posts().some(c => c.url.startsWith('/firmware_apply.html')) && f.warns(), 'asked while uploading');
    done('OK'); await saving; await flush(); assert(f.warns(), 'the upload saves no setting');
  }
  /* leaving while something would be lost, and after the page's own reloads */
  {
    const flush = () => new Promise(r => setImmediate(r)), admin = Object.assign({}, fbase, {admin_password_set: 1});
    let f, seen = [], gone = 0;
    const uptime = () => { seen.push(f.warns()); if (gone-- > 0) throw new TypeError('offline'); return {uptime: 100}; };
    const opts = {json: {'/device_state.html': uptime}};

    /* a test in RAM: asked until the request reaches the device, answered or seen going away */
    for (const lost of [false, true]) {
      f = await fixture(admin, Object.assign({postFail: () => lost && Object.assign(new Error('x'), {name: 'TypeError'})}, opts));
      seen = []; gone = 0;
      if (lost) opts.json['/device_state.html'] = () => { seen.push(f.warns()); return seen.length === 2 ? Promise.reject(new TypeError('offline')) : {uptime: 100}; };
      f.els['fw-file'].files = [{name: 'x.img', size: 900000}];
      await f.els['fw-test'].listeners.click(); await flush(); await flush();
      assert(seen.length > 2 && seen[0], 'asked while the image is being sent');
      assert.strictEqual(seen[seen.length - 1], false, 'not while waiting for the restart the device has started');
      if (lost) assert(seen[1], 'asked until the device is seen going away');
    }

    /* the page's own reload */
    f = await fixture(admin);
    f.fireDoc('input', {id: 'tz-offset'}); assert(f.warns());
    f.els['session-reload'].listeners.click(); assert.strictEqual(f.loc.reloads, 1); assert(!f.warns(), 'not for the reload of the page itself');

    /* both Save buttons of the group send the whole choice */
    for (const button of ['grp-save', 'grp-share-save']) {
      f = await fixture(admin);
      await f.tab('group'); f.els['grp-role'].value = 'off';
      ['grp-role', 'grp-c-wifi', 'grp-a-wifi', 'grp-restart-when'].forEach(id => f.fireDoc('change', {id}));
      f.fireDoc('click', f.els[button]); await f.els[button].listeners.click(); await flush();
      assert(f.posts().some(c => c.url === '/group_apply.html'));
      assert(!f.warns(), button + ' leaves nothing unsaved');
    }

    /* the networks saved with a restart, the page staying open at the old address */
    f = await fixture(admin, {json: {'/device_state.html': () => ({uptime: 100})}});
    f.els['net1-address'].value = '192.168.12.1/24'; f.els['setup-form'].listeners.input({target: f.els['net1-address']}); assert(f.warns());
    await f.els['setup-form'].listeners.submit({preventDefault() {}}); await flush(); await flush();
    assert(f.posts().some(c => c.url === '/setup_apply.html') && !f.loc.reloads);
    assert(!f.warns() && f.els.apply.disabled, 'saved: nothing left to lose');

    /* settings of network 1 that the next save clears are no change of the user */
    const nets = fnets.map(x => Object.assign({}, x));
    nets[0] = Object.assign({}, nets[0], {internet: 0, reach: 'lan'});
    nets[1] = {id: 2, enabled: 1, ssid: 'lab', security: 'open', isolate: 0, type: 'nat', address: '10.0.2.1/24', reach: '', internet: 1, via: 'wan'};
    f = await fixture(Object.assign({}, admin, {mode: 'router', networks: nets}));
    assert(!f.els.apply.disabled && !f.warns(), 'nothing edited');

    /* the device list changed on the device by others, and read again by a refresh */
    const timers = [], nas = {mac: '02:11:22:33:44:55', name: 'nas', acc: ''};
    let now = Object.assign({}, admin, {devices: [nas]}), reads = 0;
    f = await fixture(now, {intervals: timers, json: {'/wifi_state.html': () => { reads++; return now; }}});
    await f.tab('network'); assert(!f.warns());
    await f.tab('status'); now = Object.assign({}, admin, {devices: []});
    const before = reads;
    timers.filter(x => /refresh\(\)/.test(String(x))).forEach(x => x()); await flush(); await flush();
    assert(reads > before && !f.warns(), 'the list was not edited here');
  }
  assert(/<p id="scan-msg"[^>]*role="status"/.test(page) && /<p id="session-banner"[^>]*role="alert"/.test(page), 'messages announced by screen readers');
  console.log('PASS: unsaved changes (asked only when something would be lost), messages for screen readers');
})().catch(e => { console.error(e); process.exitCode = 1; });
