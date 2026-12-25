/* Traffic rules (a pane of the Network tab) of the main page (websrc/web/index.html + index.js + firewall.js) in a fake DOM:
 * firewall.js is loaded only on the first opening of the pane; rendering, summaries, the
 * RULES body sent to /fw_apply.html and the client-side checks of include/fw_rules.h.
 * Usage: node tools/firewall_ui_test.js ra305x_ap_adv/ra305x_router/websrc/web/index.html */
const fs = require('fs'), vm = require('vm'), assert = require('assert'), path = require('path');
const page = fs.readFileSync(process.argv[2], 'utf8');
const dir = path.dirname(process.argv[2]);
const indexJs = fs.readFileSync(path.join(dir, 'index.js'), 'utf8'), firewallJs = fs.readFileSync(path.join(dir, 'firewall.js'), 'utf8');
const ids = [...page.matchAll(/id="([^"]+)"/g)].map(m => m[1]);
/* elements with the hidden attribute in the markup start hidden */
const hiddenIds = new Set([...page.matchAll(/<[^>]*\sid="([^"]+)"[^>]*>/g)].filter(m => /\shidden[\s>]/.test(m[0])).map(m => m[1]));
const tabNames = [...page.matchAll(/data-tab="([^"]+)"/g)].map(m => m[1]);
/* cards are panes (<details class="pane" [open]><summary><h2 id>): each pane and, for each id,
 * its innermost pane and its tab, for a fake closest() */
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

function element(tag, id) {
  const el = {tagName: String(tag).toUpperCase(), id: id || '', value: '', hidden: false, disabled: false, checked: false, className: '', type: '',
    style: {}, attrs: {}, children: [], listeners: {}, focused: false, parentNode: null,
    appendChild(c) { this.children.push(c); c.parentNode = this; return c; },
    removeChild(c) { this.children = this.children.filter(x => x !== c); c.parentNode = null; return c; },
    addEventListener(name, fn) { this.listeners[name] = fn; },
    setAttribute(k, v) { this.attrs[k] = String(v); }, getAttribute(k) { return k in this.attrs ? this.attrs[k] : null; }, removeAttribute(k) { delete this.attrs[k]; },
    focus() { this.focused = true; }};
  Object.defineProperty(el, 'textContent', {get() { return el._text || ''; }, set(v) { el._text = String(v); if (v === '') el.children = []; }});
  return el;
}
/* every descendant with an id, for elements the page builds */
function walk(el, out = {}) { (el.children || []).forEach(c => { if (c.id) out[c.id] = c; walk(c, out); }); return out; }

const sample = {max: 24, time_known: 1, time: '14:05', weekday: 3,
  networks: [{id: 1, nat: 1, ssid: 'Home'}, {id: 2, nat: 1, ssid: 'Guest'}, {id: 3, nat: 0, ssid: 'Kids'}, {id: 4, nat: 0, bridged: 1, ssid: 'IoT'}],
  wan: 1, wg: 0,
  rules: [
    {on: 1, name: 'Block_Guest_LAN', proto: 'tcpudp', src: 'net2', src_ip: '', src_port: '', dest: 'any', dest_ip: '10.147.0.0/16', dest_port: '',
      action: 'reject', time: '08:00-18:00', days: '12345', active: 1, status: 'applied'},
    {on: 0, name: 'Web', proto: 'tcp', src: '*', src_ip: '10.0.2.50', src_port: '', dest: 'wan', dest_ip: '', dest_port: '80', action: 'accept',
      time: '', days: '67', active: 0, status: 'off'},
    {on: 1, name: 'Night', proto: 'any', src: 'net1', src_ip: '', src_port: '', dest: 'device', dest_ip: '', dest_port: '', action: 'accept',
      time: '22:00-06:00', days: '', active: 0, status: 'outside schedule'}]};
const LINES = ['1;Block_Guest_LAN;tcpudp;net2;;;any;10.147.0.0/16;;reject;08:00-18:00;12345', '0;Web;tcp;*;10.0.2.50;;wan;;80;accept;;67', '1;Night;any;net1;;;device;;;accept;22:00-06:00;'];

async function fixture(state, opts = {}) {
  const els = {};
  ids.forEach(id => { els[id] = element('div', id); els[id].hidden = hiddenIds.has(id); });
  const radios = {cable: element('input', 'uplink-cable'), wifi: element('input', 'uplink-wifi')};
  radios.cable.value = 'cable'; radios.wifi.value = 'wifi';
  els['setup-form'].querySelector = sel => {
    if (sel === 'input[name=UPLINK]:checked') return ['cable', 'wifi'].map(k => radios[k]).find(r => r.checked) || null;
    const m = /value=(\w+)/.exec(sel); return radios[m[1]];
  };
  const paneEls = model.panes.map(p => {
    const d = p.id ? els[p.id] : element('details');
    d.open = p.open; d.summary = element('summary'); d.parentNode = els[p.tab];
    d.querySelector = sel => sel === 'summary h2' ? els[p.h2] : sel === 'summary' ? d.summary : null;
    if (!p.id) d.closest = sel => sel === '.tab' ? els[p.tab] : /details/.test(sel) ? d : null;
    return d;
  });
  Object.keys(els).forEach(id => {
    const w = model.where[id];
    els[id].closest = sel => !w ? null : sel === '.tab' ? els[w.tab] || null : /details/.test(sel) && w.pane >= 0 ? paneEls[w.pane] : null;
  });
  const reg = c => { if (c.id) els[c.id] = c; (c.children || []).forEach(reg); return c; };
  els['net-list'].appendChild = reg;
  els['scan-table'].tBodies = [element('tbody')];
  const tabs = tabNames.map(t => { const b = element('button'); b.setAttribute('data-tab', t); return b; });
  const calls = [], scripts = [], intervals = [];
  let current = JSON.parse(JSON.stringify(state)), fwFails = opts.fwFails || 0;
  const body = element('body'), docL = {};
  const context = {TextEncoder, TextDecoder, URLSearchParams, Uint8Array, AbortSignal, console, Promise, Object, Math, Date, JSON, String, Number,
    setTimeout(fn) { fn(); }, setInterval(fn, ms) { intervals.push({fn, ms}); return intervals.length; }, clearInterval() {}, clearTimeout() {},
    window: {confirm() { return opts.confirm !== false; }},
    location: {hash: opts.hash || '', reload() {}}, history: {replaceState() {}},
    document: {hidden: false, body, addEventListener(type, fn) { (docL[type] = docL[type] || []).push(fn); }, getElementById(id) { return els[id]; }, createElement(tag) { return element(tag); }, createTextNode(t) { return {textContent: t}; },
      querySelectorAll(sel) { return sel === 'nav.tabs button' ? tabs : sel === 'details.pane' ? paneEls : []; }},
    async fetch(url, options = {}) {
      calls.push({url, options});
      if (url.startsWith('/fw_rules.html') && opts.status) return {status: opts.status, async text() { return ''; }, async json() { return {}; }};
      if (url === '/fw_apply.html') {
        const reply = opts.reply || 'OK\n', rules = options.body.get('RULES');
        if (reply.startsWith('OK')) current.rules = rules ? rules.split('\n').map(l => {
          const f = l.split(';');
          return {on: +f[0], name: f[1], proto: f[2], src: f[3], src_ip: f[4], src_port: f[5], dest: f[6], dest_ip: f[7], dest_port: f[8], action: f[9], time: f[10], days: f[11], status: 'applied'};
        }) : [];
        return {status: 200, async text() { return reply; }};
      }
      if (url.startsWith('/fw_rules.html')) return {status: 200, async json() { return current; }};
      if (url.startsWith('/wifi_state.html')) return {status: 200, async json() { return wifiState; }};
      return {status: 200, async json() { return {}; }, async text() { return ''; }};
    }};
  /* <script src="/firewall.js"> appended by index.js: run it in the same page (group.js of
     the Group tab and the tab modules network.js, vpn.js, system.js and maint.js are not loaded
     here: they fail, and the tab shows its own message; they are not in f.scripts) */
  body.appendChild = function (s) {
    element('x').appendChild.call(body, s);
    if (s.src === '/group.js' || /^\/(network|vpn|system|maint)\.js$/.test(s.src)) return s.onerror && s.onerror();
    scripts.push(s.src);
    if (s.src !== '/firewall.js' || fwFails-- > 0) return s.onerror && s.onerror();
    vm.runInContext(firewallJs, context);
    s.onload();
  };
  if (opts.storage) context.localStorage = opts.storage;
  vm.createContext(context);
  vm.runInContext(indexJs, context);
  const settle = () => new Promise(r => setImmediate(r));
  await settle();
  const f = {els, calls, scripts, intervals, settle, posts: () => calls.filter(c => c.options.method === 'POST'),
    fwGets: () => calls.filter(c => c.url.startsWith('/fw_rules.html')).length,
    rows: () => walk(els['fwr-list']), body: i => calls.filter(c => c.options.method === 'POST')[i].options.body.get('RULES'),
    async tab(name) { tabs.find(b => b.getAttribute('data-tab') === name).listeners.click(); await settle(); await settle(); },
    /* a submit event of a form: the page's capture listener on the document first */
    submitEvent(id) { const ev = {target: els[id], defaultPrevented: false, preventDefault() { ev.defaultPrevented = true; }, stopImmediatePropagation() { ev.stopped = true; }}; (docL.submit || []).forEach(fn => { if (!ev.stopped) fn(ev); }); return ev; },
    rulesPane: () => els['h-fwr-rules'].closest('details.pane'),
    /* the user clicks the title of the Traffic rules pane: the browser toggles it, then "toggle" */
    async toggle() { const d = f.rulesPane(); d.summary.listeners.click(); d.open = !d.open; d.listeners.toggle(); await settle(); await settle(); },
    async open() { await f.tab('network'); if (!f.rulesPane().open) await f.toggle(); }};
  if (opts.open !== false) await f.open();
  return f;
}
const wifiState = {busy: 0, revision: 3, error: 0, saved: 1, mode: 'ap', ssid: 'Extender-A03E9C1D0E54', uplink: 'ECOSAPClient', channel: 6,
  security: 'WPA2PSK', device_security: 'open', admin_user: 'admin', admin_password_set: 1, telnet: 0, chip: 'MT7628KN', version: '1.0', build: 1700000000, uptime: 3700};
const opts = sel => sel.children.map(o => ({value: o.value, text: o.textContent, disabled: o.disabled}));
const submit = f => f.els['fwr-save'].listeners.click();
function fill(f, v) {
  for (const k of Object.keys(v)) {
    if (k === 'days') for (let d = 1; d <= 7; d++) f.els['fwr-day' + d].checked = v.days.includes(String(d));
    else f.els['fwr-' + k].value = v[k];
  }
  f.els['fwr-form'].listeners.change();
}

(async () => {
  /* Lazy loading: nothing of the traffic rules before the first opening of their pane */
  assert(!tabNames.includes('security') && !tabNames.includes('wireless'), 'no Security or Wireless tab');
  let f = await fixture(sample, {open: false});
  assert(f.calls.some(c => c.url.startsWith('/wifi_state.html')), 'the page itself loaded');
  assert.deepStrictEqual(f.scripts, []); assert.strictEqual(f.fwGets(), 0);
  assert(!f.rulesPane().open, 'closed by default');
  for (const t of tabNames) await f.tab(t);
  await f.tab('network');
  assert.deepStrictEqual(f.scripts, [], 'no tab loads firewall.js while the pane is closed'); assert.strictEqual(f.fwGets(), 0);
  await f.toggle();
  assert.deepStrictEqual(f.scripts, ['/firewall.js']); assert.strictEqual(f.fwGets(), 1);
  assert(!f.els['tab-network'].hidden && f.els['tab-status'].hidden && f.els['fwr-msg'].textContent === '');
  const fwCall = f.calls.find(c => c.url.startsWith('/fw_rules.html'));
  assert.strictEqual(fwCall.options.headers['X-Requested-With'], 'XMLHttpRequest', 'index.js fetch (session handling) is used');
  await f.toggle(); assert.strictEqual(f.fwGets(), 1, 'closing reads nothing');
  await f.toggle(); assert.strictEqual(f.fwGets(), 2, 'each opening reads the rules');
  await f.tab('status'); await f.tab('network');
  assert.deepStrictEqual(f.scripts, ['/firewall.js'], 'loaded once'); assert.strictEqual(f.fwGets(), 3, 'selecting Network with the pane open reads the rules');
  /* the Traffic rules form sits in the Network tab, whose module (network.js) cannot be loaded here: the page blocks a native submit of it */
  assert(f.submitEvent('fwr-form').defaultPrevented, 'a form of the Network tab is blocked while its module is not ready');
  /* periodic refresh (60 s) only while the pane is open on the Network tab, not while editing */
  const fwTimer = f.intervals.filter(t => t.ms === 60000);
  assert.strictEqual(fwTimer.length, 1);
  fwTimer[0].fn(); await f.settle(); assert.strictEqual(f.fwGets(), 4);
  await f.tab('status'); fwTimer[0].fn(); await f.settle(); assert.strictEqual(f.fwGets(), 4, 'other tab');
  await f.tab('network'); assert.strictEqual(f.fwGets(), 5);
  await f.toggle(); fwTimer[0].fn(); await f.settle(); assert.strictEqual(f.fwGets(), 5, 'pane closed');
  await f.toggle(); assert.strictEqual(f.fwGets(), 6);
  f.els['fwr-add'].listeners.click(); fwTimer[0].fn(); await f.settle(); assert.strictEqual(f.fwGets(), 6, 'rule being edited');
  f.els['fwr-cancel'].listeners.click(); fwTimer[0].fn(); await f.settle(); assert.strictEqual(f.fwGets(), 7);
  /* pane open from an earlier visit (kept in the browser): selecting Network loads it */
  const st = {data: {panes: JSON.stringify({'h-fwr-rules': 1})}, getItem(k) { return this.data[k] || null; }, setItem(k, v) { this.data[k] = v; }};
  f = await fixture(sample, {open: false, storage: st});
  assert(f.rulesPane().open); assert.deepStrictEqual(f.scripts, [], 'not on the Status tab');
  await f.tab('network'); assert.deepStrictEqual(f.scripts, ['/firewall.js']); assert(f.rows()['fwr-r0-name']);
  /* the link of the Wi-Fi networks card (#firewall) selects Network and opens the pane */
  assert(page.includes('<a href="#firewall">'));
  f = await fixture(sample, {open: false, hash: '#firewall'}); await f.settle();
  assert.deepStrictEqual(f.scripts, ['/firewall.js']); assert(!f.els['tab-network'].hidden && f.rulesPane().open && f.rows()['fwr-r0-name']);
  /* failed load: message, retried on the next opening */
  f = await fixture(sample, {fwFails: 1});
  assert(f.els['fwr-msg'].textContent.includes('Could not load') && f.els['fwr-msg'].className.includes('bad'));
  assert.strictEqual(f.fwGets(), 0);
  await f.toggle(); await f.toggle();
  assert.deepStrictEqual(f.scripts, ['/firewall.js', '/firewall.js']); assert.strictEqual(f.fwGets(), 1); assert.strictEqual(f.els['fwr-msg'].textContent, '');

  /* Rendering from the GET JSON */
  f = await fixture(sample);
  let r = f.rows();
  assert.strictEqual(r['fwr-r0-name'].textContent, 'Block_Guest_LAN');
  assert.strictEqual(r['fwr-r0-sum'].textContent, 'TCP/UDP from network 2 (Guest) to 10.147.0.0/16 → reject, Mon–Fri 08:00–18:00');
  assert.strictEqual(r['fwr-r1-sum'].textContent, 'TCP from 10.0.2.50 in any network to the network on the Internet side port 80 → accept, Sat, Sun');
  assert.strictEqual(r['fwr-r2-sum'].textContent, 'Any traffic from network 1 (Home) to this device → accept, every day 22:00–06:00');
  assert.strictEqual(r['fwr-r0-badge'].textContent, 'Applied'); assert(r['fwr-r0-badge'].className.includes('good'));
  assert.strictEqual(r['fwr-r2-badge'].textContent, 'Outside schedule'); assert(r['fwr-r2-badge'].className.includes('warn'));
  assert(r['fwr-r0-on'].checked && !r['fwr-r1-on'].checked && r['fwr-r1'].className.includes('off'));
  assert(r['fwr-r0-up'].disabled && !r['fwr-r0-down'].disabled && r['fwr-r2-down'].disabled);
  assert.strictEqual(f.els['fwr-count'].textContent, '3 of 24');
  assert.strictEqual(f.els['fwr-clock'].textContent, 'Device time: Wed 14:05.');
  f = await fixture(Object.assign({}, sample, {time_known: 0}));
  assert(f.els['fwr-clock'].textContent.includes('wait'));
  f = await fixture(Object.assign({}, sample, {rules: []}));
  assert(f.els['fwr-list'].children[0].textContent.startsWith('No rules'));

  /* Toggle: the whole list, rule 2 switched on */
  f = await fixture(sample); r = f.rows();
  r['fwr-r1-on'].checked = true; await r['fwr-r1-on'].listeners.change(); await f.settle();
  assert.strictEqual(f.posts()[0].url, '/fw_apply.html');
  assert.strictEqual(f.body(0), [LINES[0], '1' + LINES[1].slice(1), LINES[2]].join('\n'));
  assert(f.els['fwr-msg'].className.includes('good'));
  assert.strictEqual(f.calls[f.calls.length - 1].url.split('?')[0], '/fw_rules.html', 'reads the rules back');
  assert(f.rows()['fwr-r1-on'].checked);

  /* Move up / down */
  f = await fixture(sample); await f.rows()['fwr-r2-up'].listeners.click();
  assert.strictEqual(f.body(0), [LINES[0], LINES[2], LINES[1]].join('\n'));
  f = await fixture(sample); await f.rows()['fwr-r0-down'].listeners.click();
  assert.strictEqual(f.body(0), [LINES[1], LINES[0], LINES[2]].join('\n'));

  /* Delete (confirmed / cancelled); deleting the last rule sends an empty list */
  f = await fixture(sample); await f.rows()['fwr-r1-del'].listeners.click();
  assert.strictEqual(f.body(0), [LINES[0], LINES[2]].join('\n'));
  f = await fixture(sample, {confirm: false}); await f.rows()['fwr-r1-del'].listeners.click();
  assert.strictEqual(f.posts().length, 0);
  /* the same in the page's dialog: nothing sent before the answer, then once */
  f = await fixture(sample);
  const dlg = f.els['ask-dlg'];
  dlg.showModal = function () { this.open = true; }; dlg.close = function () { this.open = false; };
  const del = f.rows()['fwr-r1-del'];
  del.listeners.click(); await f.settle();
  assert(dlg.open && f.els['ask-ok'].textContent === 'Delete rule' && f.els['ask-ok'].className === 'risk' && !f.posts().length);
  f.els['ask-cancel'].listeners.click(); await f.settle();
  assert(!dlg.open && !f.posts().length, 'cancelled');
  del.listeners.click(); await f.settle(); f.els['ask-ok'].listeners.click(); await f.settle(); await f.settle();
  assert.strictEqual(f.posts().length, 1); assert.strictEqual(f.body(0), [LINES[0], LINES[2]].join('\n'));
  f = await fixture(Object.assign({}, sample, {rules: [sample.rules[0]]})); await f.rows()['fwr-r0-del'].listeners.click();
  assert.strictEqual(f.body(0), '');

  /* Server error: shown, list unchanged */
  f = await fixture(sample, {reply: 'ERROR: rule 2: destination unknown\n'}); r = f.rows();
  r['fwr-r1-on'].checked = true; await r['fwr-r1-on'].listeners.change();
  assert.strictEqual(f.els['fwr-msg'].textContent, 'ERROR: rule 2: destination unknown'); assert(f.els['fwr-msg'].className.includes('bad'));
  assert(!f.rows()['fwr-r1-on'].checked, 'switch back to the stored state');

  /* Add: form defaults, sources (bridged disabled), destinations (wan on, wg off) */
  f = await fixture(sample);
  f.els['fwr-add'].listeners.click();
  assert(!f.els['fwr-edit'].hidden && f.els['fwr-name'].focused);
  assert.deepStrictEqual(opts(f.els['fwr-src']).map(o => o.value), ['*', 'net1', 'net2', 'net3', 'net4']);
  const kids = opts(f.els['fwr-src'])[3], iot = opts(f.els['fwr-src'])[4];
  assert(kids.disabled && kids.text.includes('bridged: not filtered'));
  assert(!iot.disabled && iot.text.includes('bridged') && !iot.text.includes('not filtered'), 'bridged into the LAN in a router mode: a source');
  assert(!f.els['fwr-src-note'].hidden && f.els['fwr-src-note'].textContent.includes('Not filtered: network 3'));
  assert(f.els['fwr-src-note'].textContent.includes('Bridged: network 4') && f.els['fwr-src-note'].textContent.includes('inside the bridge'));
  const dests = opts(f.els['fwr-dest']);
  assert.deepStrictEqual(dests.map(o => o.value), ['any', 'device', 'net1', 'net2', 'wan', 'wg'], 'a bridged network is not a destination');
  assert(!dests[4].disabled && dests[5].disabled, 'wan available, WireGuard not configured');
  fill(f, {name: 'Guest_no_SSH', proto: 'tcp', src: 'net2', dest: 'net1', 'dest-port': '22', action: 'drop', from: '08:00', to: '18:00', days: '12345'});
  assert(f.els['fwr-dest-ip-box'].hidden && !f.els['fwr-dest-port-box'].hidden);
  await submit(f);
  assert.strictEqual(f.body(0), LINES.concat('1;Guest_no_SSH;tcp;net2;;;net1;;22;drop;08:00-18:00;12345').join('\n'));
  assert(f.els['fwr-edit'].hidden && f.els['fwr-msg'].textContent.includes('saved'));

  /* Bridged source (network 4): to the LAN it stays inside the bridge, to the Internet side it passes the device */
  f = await fixture(sample);
  f.els['fwr-add'].listeners.click();
  fill(f, {name: 'IoT_LAN', proto: 'any', src: 'net4', dest: 'net1', action: 'drop'});
  await submit(f);
  assert(f.els['fwr-edit-msg'].textContent.includes('inside the bridge') && f.posts().length === 0, 'refused before sending');
  fill(f, {name: 'IoT_out', proto: 'any', src: 'net4', dest: 'wan', action: 'drop'});
  await submit(f);
  assert.strictEqual(f.body(0), LINES.concat('1;IoT_out;any;net4;;;wan;;;drop;;').join('\n'));

  /* Edit rule 1: values in the form, changed line in place */
  f = await fixture(sample);
  f.rows()['fwr-r0-edit'].listeners.click();
  assert.strictEqual(f.els['fwr-name'].value, 'Block_Guest_LAN'); assert.strictEqual(f.els['fwr-dest-ip'].value, '10.147.0.0/16');
  assert.strictEqual(f.els['fwr-from'].value, '08:00'); assert(f.els['fwr-day5'].checked && !f.els['fwr-day6'].checked);
  fill(f, {proto: 'icmp', action: 'drop', from: '', to: '', days: ''});
  assert(f.els['fwr-src-port-box'].hidden && f.els['fwr-dest-port'].disabled, 'no ports with ICMP');
  await submit(f);
  assert.strictEqual(f.body(0), ['1;Block_Guest_LAN;icmp;net2;;;any;10.147.0.0/16;;drop;;', LINES[1], LINES[2]].join('\n'));

  /* Hidden fields are not sent: destination address only with "Any", ports only with TCP/UDP */
  f = await fixture(sample); f.rows()['fwr-r0-edit'].listeners.click();
  fill(f, {dest: 'net1'}); assert(f.els['fwr-dest-ip-box'].hidden);
  await submit(f);
  assert.strictEqual(f.body(0).split('\n')[0], '1;Block_Guest_LAN;tcpudp;net2;;;net1;;;reject;08:00-18:00;12345');
  f = await fixture(sample); f.rows()['fwr-r1-edit'].listeners.click();
  fill(f, {proto: 'any'}); await submit(f);
  assert.strictEqual(f.body(0).split('\n')[1], '0;Web;any;*;10.0.2.50;;wan;;;accept;;67');

  /* Validation: nothing is sent */
  const bad = [
    [{name: ''}, 'Name'], [{name: 'a;b'}, 'Name'], [{name: 'x'.repeat(33)}, 'Name'], [{name: 'Café'}, 'Name'],
    [{src: 'net3'}, 'Source'], [{'src-ip': '10.0.0.256'}, 'Source address'], [{'src-ip': '10.0.0.0/33'}, 'Source address'],
    [{'src-port': '0'}, 'Source port'], [{'src-port': '2000-1000'}, 'Source port'], [{'dest-port': '65536'}, 'Destination port'],
    [{'dest-port': '80-'}, 'Destination port'], [{'dest-ip': '10.1.2'}, 'Destination address'],
    [{dest: 'wg'}, 'Destination'], [{dest: 'device', action: 'reject'}, 'May reach'], [{dest: 'device', action: 'drop'}, 'May reach'],
    [{from: '08:00', to: ''}, 'Time'], [{from: '08:00', to: '08:00'}, 'Time']];
  for (const [v, text] of bad) {
    f = await fixture(sample); f.els['fwr-add'].listeners.click();
    fill(f, Object.assign({name: 'Rule', proto: 'tcp', src: 'net2', dest: 'any', action: 'reject'}, v));
    await submit(f);
    assert.strictEqual(f.posts().length, 0, JSON.stringify(v));
    assert(f.els['fwr-edit-msg'].textContent.includes(text) && f.els['fwr-edit-msg'].className.includes('bad'), JSON.stringify(v) + ': ' + f.els['fwr-edit-msg'].textContent);
  }
  /* the field the check is about is marked */
  f = await fixture(sample); f.els['fwr-add'].listeners.click();
  fill(f, {name: 'Rule', proto: 'tcp', src: 'net2', dest: 'any', action: 'reject', 'dest-port': '0'});
  await submit(f);
  assert.strictEqual(f.els['fwr-dest-port'].attrs['aria-invalid'], 'true');
  assert(f.els['fwr-dest-port'].attrs['aria-describedby'].split(' ').includes('fwr-dest-port-err'));
  fill(f, {'dest-port': '80'});
  await submit(f);
  assert(!('aria-invalid' in f.els['fwr-dest-port'].attrs));

  /* accept towards this device is fine, crossing midnight too */
  f = await fixture(sample); f.els['fwr-add'].listeners.click();
  fill(f, {name: 'Dev ok', proto: 'tcp', src: '*', dest: 'device', 'dest-port': '23', action: 'accept', from: '22:30', to: '06:15', days: '67'});
  await submit(f);
  assert.strictEqual(f.body(0).split('\n')[3], '1;Dev ok;tcp;*;;;device;;23;accept;22:30-06:15;67');

  /* Maximum: Add disabled at 24 rules */
  const full = Array.from({length: 24}, (_, i) => Object.assign({}, sample.rules[0], {name: 'R' + i}));
  f = await fixture(Object.assign({}, sample, {rules: full}));
  assert(f.els['fwr-add'].disabled); f.els['fwr-add'].listeners.click();
  assert(!f.els['fwr-name'].focused && f.els['fwr-msg'].textContent === 'At most 24 rules.');

  /* the button that opened the editor is lit, and pressed again closes it like Cancel */
  {
    f = await fixture(sample);
    const lit = () => ['fwr-add', 'fwr-r0-edit', 'fwr-r1-edit', 'fwr-r2-edit'].filter(id => { const b = f.els[id] || f.rows()[id]; return b && b.attrs['aria-expanded'] === 'true'; }).join();
    const click = id => (f.els[id] || f.rows()[id]).listeners.click();
    const open = () => !f.els['fwr-edit'].hidden;
    assert(!open() && lit() === '');
    assert.strictEqual(f.rows()['fwr-r1-edit'].attrs['aria-controls'], 'fwr-edit');
    click('fwr-add'); assert(open() && lit() === 'fwr-add');
    click('fwr-add'); assert(!open() && lit() === '' && f.posts().length === 0, 'second press: closed, nothing sent');
    click('fwr-r1-edit'); assert(open() && lit() === 'fwr-r1-edit');
    click('fwr-r0-edit'); assert(open() && lit() === 'fwr-r0-edit' && f.els['fwr-name'].value === 'Block_Guest_LAN', 'another rule: the editor moves to it');
    click('fwr-add'); assert(open() && lit() === 'fwr-add' && f.els['fwr-name'].value === '', 'from an edit to a new rule');
    click('fwr-r0-edit'); click('fwr-r0-edit'); assert(!open() && lit() === '');
    click('fwr-r0-edit'); click('fwr-cancel'); assert(!open() && lit() === '');
    /* the editor follows its rule when the list moves it, and saves over that rule */
    click('fwr-r0-edit'); await f.rows()['fwr-r0-down'].listeners.click();
    assert(open() && lit() === 'fwr-r1-edit' && f.els['h-fwr-edit'].textContent === 'Edit rule 2', lit());
    fill(f, {name: 'Moved'}); await submit(f);
    assert.deepStrictEqual(f.body(1).split('\n').map(l => l.split(';')[1]), ['Web', 'Moved', 'Night']);
    /* a rule before it deleted: still its own; its own rule deleted: the editor closes */
    f = await fixture(sample, {confirm: true});
    click('fwr-r2-edit'); await f.rows()['fwr-r0-del'].listeners.click(); await f.settle();
    assert(open() && lit() === 'fwr-r1-edit' && f.els['fwr-name'].value === 'Night', lit());
    await f.rows()['fwr-r1-del'].listeners.click(); await f.settle();
    assert(!open() && lit() === '', 'its rule is gone');
  }

  /* A stored rule whose source became bridged can still be edited without changing it */
  f = await fixture(Object.assign({}, sample, {rules: [Object.assign({}, sample.rules[0], {src: 'net3', status: 'source not NAT'})]}));
  assert(f.rows()['fwr-r0-badge'].className.includes('bad'));
  let g = await fixture(Object.assign({}, sample, {rules: [Object.assign({}, sample.rules[1], {status: 'destination unknown'}), Object.assign({}, sample.rules[0], {status: 'invalid'})]}));
  assert.strictEqual(g.rows()['fwr-r0-badge'].textContent, 'Destination unknown'); assert(g.rows()['fwr-r0-badge'].className.includes('warn'));
  assert.strictEqual(g.rows()['fwr-r1-badge'].textContent, 'Invalid'); assert(g.rows()['fwr-r1-badge'].className.includes('bad'));
  f.rows()['fwr-r0-edit'].listeners.click(); fill(f, {name: 'Renamed'}); await submit(f);
  assert.strictEqual(f.body(0), '1;Renamed;tcpudp;net3;;;any;10.147.0.0/16;;reject;08:00-18:00;12345');

  /* Signed out: the banner appears */
  f = await fixture(sample, {status: 401});
  assert(!f.els['session-banner'].hidden && f.els['session-text'].textContent.includes('signed out'));

  console.log('PASS: traffic rules (pane of the Network tab): firewall.js loaded only on the first opening of the pane (retry after a failure), 60 s refresh only while the pane is open and not editing, rendering, summaries, status badges, add/edit/delete/move/toggle RULES lines, validation, bridged sources, sign-in banner');
})().catch(e => { console.error(e); process.exitCode = 1; });
