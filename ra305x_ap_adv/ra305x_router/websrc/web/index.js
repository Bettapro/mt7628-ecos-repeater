(function () {
'use strict';
/* AbortSignal.timeout does not exist before Chrome 103, Firefox 100 and Safari 16: without it
 * every request fails and the page keeps waiting for the settings. firewall.js is loaded later. */
if (typeof AbortSignal !== 'undefined' && typeof AbortController !== 'undefined' && !AbortSignal.timeout) {
  AbortSignal.timeout = function (ms) {
    var c = new AbortController();
    setTimeout(function () { c.abort(); }, ms);
    return c.signal;
  };
}
var $ = function (id) { return document.getElementById(id); };
/* Session: every request from the page carries X-Requested-With, so a 401 does not open the
 * browser's login dialog on every automatic refresh (on phones the
 * browser may forget the password while the page is in the background). On the first
 * 401 or 403 refreshing stops and the page asks to sign in again:
 * reloading shows a single login prompt. */
var glob = typeof globalThis !== 'undefined' ? globalThis : window, nativeFetch = glob.fetch, signedOut = false;
glob.fetch = function (url, opt) {
  /* another site (maint.js, new versions): not this session, and the header would be refused there */
  if (/^https:/.test(url)) return nativeFetch.call(glob, url, opt);
  if (signedOut) return Promise.reject(new Error('Signed out: use “Sign in again” at the top of the page.'));
  opt = Object.assign({}, opt || {});
  opt.headers = Object.assign({}, opt.headers || {}, {'X-Requested-With': 'XMLHttpRequest'});
  return nativeFetch.call(glob, url, opt).then(function (r) {
    if (r && (r.status === 401 || r.status === 403)) {
      signedOut = true;
      $('session-reload').textContent = 'Sign in again';
      $('session-text').textContent = r.status === 401
        ? 'You are signed out of this page (the browser no longer sends the password). Automatic updates are paused.'
        : 'Access refused: too many wrong passwords from this device, or another device is signed in. Wait a few minutes.';
      $('session-banner').hidden = false;
    }
    return r;
  });
};
$('session-reload').addEventListener('click', function () { reloadPage(); });
/* The page is static (cached by the browser, revalidated at every load); the settings come
 * from /wifi_state.html (stateInit). Until they arrive the forms hold defaults, not the
 * device's values: the settings tabs are inert and no form is sent. The forms of the tabs
 * whose code is in a module (see Tab modules) are also blocked until that module is ready: without
 * its handler a native submit would be a GET with the fields (the passwords) in the address. */
var state = {}, stateReady = false, SETTINGS_TABS = ['tab-network', 'tab-vpn', 'tab-group', 'tab-maint', 'tab-system'];
SETTINGS_TABS.forEach(function (id) { $(id).inert = true; });
if (document.addEventListener) document.addEventListener('submit', function (e) {
  var t = tabOf(e.target), n = t ? TAB_MOD[t] : '', m = n && mods[n];
  if (!stateReady || (n && !(m && m.st === 'ready'))) { e.preventDefault(); e.stopImmediatePropagation(); }
}, true);
var TABS = {status: 'tab-status', network: 'tab-network', vpn: 'tab-vpn', group: 'tab-group', maintenance: 'tab-maint', system: 'tab-system'};
var currentTab = 'status';
/* Cards: collapsible panes (<details class="pane"><summary><h2 id="h-…">), each opened and
 * closed on its own. All closed by default, except the Overview and main-router panes of
 * Status, open in the markup. What the user opens or closes is kept in this browser per
 * h2 id; panes opened by the page (a link, a field with an error) are not remembered. */
var PANE_KEY = 'panes', paneSaved = {};
try { paneSaved = JSON.parse(localStorage.getItem(PANE_KEY) || '{}') || {}; } catch (e) { paneSaved = {}; }
/* the former "Client access" card is now part of Devices: its saved state and links go there */
if ('h-clacc' in paneSaved) {
  if (paneSaved['h-clacc'] === 1 || paneSaved['h-devices'] === undefined) paneSaved['h-devices'] = paneSaved['h-clacc'];
  delete paneSaved['h-clacc'];
  try { localStorage.setItem(PANE_KEY, JSON.stringify(paneSaved)); } catch (e) {}
}
/* the same for the former "Uplink" card, now part of the networks one */
if ('h-internet' in paneSaved) {
  if (paneSaved['h-internet'] === 1 || paneSaved['h-networks'] === undefined) paneSaved['h-networks'] = paneSaved['h-internet'];
  delete paneSaved['h-internet'];
  try { localStorage.setItem(PANE_KEY, JSON.stringify(paneSaved)); } catch (e) {}
}
var HASH_ALIAS = {clients: 'devices', internet: 'networks'};
function pane(id) { var h = $(id); return h && h.closest ? h.closest('details.pane') : null; }
function tabOf(el) {
  var t = el && el.closest ? el.closest('.tab') : null;
  return Object.keys(TABS).filter(function (k) { return t && TABS[k] === t.id; })[0];
}
Array.prototype.forEach.call(document.querySelectorAll('details.pane'), function (d) {
  var h = d.querySelector('summary h2'), id = h && h.id;
  if (!id) return;
  if (paneSaved[id] === 0 || paneSaved[id] === 1) d.open = !!paneSaved[id];
  /* the click comes before the browser toggles the pane (also Enter and Space on the title) */
  d.querySelector('summary').addEventListener('click', function () {
    paneSaved[id] = d.open ? 0 : 1;
    try { localStorage.setItem(PANE_KEY, JSON.stringify(paneSaved)); } catch (e) {}
  });
});
/* opens the panes (and Advanced boxes) around a field, then focuses it: validation errors */
function reveal(el) {
  for (var d = el && el.closest ? el.closest('details') : null; d; d = d.parentNode && d.parentNode.closest ? d.parentNode.closest('details') : null) d.open = true;
  if (el && el.focus) el.focus();
}
/* Traffic rules (pane of the Network tab): their code (/firewall.js) is loaded on the first
 * opening of the pane (or the first selection of the tab with the pane open). The script calls
 * window.firewallTab(ui) with this page's helpers (the fetch above, with its session handling,
 * is the global fetch it uses) and gets {show, refresh}. */
var fw = null, fwLoading = false, fwShowing = false;
var grp = null, grpLoading = false;	/* the Group tab (/group.js), see grpTab */
function fwVisible() { var d = pane('h-fwr-rules'); return currentTab === 'network' && !!d && d.open; }
function fwShow() {	/* one reading at a time (tab selection and pane toggle may come together) */
  if (fwShowing) return;
  fwShowing = true;
  Promise.resolve(fw.show()).then(function () { fwShowing = false; }, function () { fwShowing = false; });
}
function fwOpen() {
  if (!fwVisible()) return;
  if (fw) return fwShow();
  if (fwLoading) return;
  fwLoading = true;
  msg($('fwr-msg'), 'Loading…');
  var s = document.createElement('script');
  function failed() {
    fwLoading = false;
    if (s.parentNode) s.parentNode.removeChild(s);
    msg($('fwr-msg'), 'Could not load the traffic rules: close and open this pane again to retry.', 'bad');
  }
  s.onload = function () {
    if (typeof glob.firewallTab !== 'function') return failed();
    fwLoading = false;
    msg($('fwr-msg'), '');
    fw = glob.firewallTab({$: $, msg: msg, post: post, badField: badField, unbad: unbad, ask: ask, asking: asking});
    if (fwVisible()) fwShow();
  };
  s.onerror = failed;
  s.src = '/firewall.js';
  document.body.appendChild(s);
}
pane('h-fwr-rules').addEventListener('toggle', fwOpen);
/* Tab modules: the code of the Network, VPN, System and Maintenance tabs is in /network.js, /vpn.js,
 * /system.js and /maint.js, loaded the first time the tab is shown (once the settings are read). A
 * module registers itself as window.lvwrMods.<name> = {api, init}; init(P) gets the services of this
 * file below and returns {fill, show}: fill() puts the settings in its fields (once), show() runs at
 * each selection of the tab. UI_API changes when P or the hooks change in a way old modules cannot use. */
var UI_API = 3, TAB_MOD = {network: 'network', vpn: 'vpn', system: 'system', maintenance: 'maint'};
var mods = {};	/* name -> {st: 'idle'|'loading'|'ready'|'dead', api, filled, tries, timer} */
var stateWatchers = [], uiHooks = {};
function setState(s) { state = s; rescueNow(); stateWatchers.forEach(function (f) { f(s); }); }
function uiOn(ev, fn) { (uiHooks[ev] = uiHooks[ev] || []).push(fn); }
function uiEmit(ev) { var a = Array.prototype.slice.call(arguments, 1); (uiHooks[ev] || []).forEach(function (f) { f.apply(null, a); }); }
function devLast() { return devPrev; }
/* the traffic counters restart: no rate from the old ones, the saved history is cleared */
function resetTraffic() {
  TH = {ifs: {}, cl: {}, clcov: {}}; thSave(); thDraw('if'); thDraw('cl');
  devPrev = null; clPrev = null;
  devLoad();
}
/* one device changed from the Status tab (as the firmware merges ACTION=client): in a list, and in the one being edited */
/* a device missing from the list being edited is added to it, unless it was removed there and not saved yet:
 * an action of the Status tab does not bring that one back (the saved list does get the change) */
function dvOne(list, create, op, mac, name, ip, net, acc) {
  var i, d = null;
  for (i = 0; i < list.length; i++) if (list[i].mac === mac) { d = list[i]; break; }
  if (op === 'remove') { if (d) list.splice(i, 1); return; }
  if (!d && !create) return;
  if (!d) { d = {mac: mac, name: '', acc: 'DDDDDDD', ip: {}, off: {}}; list.push(d); }
  if (op === 'allow' || op === 'block' || op === 'default') d.acc = dvAccessAfter(d.acc, op, net);
  if (op === 'access') d.acc = acc;
  if (op === 'name') d.name = name;
  if (op === 'fixip') dvFix(d, ip, net);
  if ((op === 'allow' || op === 'block') && name && !d.name) d.name = name;
  if (!d.name && !Object.keys(d.ip).length && !Object.keys(d.off).length && !d.lost && d.acc === 'DDDDDDD') list.splice(list.indexOf(d), 1);
}
/* Allow, Block and Default with the client's network: all networks when the entry is alike on all of
 * them, else only that one. Without it: the networks the entry has an access on (all when none), and
 * nothing when some are allowed and others blocked (the device refuses) */
function dvAccessAfter(acc, op, net) {
  var to = op.charAt(0).toUpperCase(), alike = /^(A{7}|B{7}|D{7})$/.test(acc), mixed = acc.indexOf('A') >= 0 && acc.indexOf('B') >= 0;
  return acc.split('').map(function (a, i) { return (net ? alike || i === net - 1 : !mixed && (alike || a !== 'D')) ? to : a; }).join('');
}
/* the network (1-7) whose subnet of addresses holds ip, or 0 (state.addr_nets) */
function dvNetOf(ip) {
  var found = 0;
  function num(a) { return a.split('.').reduce(function (v, x) { return v * 256 + +x; }, 0); }
  if (!IPV4.test(ip)) return 0;
  (state.addr_nets || []).forEach(function (x) {
    var p = x.subnet.split('/'), size = Math.pow(2, 32 - +p[1]);
    if (!found && Math.floor(num(ip) / size) === Math.floor(num(p[0]) / size)) found = x.n;
  });
  return found;
}
/* Fix IP: the address of the network that holds it; empty: that of network net, all of them without net */
function dvFix(d, ip, net) {
  if (ip) {
    var n = dvNetOf(ip);
    if (!n) return;
    d.ip[n] = ip; delete d.off[n]; delete d.lost;
  } else if (net) { delete d.ip[net]; delete d.off[net]; }
  else { d.ip = {}; d.off = {}; delete d.lost; }
}
function dvMergeState(op, mac, name, ip, net, acc) {
  mac = mac.toLowerCase();
  state.devices = state.devices || [];
  dvOne(state.devices, true, op, mac, name, ip, net, acc);
  uiEmit('devices', op, mac, name, ip, net, acc);	/* network.js, if loaded, updates the list being edited */
}
function modWanted() { return TAB_MOD[currentTab] || ''; }
function modMsg(text, kind) { msg($('mod-msg'), text, kind); }
var MOD_DEAD = 'This tab could not start: reload the page.';
/* init or fill threw: the module stays unusable (its forms stay blocked) until the page is reloaded */
function modDead(n) {
  var m = mods[n];
  m.st = 'dead'; clearTimeout(m.timer);
  if (modWanted() === n) modMsg(MOD_DEAD, 'bad');
}
function modOpen() {
  var n = modWanted(), m = n && mods[n];
  if (!stateReady) return;
  if (!n || (m && m.st === 'ready')) modMsg('');	/* an error of another tab does not stay */
  if (!n) return;
  if (m && m.st === 'dead') return modMsg(MOD_DEAD, 'bad');
  if (m && m.st === 'ready') { if (m.api.show) m.api.show(); return; }
  modLoad(n);
}
function modLoad(n) {
  var m = mods[n] || (mods[n] = {st: 'idle', api: null, filled: false, tries: 0, timer: null}), s;
  if (m.st !== 'idle') return;
  m.st = 'loading';
  clearTimeout(m.timer);
  m.timer = setTimeout(function () { if (m.st === 'loading' && modWanted() === n) modMsg('Loading…'); }, 400);
  s = document.createElement('script');
  function failed(text) {
    m.st = 'idle'; clearTimeout(m.timer);
    if (s.parentNode) s.parentNode.removeChild(s);
    if (glob.lvwrMods) delete glob.lvwrMods[n];
    if (!text && m.tries++ < 1) return delay(1500).then(function () { if (modWanted() === n) modLoad(n); });	/* one silent retry */
    if (modWanted() === n) modMsg(text || 'Could not load this tab: select another tab and this one again to retry.', 'bad');
  }
  s.onload = function () {
    var f = glob.lvwrMods && glob.lvwrMods[n];
    if (!f || typeof f.init !== 'function') return failed();
    if (f.api !== UI_API) return failed('This page is out of date: reload it.');
    clearTimeout(m.timer);
    try { m.api = f.init(P); } catch (e) { return modDead(n); }
    m.st = 'ready'; m.tries = 0;
    modFill(n);	/* a module is only loaded once the settings are read (modOpen), so there is always a state to show */
    if (m.st !== 'ready') return;	/* fill threw */
    if (modWanted() === n) { modMsg(''); if (m.api.show) m.api.show(); }
  };
  s.onerror = function () { failed(); };
  s.src = '/' + n + '.js';
  document.body.appendChild(s);
}
function modFill(n) {
  var m = mods[n];
  if (!m || m.st !== 'ready' || m.filled) return;
  m.filled = true;
  try { if (m.api.fill) m.api.fill(); } catch (e) { modDead(n); }
  grpBanners();	/* locks what the module has just built */
}
function showTab(name) {
  if (!TABS[name]) name = 'status';
  currentTab = name;
  Object.keys(TABS).forEach(function (t) { $(TABS[t]).hidden = t !== name; });
  Array.prototype.forEach.call(document.querySelectorAll('nav.tabs button'), function (b) {
    var on = b.getAttribute('data-tab') === name, nav = b.parentNode;
    b.setAttribute('aria-selected', String(on));
    b.setAttribute('tabindex', on ? '0' : '-1');
    b.setAttribute('aria-controls', TABS[b.getAttribute('data-tab')]);
    /* one row that scrolls sideways on narrow screens: keep the selected tab in view */
    if (on && nav && nav.scrollWidth > nav.clientWidth) {
      if (b.offsetLeft < nav.scrollLeft) nav.scrollLeft = b.offsetLeft - 8;
      else if (b.offsetLeft + b.offsetWidth > nav.scrollLeft + nav.clientWidth) nav.scrollLeft = b.offsetLeft + b.offsetWidth - nav.clientWidth + 8;
    }
  });
  uiEmit('tab', name);
  fwOpen();
  grpTab();
  modOpen();
}
Array.prototype.forEach.call(document.querySelectorAll('nav.tabs button'), function (b) {
  b.addEventListener('click', function () { var t = b.getAttribute('data-tab'); try { history.replaceState(null, '', '#' + t); } catch (e) {} showTab(t); });
});
/* arrow keys, Home and End move between the tabs (roving tabindex); Left/Up = previous, Right/Down = next */
Array.prototype.forEach.call(document.querySelectorAll('nav.tabs button'), function (b, i, all) {
  b.addEventListener('keydown', function (e) {
    var k = e.key, n = -1;
    if (k === 'ArrowRight' || k === 'ArrowDown') n = (i + 1) % all.length;
    else if (k === 'ArrowLeft' || k === 'ArrowUp') n = (i + all.length - 1) % all.length;
    else if (k === 'Home') n = 0;
    else if (k === 'End') n = all.length - 1;
    if (n < 0) return;
    e.preventDefault();
    all[n].focus();
    all[n].click();
  });
});
/* #<tab> selects a tab; #<id of a pane> (for example #admin, #firewall) also opens the pane and
 * scrolls to it */
function tabFromHash() {
  var h = (location.hash || '').replace('#', '');
  if (HASH_ALIAS.hasOwnProperty(h)) h = HASH_ALIAS[h];
  var d = !TABS[h] && /^[\w-]+$/.test(h) ? $(h) : null;
  if (!d || !d.querySelector || !d.closest || d.closest('details.pane') !== d || !tabOf(d)) return showTab(h);
  d.open = true;
  showTab(tabOf(d));
  if (d.scrollIntoView) d.scrollIntoView({block: 'start'});
}
tabFromHash();
if (window.addEventListener) window.addEventListener('hashchange', tabFromHash);
/* a link to the hash already in the address bar changes nothing: open its pane anyway */
if (document.addEventListener) document.addEventListener('click', function (e) {
  var a = e.target && e.target.closest ? e.target.closest('a[href^="#"]') : null;
  if (a && a.getAttribute('href') === location.hash) tabFromHash();
});

var fieldErrs = [];	/* the form messages that have a field error now */
/* conflicts with the main router's network, each with what to do; '' if there are none */
function netWarning() {
  var out = [], n;
  if (state.cable_loop) out.push('The Ethernet port does not forward traffic: the cable is connected to the same network as the Wi-Fi uplink. Unplug it or set the uplink to Ethernet.');
  for (n = 1; n <= 7; n++) if (state.net_overlap >> (n - 1) & 1) {
    var net = (state.networks || [])[n - 1];
    out.push('Network ' + n + (net && net.ssid ? ' (' + net.ssid + ')' : '') + ' uses the same addresses as the main router, so its Internet access does not work: choose another address range for it (Networks).');
  }
  return out.join(' ');
}
function msg(el, text, kind) { unbad(el); el.textContent = text; el.className = 'msg' + (kind ? ' ' + kind : ''); }
/* A field error: the text in the form message and on a line of its own after the field and its help,
 * one per form, until a control of the same form (or card) is edited or the form writes another message. It is read out once: as
 * the description of the field when the focus moves there, or by the (live) form message when the
 * field already has the focus and nothing would announce the description. */
function badField(out, el, text) {
  if (!el) { msg(out, text, 'bad'); return; }
  unbad(out);
  if (el.errOut) unbad(el.errOut);
  out.setAttribute('aria-live', document.activeElement === el ? 'polite' : 'off');
  out.textContent = text; out.className = 'msg bad';
  var line = document.createElement('p'), at = el, help, ids = el.getAttribute('aria-describedby');
  line.id = el.id + '-err'; line.className = 'field-err'; line.textContent = text;
  if (at.parentNode && (at.parentNode.className === 'inline' || at.parentNode.tagName === 'LABEL')) at = at.parentNode;
  if (at.parentNode && at.parentNode.className === 'checks') at = at.parentNode;
  help = at.nextElementSibling;
  /* only the field's own help: other hints after it belong to what follows */
  while (help && (help.tagName === 'SMALL' || (help.id && (ids || '').split(' ').indexOf(help.id) >= 0))) help = help.nextElementSibling;
  if (at.parentNode) at.parentNode.insertBefore(line, help || null);
  el.setAttribute('aria-invalid', 'true');
  el.setAttribute('aria-describedby', (ids ? ids + ' ' : '') + line.id);
  el.errOut = out; out.fieldErr = {el: el, line: line};
  fieldErrs.push(out);
  reveal(el);
}
function unbad(out) {
  var f = out && out.fieldErr;
  if (!f) return;
  out.fieldErr = null; f.el.errOut = null;
  fieldErrs.splice(fieldErrs.indexOf(out), 1);
  out.setAttribute('aria-live', 'polite');
  if (f.line.parentNode) f.line.parentNode.removeChild(f.line);
  f.el.removeAttribute('aria-invalid');
  var ids = (f.el.getAttribute('aria-describedby') || '').split(' ').filter(function (i) { return i && i !== f.line.id; }).join(' ');
  if (ids) f.el.setAttribute('aria-describedby', ids); else f.el.removeAttribute('aria-describedby');
}
/* Another control of the form can solve the error too (network off, another mode). The change event of
 * a text box is ignored: it comes when the box loses the focus, maybe after the error was shown. */
function fieldEdited(e) {
  var t = e.target;
  if (!t || (e.type === 'change' && (t.tagName === 'TEXTAREA' || (t.tagName === 'INPUT' && !/^(checkbox|radio|file)$/.test(t.type))))) return;
  fieldErrs.slice().forEach(function (out) {
    var el = out.fieldErr.el, text = out.fieldErr.line.textContent, box = el.closest && (el.closest('form') || el.closest('details.pane'));
    if (t !== el && !(box && box.contains(t))) return;
    unbad(out);
    if (out.textContent === text) { out.textContent = ''; out.className = 'msg'; }
  });
}
if (document.addEventListener) ['input', 'change'].forEach(function (type) { document.addEventListener(type, fieldEdited); });
/* the field a device error starts with ("ADDRESS2 overlaps ..."): ids maps names to field ids, '#' for the number */
function replyField(text, ids) {
  var m = /^([A-Z_]+?)([1-7]?)(?![A-Za-z0-9_])/.exec(text || ''), id = m && ids.hasOwnProperty(m[1]) ? ids[m[1]] : '';
  if (!id || (id.indexOf('#') >= 0 && !m[2])) return null;
  return $(id.replace('#', m[2]));
}
/* The one dialog of the page, o = {title, text, action, from, risk, input}: a confirmation (risk:
 * highlighted button, Cancel focused) or, with input = {label, value, check(value) -> error or '',
 * refused(error)}, a text to enter. yes(value) runs only from the button named after the action, once;
 * Cancel, Esc and closing run no. While it is open another question is dropped, not shown in its place.
 * Without <dialog>: the browser's own boxes, and refused(error) for a bad text. */
var asked = null;
function ask(o, yes, no) {
  var dlg = $('ask-dlg'), input = o.input, from = o.from || document.activeElement;
  if (typeof dlg.showModal !== 'function') {
    var v = input ? window.prompt(o.title + '. ' + o.text, input.value) : window.confirm(o.title + ' ' + o.text);
    var err = input && v != null ? input.check(v) : '';
    if (err) return input.refused(err);
    if (input ? v != null : v) return yes(v);
    if (no) no();
    return;
  }
  if (asked) return Promise.resolve();
  $('ask-title').textContent = o.title; $('ask-text').textContent = o.text; $('ask-ok').textContent = o.action;
  $('ask-ok').className = o.risk ? 'risk' : '';
  $('ask-field').hidden = !input;
  $('ask-label').textContent = input ? input.label : '';
  $('ask-input').value = input ? input.value : '';
  askError('');
  return new Promise(function (done) {
    asked = {done: done, from: from, check: input && input.check, first: $(input ? 'ask-input' : o.risk ? 'ask-cancel' : 'ask-ok')};
    dlg.showModal();
    asked.first.focus();
    if (input) $('ask-input').select();
  }).then(function (r) {
    if (r.ok) return yes(r.value);
    if (no) no();
  });
}
function askError(text) {
  var el = $('ask-input');
  $('ask-err').textContent = text; $('ask-err').hidden = !text;
  el.setAttribute('aria-invalid', text ? 'true' : 'false');
  el.setAttribute('aria-describedby', text ? 'ask-text ask-err' : 'ask-text');
}
function askEnd(ok) {
  var r = asked, dlg = $('ask-dlg'), value = $('ask-input').value, err;
  if (!r) return;
  if (ok && r.check && (err = r.check(value))) { askError(err); $('ask-input').focus(); return; }
  asked = null;
  if (dlg.open) dlg.close();
  if (r.from && r.from.focus) r.from.focus();
  r.done({ok: ok, value: value});
}
/* the dialog was opened from inside box: a list must keep that row, so the focus can return to it */
function asking(box) { return !!(asked && box.contains && box.contains(asked.from)); }
/* the second click of a double click on the button that opened the dialog is not a confirmation */
$('ask-ok').addEventListener('click', function (e) { if (!(e && e.detail > 1)) askEnd(true); });
$('ask-cancel').addEventListener('click', function () { askEnd(false); });
/* Enter still held on the button that opened the dialog must not answer it */
$('ask-dlg').addEventListener('keydown', function (e) {
  if (e.key !== 'Enter') return;
  if (e.repeat) e.preventDefault();
  else if (e.target === $('ask-input')) { e.preventDefault(); askEnd(true); }
});
$('ask-input').addEventListener('input', function () { askError(''); });
/* a click on the backdrop (the second one of a double click too) takes the focus off the dialog's control */
$('ask-dlg').addEventListener('click', function (e) { if (asked && e.target === $('ask-dlg')) asked.first.focus(); });
/* the close event is queued: ignore the one of an earlier opening */
$('ask-dlg').addEventListener('close', function () { if (!$('ask-dlg').open) askEnd(false); });
function delay(ms) { return new Promise(function (r) { setTimeout(r, ms); }); }
function asciiKey(v) { return /^[\x20-\x7e]{8,63}$/.test(v); }
function ssidOK(v) { return v.length > 0 && new TextEncoder().encode(v).length <= 32 && !/[\x00-\x1f\x7f]/.test(v); }
/* reasons of init/restart_reason.c */
var RESTART_TEXT = {
  requested: 'Requested (page, command or settings change)', scheduled: 'Scheduled restart', ram_test: 'Test in RAM', ram_trial: 'RAM trial without the main router: back to flash',
  watchdog: 'Watchdog (a thread stopped answering)', button: 'Reset button', group: 'Group controller',
  install: 'Firmware installed', uplink: 'No main router for too long', sockets: 'No free network socket for too long',
  wireguard: 'No WireGuard session for too long (watchdog)', radio: 'The Wi-Fi radio reset kept failing',
  unannounced: 'Not announced (crash or hardware reset)', power_on: 'Power on, power loss or reset'
};

/* registers of a crash, decoded with the .elf of that firmware */
function crashText(c) {
  return c ? '; crash: exception ' + c.except + ', pc ' + c.pc + ', ra ' + c.ra + ', cause ' + c.cause + ', address ' + c.badvaddr : '';
}

function uptime(s) {
  var d = Math.floor(s / 86400), h = Math.floor(s % 86400 / 3600), m = Math.floor(s % 3600 / 60);
  return (d ? d + ' d ' : '') + (d || h ? h + ' h ' : '') + m + ' min';
}
/* Mode from the uplink (Wi-Fi or cable) and the types of the active networks ('nat' or
 * 'bridge'): the Mode row of the overview (saved state) and the line under the Uplink
 * choices (form, live) */
function modeText(wifi, types) {
  var br = types.filter(function (t) { return t !== 'nat'; }).length, nat = types.length - br, ap = wifi ? 'repeater' : 'access point';
  if (!types.length) return '–';
  return br && nat ? 'mixed: ' + ap + ' for the bridged networks, router for the NAT ones' : br ? ap : wifi ? 'Wi-Fi router (WISP)' : 'router (gateway)';
}
function securityName(s) { return s === 'OPEN' ? 'open' : s === 'WPAPSKWPA2PSK' ? 'mixed' : 'wpa2'; }
function renderStatus() {
  var rep = state.uplink_type === 'wifi' || state.mode === 'repeater' || state.mode === 'router';
  var nets = (state.networks || []).filter(function (n) { return n.enabled; });
  $('st-nets').textContent = nets.length ? nets.map(function (n) { return n.ssid + (n.type === 'bridge' || !n.address ? ' (bridge' + (n.vlan ? ', VLAN ' + n.vlan : '') : ' (NAT ' + n.address) + (n.off ? ', switched off)' : ')'); }).join(', ') : '–';
  /* build time in the browser's local time (the firmware stores a UNIX time) */
  var built = '';
  if (state.build) {
    var bd = new Date(state.build * 1000);
    try { built = bd.toLocaleString(undefined, {year: 'numeric', month: 'short', day: 'numeric', hour: '2-digit', minute: '2-digit'}); }
    catch (e) { built = bd.toISOString().slice(0, 16).replace('T', ' ') + ' UTC'; }
  }
  /* the device name in the header and the tab title; the default when none is set */
  var devName = /^[A-Za-z0-9]([A-Za-z0-9-]{0,61}[A-Za-z0-9])?$/.test(state.device_name || '') ? state.device_name : 'MT7628KN Wi-Fi Extender';
  $('hdr-name').textContent = devName;
  document.title = devName;
  /* one line on the phone; the desktop sidebar hides the separator and breaks before the build date */
  var fwLine = $('subtitle');
  fwLine.textContent = 'Firmware ' + (state.version || '?');
  if (built) {
    var fwSep = document.createElement('span'), fwBuilt = document.createElement('span');
    fwSep.className = 'sep'; fwSep.textContent = ' · ';
    fwBuilt.className = 'built'; fwBuilt.textContent = 'built ' + built;
    fwLine.appendChild(fwSep); fwLine.appendChild(fwBuilt);
  }
  $('st-mode').textContent = (rep ? 'Wi-Fi' : 'Ethernet cable' + (state.wan_address ? ' (' + state.wan_address + ')' : '')) + (state.ethernet === 'net1' ? ' · Ethernet port in network 1' : '');
  $('st-ssid').textContent = (state.ssid || '–') + (state.device_security === 'open' ? ' (open)' : ' (WPA2)');
  var up = $('st-uplink');
  if (!rep) { up.textContent = 'Ethernet'; up.className = ''; }
  else {
    var s = (state.uplink_status || '').trim();
    var connected = /connected/i.test(s) && !/disconnected|not connected/i.test(s);
    up.textContent = (state.uplink || '–') + ' — ' + (connected ? 'connected' : s === 'authenticating' ? 'associated, not authenticated: wrong password?' :
      'not connected' + (s ? ' (' + s + ')' : '') + '. Check the password and channel.');
    up.className = connected ? 'ok' : 'bad';
  }
  $('st-channel').textContent = state.channel || '–';
  var mt = modeText(rep, nets.map(function (n) { return n.type === 'bridge' || !n.address ? 'bridge' : 'nat'; }));
  $('st-opmode').textContent = mt.charAt(0).toUpperCase() + mt.slice(1);
  $('st-telnet').textContent = state.telnet ? 'Enabled (TCP 23)' : state.telnet_off ? 'Off' : 'Disabled — requires an admin password and a WPA2 device network';
  $('st-uptime').textContent = state.uptime != null ? uptime(state.uptime) : '–';
  $('st-lastrestart').textContent = state.last_restart ? (RESTART_TEXT[state.last_restart] || state.last_restart) + crashText(state.crash) : '–';
  /* how bridged clients reach the main router: only with a Wi-Fi uplink and a bridged network */
  var bridgedNet = nets.some(function (n) { return n.type === 'bridge' || !n.address; });
  $('st-upmode').textContent = !rep ? 'Ethernet cable (no translation)' : !bridgedNet ? 'Routed (NAT networks only)' :
    state.uplink_mat ? 'MAC translation: one shared MAC address (like relayd)' : 'MAC repeater: one MAC address per client';
  $('st-syslog').textContent = state.log_server ? 'On, to ' + state.log_server : 'Off';
  /* every condition that restarts the device: daily time, missing main router, hung service (always on) */
  var rs = [], wd = state.uplink_wd === '' || state.uplink_wd == null ? 10 : +state.uplink_wd;
  if (state.reboot_at) rs.push('daily at ' + state.reboot_at);
  if (rep && wd > 0) rs.push('after ' + wd + ' min without the main router');
  rs.push('if a service stops responding');
  var rt = rs.join(' · ');
  $('st-restart').textContent = rt.charAt(0).toUpperCase() + rt.slice(1);
  $('st-grp-restart').hidden = !state.group_restart_pending;
  var lost = [], off = +state.group_offline || 0;
  if (+state.group_no_controller) lost.push('Group controller not heard.');
  if (off) lost.push(off + (off === 1 ? ' device' : ' devices') + ' of the group offline.');
  $('st-grp-lost').hidden = !lost.length;
  $('st-grp-lost-text').textContent = lost.join(' ');
  var wg = state.wireguard || {};
  var wgEl = $('st-wg');
  if (!wg.enabled) { wgEl.textContent = 'Off'; wgEl.className = ''; }
  else {
    wgEl.textContent = (wg.status || wg.state || '–') + (wg.handshake_age >= 0 ? ' · handshake ' + wg.handshake_age + ' s ago' : '') +
      (wg.state === 'connected' ? ' · ↓ ' + devBytes(devTotal(wg.rx_total, wg.rx_bytes)) + ' ↑ ' + devBytes(devTotal(wg.tx_total, wg.tx_bytes)) : '');
    wgEl.className = wg.state === 'connected' ? 'ok' : wg.state === 'error' ? 'bad' : '';
  }
  $('wg-public').textContent = wg.public_key || 'Generating… reload in a few seconds.';
  $('wg-psk-hint').textContent = wg.preshared_key_set ? 'A preshared key is set; leave empty to keep it.' : 'Leave empty for none.';
  $('admin-banner').hidden = !!state.admin_password_set;
  $('admin-open-warn').hidden = !!state.admin_password_set;
  $('current-field').hidden = !state.admin_password_set;
  /* the last firmware install did not finish: the flash holds no complete firmware, so the
   * device refuses every restart (a power cycle would leave it without a firmware) */
  if (state.firmware && state.firmware.cal_incomplete) msg($('st-apply'), 'The Wi-Fi calibration restore did not complete. The device will not restart or install firmware until it does: run "ramboot cal-restore" again from Telnet or the serial console. Do not power it off before that.', 'bad');
  else if (state.firmware && state.firmware.incomplete) msg($('st-apply'), 'The firmware install did not complete. The device will not restart until the firmware is installed again (Firmware update). Do not power it off before that.', 'bad');
  else if (state.busy) msg($('st-apply'), state.stage === 'waiting_group' ? 'Saved. Waiting for the group members before the Wi-Fi restarts…' : 'Applying settings…');
  else if (state.error) msg($('st-apply'), 'The last change failed (error ' + state.error + ').', 'bad');
  else msg($('st-apply'), netWarning(), 'bad');
}

function fetchState() {
  return fetch('/wifi_state.html?t=' + Date.now(), {cache: 'no-store', signal: AbortSignal.timeout(4000)}).then(function (r) { return r.json(); });
}
function refresh() {
  if (!stateReady || restarting) return Promise.resolve();	/* stateInit is still trying; or the device is restarting */
  return fetchState().then(function (s) { setState(s); renderStatus(); grpBanners(); }).then(null, function () {});
}
/* First read of the settings, retried until the device answers (busy, timeout) */
function stateInit() {
  var i = 0;
  function attempt() {
    i++;
    return fetchState().then(function (s) { settingsRev = s.settings_rev || ''; setState(s); return true; }, function () {
      if (signedOut) return false;
      msg($('st-apply'), 'Reading the device settings…');
      return delay(Math.min(i * 2000, 10000)).then(attempt);
    });
  }
  return attempt().then(function (ok) {
    if (!ok) return;
    stateReady = true;
    SETTINGS_TABS.forEach(function (id) { $(id).inert = false; });
    renderStatus(); grpBanners(); modOpen(); paneAttention(); grpTab();
  });
}
/* cards that need attention are open whatever was remembered: Access without an admin
 * password, the startup script after a failed line */
function paneAttention() {
  var need = {'h-admin': !state.admin_password_set, 'h-startup': (state.startup || []).some(function (l) { return l.command && !/^(ok|pending)$/.test(l.result || ''); })};
  Object.keys(need).forEach(function (id) { var d = pane(id); if (need[id] && d) d.open = true; });
}

/* The browser asks before a reload or a close when something would be lost: unsaved changes, or a
 * save or an upload in progress. The fields edited by the user are noted until the save that sends
 * them answers OK. The cards, lists and add forms of the modules tell by P.unsaved(). */
var GRP_FIELDS = /^grp-(role|key|[ca]-.*|restart-when)$/;	/* both Save buttons of the group send them all */
var UNSAVED = {
  'radio-save': /^(channel|radio-(power|bw|mode|prot|gi))$/, 'addr-save': /^addr-(mode|ip|mask|gw|dns)$/, 'rescue-save': /^rescue-(addr|wait)$/,
  'acl-save': /^acl-net\d+$/, 'dv-save': /^dv-(mac|name|ip|access|new-.*)$/, 'climits-save': /^cl-(down|up)$/,
  'fwr-save': /^fwr-(name|proto|action|src|src-ip|src-port|dest|dest-ip|dest-port|from|to|day\d)$/, 'pf-save': /^pf-(name|proto|ext|ip|int|wg|net.*)$/,
  'rt-save': /^rt-(dest|gw)$/, 'wg-form': /^wg-(enabled|address|peer|endpoint|port|keepalive|watchdog|dns|psk|psk-remove|wss|wss-(path|name|key))$/,
  'grp-share-save': GRP_FIELDS, 'grp-form': GRP_FIELDS, 'reboot-save': /^reboot-(mode|time)$/, 'uplink-wd-save': /^uplink-wd$/,
  'logging-save': /^(serial-quiet|drv-log)$/, 'log-save': /^log-server$/, 'admin-form': /^admin-(user|current|password|confirm)$/, 'token-form': /^token-name$/,
  'telnet-save': /^telnet-mode$/, 'tz-save': /^(tz-offset|time-server)$/, 'mdns-save': /^device-name$/, 'region-save': /^region$/,
  'led-save': /^led(-mode|-from|-to|-add|\d-(pin|level|func|remove))$/, 'btn-save': /^btn(-rst|-add|\d-(pin|level|short|long|remove))$/,
  'startup-form': /^startup-script$/
};
var SAVE_FORM = {'wg-save': 'wg-form', 'grp-save': 'grp-form', 'token-create': 'token-form'};
var edited = {}, editSeq = 0, saveKey = '', working = 0, leaving = false, unsavedHooks = [];
function noteEdit(id) {
  if (Object.keys(UNSAVED).some(function (k) { return UNSAVED[k].test(id); })) edited[id] = ++editSeq;
}
function dropEdits(key, upTo) {
  if (UNSAVED.hasOwnProperty(key)) Object.keys(edited).forEach(function (id) { if (edited[id] <= upTo && UNSAVED[key].test(id)) delete edited[id]; });
}
/* called when a save starts; the function returned, when it succeeds: what was edited meanwhile stays */
function saveStarted() {
  var key = saveKey, upTo = editSeq;
  return function () { dropEdits(key, upTo); };
}
/* p is a save or an upload in progress */
function busyWith(p) {
  function end() { working--; }
  working++;
  p.then(end, end);
  return p;
}
function reloadPage() {
  leaving = true;
  if (typeof location.reload === 'function') location.reload();
}
/* true when the page can be left without asking: it is reloading itself, the restart it waits for
 * has reached the device, or there is nothing to lose */
function mayLeave() {
  if (leaving || (restarting && restartTaken)) return true;
  return !working && !Object.keys(edited).length && !unsavedHooks.some(function (fn) { return fn(); });
}
if (document.addEventListener) {
  ['input', 'change'].forEach(function (type) {
    document.addEventListener(type, function (e) { if (e.target && e.target.id) noteEdit(e.target.id); }, true);
  });
  /* which save the user pressed; the buttons of the confirmation dialog leave it as it is */
  document.addEventListener('click', function (e) {
    var b = e.target && ((e.target.closest && e.target.closest('button')) || e.target), id = (b && b.id) || '';
    if (/^ask-/.test(id)) return;
    var cancel = /^(dv|pf|rt|fwr)-cancel$/.exec(id);
    if (cancel) dropEdits(cancel[1] + '-save', editSeq);
    if (/^(led|btn)(-add|\d-remove)$/.test(id)) noteEdit(id);
    else saveKey = SAVE_FORM[id] || id;
  }, true);
  document.addEventListener('submit', function (e) { if (e.target && UNSAVED.hasOwnProperty(e.target.id)) saveKey = e.target.id; }, true);
}
if (window.addEventListener) window.addEventListener('beforeunload', function (e) {
  if (mayLeave()) return;
  e.preventDefault();
  e.returnValue = '';
});

function post(url, body, timeout) {
  var guard = grpGuard(url, body), saved = savesSettings(url, body) ? saveStarted() : null;
  var p = !guard ? send(url, body, timeout) : guard.then(function (ok) { return ok ? send(url, body, timeout) : 'ERROR: Not saved.'; });
  if (saved) p.then(function (text) { if (/^(OK|\{"ok":true)/.test(text)) saved(); }, function () {});
  return saved ? busyWith(p) : p;
}
/* The revision of the settings the forms were filled from (settings_rev of the first
 * /wifi_state.html: a refresh never updates it). A save sends it and the device refuses it if
 * the settings changed since. After a save of this page the new one is read; the next save
 * waits for that. revDoubt: a save got no answer, or the new revision could not be read: the
 * page cannot tell its own change from one made by someone else, so the next save reads the
 * revision first and asks before it takes a new one. doubtShown: the banner says so. */
var settingsRev = '', revBusy = null, revDoubt = false, doubtShown = false;
function savesSettings(url, body) {
  function has(k) { return body && typeof body.get === 'function' ? body.get(k) : null; }
  if (!/^\/[a-z_]+_apply\.html$/.test(url)) return false;
  if (url === '/group_apply.html') return !has('SYNC') && !has('COMMAND');
  if (url === '/token_apply.html') return has('ACTION') !== 'status';
  if (url !== '/system_apply.html') return true;
  return !/^(reboot|factory|diag|trace|counters)$/.test(has('ACTION')) && has('OP') !== 'disconnect';
}
function staleBanner() {
  doubtShown = false;
  $('session-text').textContent = 'The settings changed on the device since this page was loaded. Nothing was saved: reload the page, then make the change again.';
  $('session-reload').textContent = 'Reload';
  $('session-banner').hidden = false;
}
function revAfter(text) {
  if (/^ERROR: the settings changed since/.test(text)) return staleBanner();
  if (!/^(OK|ERROR|\{"ok":true)/.test(text) || /^ERROR: HTTP /.test(text)) return;	/* JSON: token_apply */
  return readRev().then(function (rev) {
    if (rev) settingsRev = rev; else revDoubt = true;
    if (doubtShown && !signedOut) { $('session-banner').hidden = true; doubtShown = false; }
  });
}
/* the revision of the settings now on the device, '' if it cannot be read */
function readRev() {
  return fetch('/device_state.html?t=' + Date.now(), {cache: 'no-store', signal: AbortSignal.timeout(3000)}).then(function (r) { return r.json(); })
    .then(function (d) { return d.settings_rev || ''; }).then(null, function () { return ''; });
}
/* A save without an answer: it may be stored or not. The form is left as it is. */
function saveUnconfirmed() {
  revDoubt = true;
  return readRev().then(function (rev) {
    if (restarting || signedOut) return;	/* a restarting save tells its own outcome */
    $('session-text').textContent = 'The last save is not confirmed: the device did not answer. ' + (!rev ? 'Its settings could not be read either: check the connection, then save again.' :
      rev === settingsRev ? 'Its settings have not changed: save again.' :
      'Its settings have changed since this page was loaded, by that save or by someone else: reload to check them (the changes in the form are lost), or save again to write what the form shows.');
    $('session-reload').textContent = 'Reload';
    $('session-banner').hidden = false;
    doubtShown = true;
  });
}
function send(url, body, timeout) {
  var saves = !!settingsRev && savesSettings(url, body), done = null;
  if (saves && revBusy) return revBusy.then(function () { return send(url, body, timeout); });
  if (saves) revBusy = new Promise(function (r) { done = r; });
  function free() { if (done) { revBusy = null; done(); } }
  function put() {
    var opt = {method: 'POST', body: body, signal: AbortSignal.timeout(timeout || 8000)};
    if (saves) opt.headers = {'X-Settings-Rev': settingsRev};
    var answer = fetch(url, opt).then(function (r) {
      return r.text().then(function (t) {
        var text = t.trim();
        /* an error page of the server (413, 431, 500...) is not a message for the user */
        if (r.ok === false && !/^(OK|ERROR)/.test(text)) return 'ERROR: HTTP ' + r.status;
        return text;
      });
    });
    if (saves) answer.then(function (text) { var p = revAfter(text); if (p) p.then(free); else free(); },
      function (err) { if (netError(err)) saveUnconfirmed().then(free, free); else free(); });
    return answer;
  }
  if (!saves || !revDoubt) return put();
  return readRev().then(function (rev) {
    if (!rev) { free(); return 'ERROR: Not saved: the device does not answer, and the last save is not confirmed.'; }
    function go() {
      settingsRev = rev;
      revDoubt = false;
      return put();
    }
    function notSaved() { free(); return 'ERROR: Not saved.'; }
    if (rev === settingsRev) return go();
    if (asked) return notSaved();	/* another question is open */
    return new Promise(function (resolve) {
      ask({title: 'Save anyway?', text: 'The last save of this page was not confirmed, and the settings on the device have changed since: ' +
          'by that save or by someone else. Saving now writes what this form shows.', action: 'Save anyway', risk: true},
        function () { resolve(go()); }, function () { resolve(notSaved()); });
    });
  });
}
/* post() that must answer OK: the text of an ERROR answer is the message of the error */
function postOK(url, body, timeout) {
  return post(url, body, timeout).then(function (text) {
    if (text !== 'OK') throw new Error(text.replace(/^ERROR:\s*/, ''));
    return text;
  });
}
/* the promise, then f whatever the outcome (finally) */
function fin(p, f) { return p.then(function (v) { f(); return v; }, function (e) { f(); throw e; }); }

/* Saves that restart the device. The answer may never arrive (the Wi-Fi drops while the device
 * restarts, or the request times out), so after a network failure the uptime of
 * /device_state.html tells whether the device really restarted. */
var restarting = false, restartOps = 0;	/* restarts being waited for: a save that ends must not clear the flag of another */
var restartTaken = false;	/* the device answered OK, went away or is holding its restart back */
function netError(err) { return err.name === 'TimeoutError' || err.name === 'TypeError' || err.name === 'AbortError'; }
/* uptime in seconds; false if the device does not answer, Infinity if it gives none */
function devUptime() {
  return fetch('/device_state.html?t=' + Date.now(), {cache: 'no-store', signal: AbortSignal.timeout(3000)}).then(function (r) { return r.json(); })
    .then(function (d) {
      groupWait = d.group_wait || 0;
      return typeof d.uptime === 'number' ? d.uptime : Infinity;
    }, function () { groupWait = 0; return false; });
}
var groupWait = 0;	/* seconds a group controller still holds its restart back for the members */
function groupWaitText() { return 'Waiting for the group members to receive the change before restarting (up to ' + groupWait + ' s).'; }
/* Waits for the restart: 'back' (uptime lower than before, or the device went away and answers
 * again), 'down' (still away when the time is over), 'unchanged' (it never restarted; with
 * probing, after about 20 s). moved: the address changes, so the device is not expected back
 * at this one: 'down' is enough. */
function waitRestart(base, probing, moved, waiting) {
  var down = false, t0 = Date.now(), i = 0;
  function step() {
    if (!(i < 60 && Date.now() - t0 < 150000)) return Promise.resolve(down ? 'down' : 'unchanged');
    return delay(2000).then(devUptime).then(function (up) {
      var k = i++;
      if (up === false || groupWait > 0) restartTaken = true;
      if (up === false) { down = true; if (moved) return 'down'; }
      else if (down || (base !== false && up < base)) return 'back';
      else if (groupWait > 0) {	/* not restarting yet: the limits count from the end of the wait */
        t0 = Date.now(); i = 0;
        if (waiting) waiting();
      } else if (probing && k >= 9) return 'unchanged';
      return step();
    });
  }
  return step();
}
/* The text for the outcome; true when the restart is confirmed. sent: the device answered OK.
 * o.text: what was saved; o.moved: how to find the device when its address changes (no reload);
 * o.after: runs when confirmed; o.bad: text when it did not restart. */
function restartDone(out, sent, base, o) {
  var wait = Promise.resolve('down'), held = '';
  restarting = true; restartOps++;
  if (sent) restartTaken = true;
  devPrev = null; clPrev = null;	/* the counters start again with the restart */
  if (!o.moved || !sent) {
    msg(out, o.text + ' Waiting for the device… keep this page open.');
    wait = waitRestart(base, !sent, !!o.moved, function () { msg(out, o.text + ' ' + groupWaitText() + ' Keep this page open.'); });
  } else if (state && state.group_role === 'controller') {
    wait = devUptime().then(function () {	/* the new address comes later when the group is waited for */
      if (groupWait > 0) held = ' ' + groupWaitText();
      return 'down';
    });
  }
  return fin(wait, function () { restarting = --restartOps > 0; if (!restarting) restartTaken = false; }).then(function (res) {
    if (res === 'unchanged' && !sent) {
      msg(out, 'Not confirmed: the device did not restart. ' + (o.bad || 'The change was probably not saved: reload this page and check.'), 'bad');
      return false;
    }
    if (o.after) o.after();
    if (o.moved) msg(out, o.text + held + ' ' + o.moved, 'good');
    else if (res === 'back') {
      msg(out, 'The device restarted. Reloading the page…', 'good');
      reloadPage();
    } else if (res === 'down') msg(out, o.text + ' The device is not answering yet: reconnect to its network, then reload this page.', sent ? 'good' : '');
    else msg(out, o.text + ' The device has not gone offline yet: reload this page in about a minute.', 'good');
    return true;
  });
}
/* POST that restarts the device: btn is disabled until the end. url/body/ms as post(). */
function saveRestart(out, btn, url, body, o) {
  var base, sent = false, focused = document.activeElement === btn, saved = saveStarted();
  btn.disabled = true;
  return busyWith(fin(devUptime().then(function (b) {
    base = b;
    return postOK(url, body, o.ms || 5000).then(function () { sent = true; }, function (err) {
      if (!netError(err)) { msg(out, err.message || 'Could not save.', 'bad'); if (o.failed) o.failed(err.message); return 'stop'; }
    });
  }).then(function (stop) {
    if (stop === 'stop') return false;
    return restartDone(out, sent, base, o).then(function (done) { if (done) saved(); return done; });
  }), function () {
    btn.disabled = false;
    /* disabling the button dropped the focus on the body */
    if (focused && (!document.activeElement || document.activeElement === document.body)) btn.focus();
  }));
}

function copyText(text) {
  var t = document.createElement('textarea'), ok = false;
  t.value = text; t.setAttribute('readonly', ''); t.style.position = 'fixed'; t.style.opacity = '0';
  document.body.appendChild(t);
  try { t.select(); ok = !!document.execCommand('copy'); } catch (e) {}
  t.remove();
  return ok;
}
var stateLoaded = stateInit();	/* the periodic refresh() is started by refreshStart() */

/* Level used to colour values: ok below warn, warning below bad, then critical */
function lvl(v, warn, bad) { return v >= bad ? 'bad' : v >= warn ? 'warn' : 'good'; }
function setTile(id, pct, text, warn, bad) {
  var v = $(id + '-v'); $(id).value = pct; v.textContent = text; v.className = 't-value ' + lvl(pct, warn, bad);
}
/* Signal quality towards the main router: level 1-5, rating and advice */
function upQuality(rssi) {
  if (!rssi) return [0, 'unknown', ''];
  if (rssi >= -55) return [5, 'excellent', ''];
  if (rssi >= -65) return [4, 'good', ''];
  if (rssi >= -72) return [3, 'fair', 'Moving the extender a little closer to the main router would make it faster.'];
  if (rssi >= -80) return [2, 'weak', 'The extender is far from the main router: move it closer, halfway between the router and the area to cover.'];
  return [1, 'very weak', 'The connection may drop: move the extender much closer to the main router.'];
}
/* recoveries of the Wi-Fi radio since start ("radio" of the device state, sent only when there
 * were some): beacon queue flushes per network, resets of the packet engine and DMA */
function radioText(r, list) {
  if (!r) return '';
  var beacons = (r.bcn || []).map(function (n, i) { 
    var x = (list || []).filter(function (y) { return y.net === i + 1; })[0] || {net: i + 1};
    return n ? ifName(x, list) + ' \u00d7' + n : '';
  }).filter(Boolean).join(', ');
  function resets(label, n, failed) { return n || failed ? label + ' ' + (n || 0) + (failed ? ' (' + failed + ' failed)' : '') : ''; }
  var parts = [beacons && 'beacon queue flushes ' + beacons, resets('engine resets', r.pse, r.pse_fail), resets('DMA resets', r.dma, r.dma_fail)].filter(Boolean);
  return parts.length ? 'Wi-Fi radio recoveries since start: ' + parts.join(' \u00b7 ') : '';
}
function devExtra(d) {
  var pill = $('hdr-pill'), rep = state && state.mode === 'repeater';
  $('h-uplink').textContent = rep || d.uplink ? 'Connection to the main router' : 'Network connection';
  $('up-hero').hidden = !(rep || d.uplink);
  if (d.uplink) {
    var q = upQuality(d.uplink.rssi);
    $('up-sig').className = 'sig q' + q[0];
    $('up-main').textContent = q[1].charAt(0).toUpperCase() + q[1].slice(1);
    var sm = document.createElement('small'); sm.textContent = d.uplink.rssi ? d.uplink.rssi + ' dBm' : ''; $('up-main').appendChild(sm);
    $('up-sub').textContent = (d.uplink.rate ? d.uplink.rate + ' Mbps link · ' : '') + d.uplink.bssid;
    $('up-hint').textContent = q[2];
    pill.hidden = false; pill.textContent = 'Uplink ' + q[1]; pill.className = 'pill ' + (q[0] >= 4 ? 'good' : q[0] === 3 ? 'warn' : 'bad');
  } else {
    $('up-hint').textContent = '';
    if (rep) {
      $('up-sig').className = 'sig'; $('up-main').textContent = 'Not connected';
      $('up-sub').textContent = 'The extender is trying to reach ' + (state.uplink || 'the main router') + '.';
      $('up-hint').textContent = 'Check the network name and password under Network.';
    }
    pill.hidden = !rep; pill.textContent = 'Uplink down'; pill.className = 'pill bad';
  }
  if (d.stack_pct >= 0) {
    setTile('dev-stk', d.stack_pct, d.stack_pct + '%', 70, 85);
    $('dev-stk-txt').textContent = 'busiest: ' + d.stack_thread + ' (' + devBytes(d.stack_used) + ' of ' + devBytes(d.stack_size) + ')';
  }
  var radio = radioText(d.radio, d.interfaces);
  $('dev-radio').hidden = !radio;
  $('dev-radio').textContent = radio;
  if (d.macs) { $('det-mac-eth').textContent = d.macs.eth0; $('det-mac-wifi').textContent = d.macs.ra0; $('det-mac-up').textContent = d.macs.apcli0; }
  if (d.dns) $('det-dns').textContent = d.dns.length ? d.dns.join(', ') : 'none';
  $('up-hist-box').hidden = !(rep || d.uplink);
  upHist(d);
  evRender(d);
}
/* Uplink signal over the last hour (one sample every 30 s; 0 dBm = not connected).
 * Fixed scale from -35 (top) to -95 dBm (bottom), with the bands of the rating at the top
 * (excellent, good, fair, weak, very weak); time fixed to one hour, the newest sample
 * on the right; link speed dashed on its own scale. */
function upHist(d) {
  var h = d.uplink_hist || [], svg = $('up-hist-svg'), NS = 'http://www.w3.org/2000/svg';
  var step = d.uplink_hist_step || 30, slots = Math.round(3600 / step), W = 240, H = 60;
  /* box closed: the page does not even ask for the data (devLoad adds &hist=1 only when open) */
  if (!$('up-hist-box').open || !d.uplink_hist) return;
  if (!h.length) { $('up-hist-txt').textContent = 'No samples yet: one every ' + step + ' s.'; return; }
  function el(tag, attrs, cls) {
    var n = document.createElementNS(NS, tag), k;
    for (k in attrs) n.setAttribute(k, attrs[k]);
    if (cls) n.setAttribute('class', cls);
    svg.appendChild(n);
    return n;
  }
  var y = function (dbm) { return Math.max(0, Math.min(H, -35 - dbm)); };	/* -35 -> 0, -95 -> 60 */
  var x = function (i) { return W - (h.length - 1 - i) * W / (slots - 1); };
  while (svg.firstChild) svg.removeChild(svg.firstChild);
  /* bands: excellent >= -55, good >= -65, fair >= -72, weak >= -80, very weak below */
  [[-35, -55, 'z5'], [-55, -65, 'z4'], [-65, -72, 'z3'], [-72, -80, 'z2'], [-80, -95, 'z1']].forEach(function (z) {
    el('rect', {x: 0, y: y(z[0]), width: W, height: y(z[1]) - y(z[0])}, z[2]);
  });
  [-55, -65, -72, -80].forEach(function (v) { el('line', {x1: 0, x2: W, y1: y(v), y2: y(v)}, 'grid'); });
  el('line', {x1: W / 2, x2: W / 2, y1: 0, y2: H}, 'grid');
  var rhi = 0, lo = 0, hi = -200, rlo = 1e9, down = 0, segs = [], rsegs = [], cur = [], rcur = [], last = null;
  h.forEach(function (sm) { if (sm[0] && sm[1] > rhi) rhi = sm[1]; });
  var rmax = Math.max(72, Math.ceil(rhi / 50) * 50);
  h.forEach(function (sm, i) {
    var px = x(i).toFixed(2);
    if (!sm[0]) {
      down++;
      el('rect', {x: Math.max(0, x(i) - W / (slots - 1) / 2), y: H - 4, width: W / (slots - 1), height: 4}, 'down');
      if (cur.length) { segs.push(cur); rsegs.push(rcur); cur = []; rcur = []; }
      return;
    }
    lo = Math.min(lo, sm[0]); hi = Math.max(hi, sm[0]); rlo = Math.min(rlo, sm[1]);
    cur.push(px + ',' + y(sm[0]).toFixed(2));
    rcur.push(px + ',' + (H - 2 - sm[1] * (H - 6) / rmax).toFixed(2));
    last = [px, y(sm[0]).toFixed(2)];
  });
  if (cur.length) { segs.push(cur); rsegs.push(rcur); }
  rsegs.forEach(function (sg) { if (sg.length > 1) el('polyline', {points: sg.join(' ')}, 'rate-line'); });
  segs.forEach(function (sg) { if (sg.length > 1) el('polyline', {points: sg.join(' ')}, 'sig-line'); });
  if (last && h[h.length - 1][0]) el('line', {x1: last[0], x2: last[0], y1: last[1], y2: last[1]}, 'now');
  var mins = Math.round(h.length * step / 60);
  $('up-hist-txt').textContent = (mins < 60 ? 'Collecting: ' + mins + ' of 60 min. ' : 'Last hour: ') +
    (hi > -200 ? 'signal ' + lo + ' to ' + hi + ' dBm (' + upQuality(lo)[1] + (lo !== hi ? ' to ' + upQuality(hi)[1] : '') + '), link speed ' + rlo + ' to ' + rhi + ' Mbps (dashed line, top = ' + rmax + ' Mbps)' : 'no connection') +
    (down ? '; not connected for ' + Math.round(down * step / 60) + ' min' : '') + '.';
}
/* Traffic history (last hour), kept only in this browser (localStorage): the device
 * stores nothing. Each refresh gives the bytes since the previous one; they are spread
 * over 15 s slots by time, so any refresh interval works and the slots nobody measured
 * (page closed, other tab, refresh off) stay empty and are drawn as gaps, not as zero.
 * Slot: [bytes in (received / download), bytes out (sent / upload), seconds measured]. */
var TH_SLOT = 15, TH_SLOTS = 240, TH_KEY = 'trafficHistory';
var TH_COLORS = ['#3b7dd8', '#e0782f', '#2f9e6a', '#c94f86', '#8a63d2', '#bf9a1c', '#2aa1b3', '#8c8c8c'];
var TH_IFCOLOR = {apcli0: TH_COLORS[0], ra0: TH_COLORS[1], eth0: TH_COLORS[2], eth1: TH_COLORS[4],
  ra1: TH_COLORS[3], ra2: TH_COLORS[5], ra3: TH_COLORS[6], ra4: '#d4544a', ra5: '#6b8e23', ra6: '#9c6b4e'};
var TH = {ifs: {}, cl: {}, clcov: {}}, thView = {cl: {dir: 2, sel: ''}, 'if': {dir: 2, sel: ''}};	/* per chart: dir 0 in, 1 out, 2 both; sel '' all, or one item */
try {
  var thRaw = JSON.parse(localStorage.getItem(TH_KEY) || 'null');
  if (thRaw && thRaw.v === 1) TH = {ifs: thRaw.ifs || {}, cl: thRaw.cl || {}, clcov: thRaw.clcov || {}};
  var thV = JSON.parse(localStorage.getItem(TH_KEY + 'View') || 'null');
  ['cl', 'if'].forEach(function (g) { var v = thV && thV[g]; if (v) thView[g] = {dir: [0, 1, 2].indexOf(v.dir) >= 0 ? v.dir : 2, sel: typeof v.sel === 'string' ? v.sel : ''}; });
} catch (e) {}
function thNow() { return Date.now() / 1000; }
/* bytes a/b measured between t0 and t1 (seconds), spread over the slots by time */
function thAdd(slots, t0, t1, a, b) {
  for (var k = Math.floor(t0 / TH_SLOT); k * TH_SLOT < t1; k++) {
    var ov = Math.min(t1, (k + 1) * TH_SLOT) - Math.max(t0, k * TH_SLOT), f = ov / (t1 - t0), s = slots[k];
    if (ov <= 0) continue;
    if (!s) s = slots[k] = [0, 0, 0];
    s[0] += a * f; s[1] += b * f; s[2] += ov;
  }
}
function thPrune() {
  var old = Math.floor(thNow() / TH_SLOT) - TH_SLOTS;
  function prune(o) { for (var k in o) if (+k < old) delete o[k]; }
  Object.keys(TH.ifs).forEach(function (n) { prune(TH.ifs[n].s); if (!Object.keys(TH.ifs[n].s).length) delete TH.ifs[n]; });
  Object.keys(TH.cl).forEach(function (m) { prune(TH.cl[m].s); if (!Object.keys(TH.cl[m].s).length) delete TH.cl[m]; });
  prune(TH.clcov);
}
function thSave() {
  thPrune();
  try {
    localStorage.setItem(TH_KEY, JSON.stringify({v: 1, ifs: TH.ifs, cl: TH.cl, clcov: TH.clcov}, function (k, v) {
      return typeof v === 'number' ? Math.round(v) : v;
    }));
  } catch (e) {}
}
/* a usable interval: not too long (the page was away) and no counter restart
 * (device restarted: the difference looks like a wrap, far beyond 1 Gbit/s) */
/* One name per interface, the same in the device table, the traffic history and the radio
 * recoveries line: the SSID for a Wi-Fi network. The network number is added only when the SSID
 * alone would not tell which interface it is. list: all the interfaces of the reading */
function ifName(x, list) {
  function base(y) { return y.net ? y.ssid || 'Network ' + y.net : {eth0: 'Ethernet', apcli0: 'Uplink', eth1: 'WAN'}[y.name] || y.label || y.name; }
  var name = base(x);
  if (!x.net || !x.ssid) return name;
  var taken = name === 'Uplink' || name === 'Ethernet' || (list || []).some(function (y) { return y.net !== x.net && base(y) === name; });
  return taken ? name + ' (network ' + x.net + ')' : name;
}
function ifTip(x) {
  return x.net ? ['network ' + x.net, x.nat ? 'NAT' : 'bridge', x.off ? 'switched off' : ''].filter(Boolean).join(' \u00b7 ') : '';
}
function thOk(dt) { return dt > 0 && dt <= 180; }
function thSane(bytes, dt) { return bytes / dt < 125e6; }
function thSampleIfs(list, t) {
  /* the stored names follow the current ones even when there is no sample to add */
  list.forEach(function (x) {
    var h = TH.ifs[x.name];
    if (h) { h.n = ifName(x, list); h.tip = ifTip(x); }
  });
  if (!devPrev) return;
  var dt = (t - devPrev.t) / 1000, t1 = t / 1000;
  if (!thOk(dt)) return;
  list.forEach(function (x) {
    var old = devPrev.ifs[x.name];
    if (!old) return;
    var rx = devDelta(x.rx, old.rx), tx = devDelta(x.tx, old.tx);
    if (!thSane(rx, dt) || !thSane(tx, dt)) return;
    var h = TH.ifs[x.name] || (TH.ifs[x.name] = {s: {}});
    h.n = ifName(x, list);
    h.tip = ifTip(x);
    thAdd(h.s, t1 - dt, t1, rx, tx);
  });
  thSave();
  thDraw('if');
}
function thSampleCl(list, t) {
  if (!clPrev) return;
  var dt = (t - clPrev.t) / 1000, t1 = t / 1000;
  if (!thOk(dt)) return;
  thAdd(TH.clcov, t1 - dt, t1, 0, 0);	/* drawn at the end */
  list.forEach(function (c) {
    var old = clPrev.c[c.mac];
    if (!old || c.connected < old.connected) return;	/* new or reassociated: counters restarted */
    var dn = devDelta(c.tx, old.tx), up = devDelta(c.rx, old.rx);
    if (!thSane(dn, dt) || !thSane(up, dt)) return;
    var h = TH.cl[c.mac] || (TH.cl[c.mac] = {s: {}});
    h.n = c.name || c.ip || c.mac;
    thAdd(h.s, t1 - dt, t1, dn, up);
  });
  thSave();
  thDraw('cl');
}
/* "12 Mbit/s", "850 kbit/s" from bytes per second */
function thBits(bps) {
  var b = bps * 8;
  if (b >= 1e6) return (b / 1e6).toFixed(b < 1e7 ? 1 : 0) + ' Mbit/s';
  return (b / 1e3).toFixed(b < 1e4 ? 1 : 0) + ' kbit/s';
}
/* top of the scale (bytes/s): 1, 2, 5 x 10^n bit/s, at least 100 kbit/s */
function thNice(bps) {
  var b = Math.max(bps * 8 * 1.05, 1e5), p = Math.pow(10, Math.floor(Math.log10(b))), m = [1, 2, 5, 10].find(function (v) { return v * p >= b; });
  return m * p / 8;
}
function thScaleLabels(id, max) {
  var y = $(id);
  y.textContent = '';
  [[1, 4], [0.5, 50]].forEach(function (v) {
    var sp = document.createElement('span');
    sp.style.top = v[1] + '%';
    sp.textContent = thBits(max * v[0]).replace(' kbit/s', 'k').replace(' Mbit/s', 'M');
    y.appendChild(sp);
  });
}
/* chart frame: background grid, x/y mapping of a slot and a value */
function thFrame(svgId, max) {
  var svg = $(svgId), NS = 'http://www.w3.org/2000/svg', W = 240, H = 60, k1 = Math.floor(thNow() / TH_SLOT);
  while (svg.firstChild) svg.removeChild(svg.firstChild);
  var f = {
    k0: k1 - TH_SLOTS + 1, k1: k1,
    x0: function (k) { return Math.max(0, W - (thNow() - k * TH_SLOT) * W / 3600); },
    x1: function (k) { return Math.min(W, W - (thNow() - (k + 1) * TH_SLOT) * W / 3600); },
    y: function (v) { return H - Math.min(v, max) * (H * 0.96) / max; },
    el: function (tag, attrs, cls, style) {
      var n = document.createElementNS(NS, tag), a;
      for (a in attrs) n.setAttribute(a, attrs[a]);
      if (cls) n.setAttribute('class', cls);
      if (style) n.setAttribute('style', style);
      svg.appendChild(n);
      return n;
    }
  };
  [H * 0.04, H * 0.52].forEach(function (yy) { f.el('line', {x1: 0, x2: W, y1: yy, y2: yy}, 'grid'); });
  f.el('line', {x1: W / 2, x2: W / 2, y1: 0, y2: H}, 'grid');
  return f;
}
/* runs of consecutive measured slots: [[k, ...], ...] */
function thRuns(f, measured) {
  var runs = [], cur = [];
  for (var k = f.k0; k <= f.k1; k++) {
    if (measured(k)) cur.push(k);
    else if (cur.length) { runs.push(cur); cur = []; }
  }
  if (cur.length) runs.push(cur);
  return runs;
}
/* step line of one series (value per slot, null = not measured) */
function thLine(f, val, color, tx) {
  thRuns(f, function (k) { return val(k) != null; }).forEach(function (run) {
    var pts = [];
    run.forEach(function (k) { var yy = f.y(val(k)).toFixed(2); pts.push(f.x0(k).toFixed(2) + ',' + yy, f.x1(k).toFixed(2) + ',' + yy); });
    f.el('polyline', {points: pts.join(' ')}, 'th-line' + (tx ? ' tx' : ''), 'stroke:' + color);
  });
}
function thMinutes(cov) {
  var n = 0, k1 = Math.floor(thNow() / TH_SLOT);
  for (var k in cov) if (+k > k1 - TH_SLOTS) n += cov[k];
  return Math.round(n / 60);
}
function thStats(slots, i) {
  var bytes = 0, cov = 0, peak = 0, k1 = Math.floor(thNow() / TH_SLOT);
  for (var k in slots) {
    var s = slots[k];
    if (+k <= k1 - TH_SLOTS || !s[2]) continue;
    var v = i === 2 ? s[0] + s[1] : s[i];
    bytes += v; cov += s[2];
    if (s[2] >= 5) peak = Math.max(peak, v / s[2]);	/* a few seconds at most: not a peak */
  }
  return {bytes: bytes, avg: cov ? bytes / cov : 0, peak: peak};
}
function thCovered(minutes) {
  return minutes >= 59 ? '' : 'Measured for ' + minutes + ' of the last 60 min: only while this page is open on Status and refreshing. ';
}
/* One chart for devices (Wi-Fi clients) or interfaces. All: devices as stacked areas
 * (busiest at the bottom), interfaces as one line each (not stacked: the same traffic
 * crosses several interfaces); the direction chosen at the top (both added up, in, out).
 * Same controls in both charts (interfaces under the Device table, clients under their list).
 * One item: in as a solid line, out dashed. For devices in = download (to the device),
 * out = upload; for interfaces in = received, out = sent, as seen by this device. */
function thSaveView() { try { localStorage.setItem(TH_KEY + 'View', JSON.stringify(thView)); } catch (e) {} }
function thChip(parent, text, pressed, color, sub, onClick) {
  var b = document.createElement('button');
  b.type = 'button'; b.className = 'th-chip'; b.setAttribute('aria-pressed', pressed ? 'true' : 'false');
  if (color) { var dot = document.createElement('b'); dot.style.background = color; b.appendChild(dot); }
  b.appendChild(document.createTextNode(text));
  if (sub) { var sm = document.createElement('small'); sm.textContent = sub; b.appendChild(sm); }
  if (onClick) b.addEventListener('click', onClick); else b.disabled = true;
  parent.appendChild(b);
  return b;
}
function thDraw(g0) {
  if (!$('th-' + g0 + '-box').open) return;
  var V = thView[g0], id = function (x) { return $('th-' + g0 + '-' + x); }, isCl = g0 === 'cl', src = isCl ? TH.cl : TH.ifs, k1 = Math.floor(thNow() / TH_SLOT), k, max = 0;
  var words = isCl ? ['Download', 'Upload'] : ['Received', 'Sent'];
  if (V.sel && !src[V.sel]) V.sel = '';
  var single = V.sel, dir = V.dir;
  /* direction: meaningless with one item (both lines are drawn) */
  var dirs = id('dirs');
  dirs.textContent = '';
  [['All', 2], [words[0], 0], [words[1], 1]].forEach(function (d) {
    var b = thChip(dirs, d[0], !single && dir === d[1], '', '', single ? null : function () { V.dir = d[1]; thSaveView(); thDraw(g0); });
    if (single) b.className += ' off';
  });
  /* measured slots: the client poll for devices, any interface for interfaces */
  var cov = {};
  if (isCl) { for (k in TH.clcov) cov[k] = TH.clcov[k][2]; }
  else Object.keys(TH.ifs).forEach(function (n) { var sl = TH.ifs[n].s; for (var kk in sl) cov[kk] = Math.max(cov[kk] || 0, sl[kk][2]); });
  var mins = thMinutes(cov);
  /* items: interfaces in a fixed order and color; devices by traffic, the seven busiest
   * with their own color, the others in one band (in "All") */
  var order = ['apcli0', 'ra0', 'ra1', 'ra2', 'ra3', 'ra4', 'ra5', 'ra6', 'eth0', 'eth1'], groups;
  if (isCl) {
    var macs = Object.keys(TH.cl).map(function (m) { return [m, thStats(TH.cl[m].s, dir).bytes]; }).sort(function (a, b) { return b[1] - a[1]; });
    groups = macs.slice(0, 7).map(function (m, i) { return {keys: [m[0]], name: TH.cl[m[0]].n, color: TH_COLORS[i], bytes: m[1]}; });
    if (macs.length > 7) groups.push({keys: macs.slice(7).map(function (m) { return m[0]; }), name: (macs.length - 7) + ' other devices', color: TH_COLORS[7],
      bytes: macs.slice(7).reduce(function (a, m) { return a + m[1]; }, 0)});
  } else {
    groups = Object.keys(TH.ifs).sort(function (a, b) { return order.indexOf(a) - order.indexOf(b); })
      .map(function (n) { return {keys: [n], name: TH.ifs[n].n, tip: TH.ifs[n].tip, color: TH_IFCOLOR[n] || TH_COLORS[7], bytes: thStats(TH.ifs[n].s, dir).bytes}; });
  }
  var items = id('items');
  items.textContent = '';
  thChip(items, 'All', !single, '', '', function () { V.sel = ''; thSaveView(); thDraw(g0); });
  groups.forEach(function (g) {
    var one = g.keys.length === 1, b = thChip(items, g.name, single === g.keys[0], g.color, devBytes(g.bytes),
      one ? function () { V.sel = V.sel === g.keys[0] ? '' : g.keys[0]; thSaveView(); thDraw(g0); } : null);
    if (g.tip) b.title = g.tip;
    if (single && single !== g.keys[0]) b.className += ' off';
  });
  if (!groups.length) {
    thFrame('th-' + g0 + '-svg', thNice(0)); thScaleLabels('th-' + g0 + '-y', thNice(0));
    id('txt').textContent = mins ? thCovered(mins) + 'No ' + (isCl ? 'client' : 'interface') + ' traffic in the last hour.' : 'No samples yet: they are taken at every refresh of this page, while the Status tab is open.';
    return;
  }
  /* value (bytes/s) of a slot: null = not measured; a device absent while the page was measuring = 0 */
  function val(key, kk, i) {
    var s = src[key].s[kk];
    if (s && s[2]) return (i === 2 ? s[0] + s[1] : s[i]) / (isCl && cov[kk] ? cov[kk] : s[2]);
    return isCl && cov[kk] ? 0 : null;
  }
  var f;
  if (single) {
    var g1 = groups.find(function (g) { return g.keys[0] === single; }), color = g1 ? g1.color : TH_COLORS[7];
    for (k = k1 - TH_SLOTS + 1; k <= k1; k++) max = Math.max(max, val(single, k, 0) || 0, val(single, k, 1) || 0);
    max = thNice(max); thScaleLabels('th-' + g0 + '-y', max); f = thFrame('th-' + g0 + '-svg', max);
    [1, 0].forEach(function (i) { thLine(f, function (kk) { return val(single, kk, i); }, color, i === 1); });
    var a = thStats(src[single].s, 0), b = thStats(src[single].s, 1);
    id('txt').textContent = thCovered(mins) + src[single].n + ': ' + words[0].toLowerCase() + ' ' + thBits(a.avg) + ' on average (peak ' + thBits(a.peak) + ', ' + devBytes(a.bytes) +
      '), ' + words[1].toLowerCase() + ' ' + thBits(b.avg) + ' (peak ' + thBits(b.peak) + ', ' + devBytes(b.bytes) + '). Solid line ' + words[0].toLowerCase() + ', dashed ' + words[1].toLowerCase() + '.';
    return;
  }
  function gval(g, kk) { return g.keys.reduce(function (t, key) { return t + (val(key, kk, dir) || 0); }, 0); }
  if (isCl) {
    for (k = k1 - TH_SLOTS + 1; k <= k1; k++) if (cov[k]) max = Math.max(max, groups.reduce(function (t, g) { return t + gval(g, k); }, 0));
    max = thNice(max); thScaleLabels('th-' + g0 + '-y', max); f = thFrame('th-' + g0 + '-svg', max);
    thRuns(f, function (kk) { return cov[kk]; }).forEach(function (run) {
      var base = run.map(function () { return 0; });
      groups.forEach(function (g) {
        var top = run.map(function (kk, i) { return base[i] + gval(g, kk); }), up = [], down = [];
        run.forEach(function (kk, i) {
          up.push(f.x0(kk).toFixed(2) + ',' + f.y(top[i]).toFixed(2), f.x1(kk).toFixed(2) + ',' + f.y(top[i]).toFixed(2));
          down.unshift(f.x1(kk).toFixed(2) + ',' + f.y(base[i]).toFixed(2), f.x0(kk).toFixed(2) + ',' + f.y(base[i]).toFixed(2));
        });
        if (top.some(function (v, i) { return v > base[i]; })) f.el('polygon', {points: up.concat(down).join(' ')}, 'th-area', 'fill:' + g.color);
        base = top;
      });
    });
  } else {
    for (k = k1 - TH_SLOTS + 1; k <= k1; k++) groups.forEach(function (g) { max = Math.max(max, val(g.keys[0], k, dir) || 0); });
    max = thNice(max); thScaleLabels('th-' + g0 + '-y', max); f = thFrame('th-' + g0 + '-svg', max);
    groups.forEach(function (g) { thLine(f, function (kk) { return val(g.keys[0], kk, dir); }, g.color, false); });
  }
  var what = dir === 2 ? words[0].toLowerCase() + ' + ' + words[1].toLowerCase() : words[dir].toLowerCase();
  var n = isCl ? Object.keys(TH.cl).length : groups.length;
  id('txt').textContent = thCovered(mins) + (isCl
    ? n + (n === 1 ? ' device' : ' devices') + ', ' + what + ' ' + devBytes(groups.reduce(function (t, g) { return t + g.bytes; }, 0)) + ' in total; the busiest at the bottom.'
    : what.charAt(0).toUpperCase() + what.slice(1) + ' per interface, one line each (not added up: the same traffic crosses several interfaces).') +
    ' Touch a name to see only that one.';
}

/* Recent events (newest at the top) */
function evRender(d) {
  var list = $('ev-list'), ev = d.events || [];
  while (list.firstChild) list.removeChild(list.firstChild);
  if (!ev.length) { var li0 = document.createElement('li'); li0.textContent = 'No events yet.'; list.appendChild(li0); return; }
  ev.forEach(function (e) {
    var li = document.createElement('li'), tm = document.createElement('time');
    tm.textContent = e.time || clDuration(e.ago) + ' ago';
    li.appendChild(tm);
    li.appendChild(document.createTextNode(e.text));
    if (/^(Restarting|Low memory|Stack of|Network buffers at|Main router connection lost)/.test(e.text)) li.className = 'warn-text';
    list.appendChild(li);
  });
}

/* Device state: CPU, memory and traffic (GET /device_state.html) */
var devPrev = null, devCpuReady = false;
function devBytes(n) {
  var u = ['B', 'KB', 'MB', 'GB', 'TB'], i = 0;
  while (n >= 1024 && i < u.length - 1) { n /= 1024; i++; }
  return (i ? n.toFixed(n < 10 ? 1 : 0) : String(Math.round(n))) + ' ' + u[i];
}
function devRate(b) { return b == null ? '–' : devBytes(b) + '/s'; }
/* total sent as [high, low] 32-bit halves; low32 when the firmware does not send it */
function devTotal(pair, low32) { return pair ? pair[0] * 4294967296 + pair[1] : low32; }
function devDelta(now, old) { var d = now - old; return d < 0 ? d + 4294967296 : d; }
/* the user has the focus inside the table, or text selected in it: rebuilding the rows would lose both */
function tableInUse(box) {
  var a = document.activeElement, s = window.getSelection ? window.getSelection() : null;
  if (!box.contains) return false;
  if (asking(box)) return true;
  if (a && a !== document.body && box.contains(a)) return true;
  return !!(s && s.rangeCount && !s.isCollapsed && s.anchorNode && box.contains(s.anchorNode));
}
/* rate from two counter readings; '–' when it is not credible (counters restarted: reset, device restart) */
function devSpeed(now, old, dt) { var d = devDelta(now, old); return thSane(d, dt) ? devRate(d / dt) : '–'; }
/* CPU averages over 1, 5 and 15 minutes (tenths of a percent), each with its interval:
 * "1 min 7% · 5 min 4% · 15 min 2%"; without them (older firmware) the 10 s figure */
function cpuAverages(d) {
  if (d.cpu_1m == null) return d.cpu_10s + '% over 10 s';
  return [['1 min', d.cpu_1m], ['5 min', d.cpu_5m], ['15 min', d.cpu_15m]].map(function (x) {
    return x[0] + ' ' + Math.round((+x[1] || 0) / 10) + '%';
  }).join(' · ');
}
/* rescue address in use, from the last device state; the saved one until it is known. Empty in the
 * device state: a NAT network, or the device's own address, has its range */
var devRescue;
function rescueNow() {
  var ip = devRescue !== undefined ? devRescue || 'not in use' : (state && state.rescue_address || '192.168.11.1/24').replace(/\/.*/, '');
  document.querySelectorAll('.rescue-now').forEach(function (el) { el.textContent = ip; });
}
function devLoad() {
  if (restarting) return Promise.resolve();
  return fetch('/device_state.html?t=' + Date.now() + ($('up-hist-box').open ? '&hist=1' : ''), {cache: 'no-store', signal: AbortSignal.timeout(4000)}).then(function (r) { return r.json(); }).then(function (d) {
    var t = Date.now(), list = d.interfaces || [], body = $('dev-ifs');
    /* Ethernet port bridged with a Wi-Fi uplink: eth0 and eth1 are two views of the same port
     * (both get the bridge's broadcasts, received frames are all marked eth0): show it once */
    if (state && state.uplink_type === 'wifi' && state.ethernet === 'internet')
      list = list.filter(function (x) { return x.name !== 'eth1'; });
    if (d.ip !== undefined) {
      var bits = (d.netmask || '').split('.').reduce(function (n, o) { return n + ((+o).toString(2).match(/1/g) || []).length; }, 0);
      var src = {dhcp: 'from the main router (DHCP)', rescue: 'rescue address, no DHCP lease', 'static': 'fixed'}[d.ip_source] || '';
      $('dev-ip').textContent = d.ip ? d.ip + (bits ? '/' + bits : '') + (src ? ' — ' + src : '') + (d.rescue_ip && d.ip !== d.rescue_ip ? '; also reachable at ' + d.rescue_ip : '') : 'none yet';
      $('dev-gw').textContent = d.gateway || '–';
    }
    devRescue = d.rescue_ip;
    rescueNow();
    devExtra(d);
    $('dev-cpu').value = d.cpu_1s || 0;
    devCpuReady = !!d.cpu_ready;
    $('dev-cpu-v').textContent = d.cpu_ready ? d.cpu_1s + '%' : '…';
    $('dev-cpu-v').className = 't-value ' + (d.cpu_ready ? lvl(d.cpu_10s, 60, 85) : '');
    $('dev-cpu-txt').textContent = d.cpu_ready ? cpuAverages(d) : 'measuring';
    if (d.mem_total) {
      var used = d.mem_total - d.mem_free, pct = Math.round(used * 100 / d.mem_total);
      $('dev-mem').value = pct;
      $('dev-mem-v').textContent = pct + '%'; $('dev-mem-v').className = 't-value ' + lvl(pct, 75, 90);
      $('dev-mem-txt').textContent = devBytes(used) + ' of ' + devBytes(d.mem_total) + ' · free block ' + devBytes(d.mem_largest);
    }
    if (d.net_cluster_total) {
      var cl = Math.round((d.net_cluster_total - d.net_cluster_free) * 100 / d.net_cluster_total);
      var mb = d.net_mbuf_total ? Math.round((d.net_mbuf_total - d.net_mbuf_free) * 100 / d.net_mbuf_total) : 0;
      $('dev-net').value = Math.max(cl, mb);
      $('dev-net-v').textContent = Math.max(cl, mb) + '%'; $('dev-net-v').className = 't-value ' + lvl(Math.max(cl, mb), 70, 90);
      var peak = Math.max(d.net_cluster_peak ? Math.round(d.net_cluster_peak * 100 / d.net_cluster_total) : 0, d.net_mbuf_total && d.net_mbuf_peak ? Math.round(d.net_mbuf_peak * 100 / d.net_mbuf_total) : 0);
      $('dev-net-txt').textContent = 'packets ' + cl + '% · headers ' + mb + '%' + (peak ? ' · peak ' + peak + '%' : '') + (d.net_drops ? ' · headers full ' + d.net_drops + '×' : '') + (d.net_cluster_drops ? ' · packets full ' + d.net_cluster_drops + '×' : '');
    }
    if (d.fds_max) {
      $('dev-fds').value = Math.round(d.fds * 100 / d.fds_max);
      $('dev-fds-v').textContent = String(d.fds); $('dev-fds-v').className = 't-value ' + lvl(d.fds * 100 / d.fds_max, 70, 90);
      $('dev-fds-txt').textContent = 'of ' + d.fds_max + ' sockets and files';
    }
    if (d.fw_total) {
      $('dev-fw').value = d.fw_used ? Math.round(d.fw_used * 100 / d.fw_total) : 0;
      $('dev-fw-v').textContent = d.fw_used ? Math.round(d.fw_used * 100 / d.fw_total) + '%' : '–';
      $('dev-fw-txt').textContent = d.fw_used ? devBytes(d.fw_used) + ' of ' + devBytes(d.fw_total) + ' (installed image)' : 'no valid image in flash';
    }
    var target = tableInUse(body) ? document.createElement('tbody') : body;	/* the rows are built anyway, then dropped */
    if (target === body) body.textContent = '';
    list.forEach(function (x) {
      var old = devPrev && devPrev.ifs[x.name], dt = devPrev ? (t - devPrev.t) / 1000 : 0, tr = document.createElement('tr');
      var now = old && dt > 0;
      var name = ifName(x, list);
      [name + (x.up || x.net ? '' : ' (down)'),
       now ? devSpeed(x.rx, old.rx, dt) : '–', now ? devSpeed(x.tx, old.tx, dt) : '–',
       devBytes(devTotal(x.rx_total, x.rx)), devBytes(devTotal(x.tx_total, x.tx))].forEach(function (v, i) {
        var td = document.createElement(i ? 'td' : 'th');
        if (!i) {	/* the name, row header; a long one wraps (SSID: text only) */
          var nm = document.createElement('span');
          nm.className = 'if-name'; nm.textContent = v; td.appendChild(nm);
          td.scope = 'row'; td.title = x.net ? name + ' \u00b7 ' + ifTip(x) : v;
        } else {
          td.textContent = v; td.className = 'nowrap';
        }
        tr.appendChild(td);
      });
      if (x.net && x.off) {	/* switched off: greyed row with a visible badge */
        var badge = document.createElement('span');
        badge.className = 'fwr-badge'; badge.textContent = 'off';
        tr.className = 'if-off';
        tr.children[0].appendChild(badge);
      }
      target.appendChild(tr);
    });
    thSampleIfs(list, t);
    devPrev = {t: t, ifs: {}, ip: d.ip, netmask: d.netmask, gateway: d.gateway};
    list.forEach(function (x) { devPrev.ifs[x.name] = x; });
    msg($('dev-msg'), 'Updated ' + new Date().toLocaleTimeString() + (refreshEvery() === '0' ? ' (auto-refresh off).' : ' while the Status tab is open.'));
  }).then(null, function () { msg($('dev-msg'), 'Could not read the device state.', 'bad'); });
}


/* Wi-Fi clients (GET /clients.html): signal, traffic, IP and name when known */
var clPrev = null;
function clDuration(s) {
  if (s < 60) return s + ' s';
  if (s < 3600) return Math.floor(s / 60) + ' min';
  if (s < 86400) return Math.floor(s / 3600) + ' h ' + Math.floor(s % 3600 / 60) + ' min';
  return Math.floor(s / 86400) + ' d ' + Math.floor(s % 86400 / 3600) + ' h';
}
function clSignal(td, rssi) {
  var level = !rssi ? 0 : rssi >= -55 ? 4 : rssi >= -65 ? 3 : rssi >= -75 ? 2 : 1;
  var words = ['unknown', 'weak', 'fair', 'good', 'excellent'], bars = document.createElement('span');
  bars.className = 'bars'; bars.setAttribute('aria-hidden', 'true'); td.className = 'nowrap';
  [4, 7, 10, 14].forEach(function (h, i) {
    var b = document.createElement('i'); b.style.height = h + 'px'; if (i >= level) b.className = 'off'; bars.appendChild(b);
  });
  td.appendChild(bars);
  td.appendChild(document.createTextNode(' ' + (rssi ? rssi + ' dBm' : '')));
  var sub = document.createElement('span'); sub.className = 'sub'; sub.textContent = words[level]; td.appendChild(sub);
}
/* "65 Mbit/s, 20 MHz, MCS 7, Short GI" from the driver's PHY word (MODE bits 13-15,
 * ShortGI bit 9, BW bits 7-8, MCS bits 0-5) */
function clPhy(rate, w) {
  if (!rate) return ['–', ''];
  var mode = (w >> 13) & 7, parts = [];
  if (mode >= 2) {
    parts.push(((w >> 7) & 3) ? '40 MHz' : '20 MHz', 'MCS ' + (w & 63));
    if ((w >> 9) & 1) parts.push('Short GI');
  } else parts.push(mode === 0 ? '802.11b' : '802.11g');
  return [rate + ' Mbit/s', parts.join(', ')];
}
function clCell(tr, main, sub) {
  var td = document.createElement('td'); td.textContent = main;
  if (sub) { var s = document.createElement('span'); s.className = 'sub'; s.textContent = sub; td.appendChild(s); }
  tr.appendChild(td); return td;
}
/* Disconnect a client (it may reconnect), block it, allow it, name it or give it a fixed address
 * (ACTION=client; the last four are saved in the Devices list at once) */
var clSeq = 0, clPending = 0, clReading = false, clUndoing = false, clUndo = null, clUndoTimer = null;
function clUndoHide() { clearTimeout(clUndoTimer); clUndo = null; $('undo-toast').hidden = true; }
function clUndoShow(text, button) {
  clearTimeout(clUndoTimer);
  $('undo-text').textContent = text; $('undo-btn').hidden = !button; $('undo-toast').hidden = false;
}
function clUndoExpire() { clUndoTimer = setTimeout(clUndoHide, 10000); }
/* the outcome of an action: the readings of the list leave it in place for 10 s */
var clNote = null;
function clSay(text, kind) { clNote = {text: text, kind: kind, until: Date.now() + 10000}; msg($('cl-msg'), text, kind); }
/* what a device list holds for a client, to tell whether it changed after the action */
function clFind(list, mac) { return list.filter(function (d) { return d.mac === mac.toLowerCase(); })[0]; }
function clEntry(list, mac) {
  var d = clFind(list, mac) || {name: '', ip: '', access: 'default', nets: []};
  return [d.acc, d.name, JSON.stringify(d.ip), JSON.stringify(d.off)].join('|');
}
/* from the settings s just read: the requests that put back the entry as it was before Block or Allow,
 * and the entry they leave; null when an undo could not be exact: list not read, or managed by the
 * group (the controller replaces it) */
function clBefore(s, op, mac, name, net) {
  if (!s.devices || (s.group_role === 'member' && grpParse(s.group_managed || '').clients)) return null;
  var d = clFind(s.devices, mac), steps = [['remove', null]], list = [];
  if (d) {
    steps = [['access', d.acc]];
    if (name != null) steps.push(['name', d.name || '']);
    list.push({mac: d.mac, name: d.name, acc: d.acc, ip: d.ip, off: d.off});
  }
  dvOne(list, true, op, mac.toLowerCase(), name, null, net);
  return {steps: steps, after: clEntry(list, mac)};
}
function clOfferUndo(text, mac, label, before) {
  clUndo = {mac: mac, label: label, steps: before.steps, after: before.after};
  $('undo-btn').disabled = false;
  clUndoShow(text, true);
  clUndoExpire();
}
$('undo-btn').addEventListener('click', function () {
  var u = clUndo;
  if (!u || clUndoing) return;
  clUndo = null;
  function failed(text) {
    clUndoShow(text, false); clUndoExpire();
    clSay(text, 'bad');
  }
  var done = 0;
  clUndoing = true; $('undo-btn').disabled = true;
  clUndoShow('Undoing…', false);
  /* the device is asked: the page's copy may be old, or come from a poll sent before the action */
  return fetchState().then(function (now) {
    if (!now.devices) throw new Error();
    return now.devices;
  }).then(null, function () { throw new Error('the device list could not be read.'); }).then(function (list) {
    if (restarting || clEntry(list, u.mac) !== u.after) {
      clUndoing = false;
      return failed(u.label + ' has changed since: nothing was undone.');
    }
    return u.steps.reduce(function (p, s) {
      return p.then(function () {
        var body = new URLSearchParams();
        body.set('ACTION', 'client'); body.set('OP', s[0]); body.set('MAC', u.mac);
        if (s[1] != null) body.set(s[0] === 'access' ? 'ACC' : 'NAME', s[1]);
        return postOK('/system_apply.html', body).then(function () { done++; dvMergeState(s[0], u.mac, s[0] === 'access' ? null : s[1], null, 0, s[0] === 'access' ? s[1] : null); });
      });
    }, Promise.resolve()).then(function () {
      clUndoing = false; clUndoHide();
      clSay(u.label + ': the change was undone.', 'good');
      setTimeout(clLoad, 1500);
    });
  }).then(null, function (err) {
    clUndoing = false;
    failed((done ? 'Only partly undone: ' : 'Could not undo: ') + (err.message || 'no answer from the device.'));
    if (done) setTimeout(clLoad, 1500);
  });
});
function clAction(op, mac, label, c, saved, from) {
  var net = +c.network || 0;
  if (clUndoing) return clSay('Wait: the previous change is being undone.', 'bad');
  if (clReading) return clSay('Wait: the previous change is being sent.', 'bad');
  /* an entry that differs between networks is changed only on the client's one (dvAccessAfter) */
  var only = net && !/^(A{7}|B{7}|D{7})$/.test(saved.acc) ? ' on network ' + net + ' only' : '';
  var where = only ? only + ' (see Network → Devices)' : '';
  /* the name learned from the traffic goes with a first allow or block */
  var learned = (op === 'allow' || op === 'block') && !dvSaved(mac).name && c.name ? dvCleanName(c.name) || null : null;
  function refused(text) { clSay(text, 'bad'); }
  if (op === 'block') {
    return ask({title: 'Block ' + label + ' (' + mac + ')?', text: 'It will be disconnected and refused ' +
      (where ? where.slice(1) : 'on the networks open to everyone') + '.', action: 'Block', from: from}, function () { return run(learned, null); });
  }
  if (op === 'name') {
    return ask({title: 'Name of ' + label, text: 'Up to 16 bytes, without ; | =. Leave it empty to remove the name.', action: 'Save name', from: from,
      input: {label: 'Name', value: saved.name || dvCleanName(c.name || ''), refused: refused,
        check: function (v) { return dvNameOK(v.trim()) ? '' : 'The name may have up to 16 bytes (fewer with accented letters), without ; | =.'; }}},
      function (v) { return run(v.trim(), null); });
  }
  if (op === 'fixip') {
    return ask({title: 'Fixed address of ' + label, text: 'Leave it empty to remove the fixed address.', action: 'Save address', from: from,
      input: {label: 'IP address', value: c.ip || (saved.ip || {})[net] || '', refused: refused, check: function (v) {
        var ip = v.trim();
        if (!ip && net && !(saved.ip || {})[net] && !(saved.off || {})[net]) return label + ' has no fixed address on this network: nothing removed (see Network → Devices).';
        if (ip && !IPV4.test(ip)) return 'Address: four numbers 0-255, for example 10.0.1.50.';
        if (ip && !dvNetOf(ip)) return ip + ' is not an address this device hands out (router, gateway and NAT networks): reserve it on the main router.';
        if (ip && (state.devices || []).some(function (d) { return d.mac !== mac && (d.ip || {})[dvNetOf(ip)] === ip; })) return ip + ' is already the fixed address of another device.';
        return '';
      }}}, function (v) { return run(null, v.trim()); });
  }
  return run(learned, null);
  function run(name, ip) {
    var body = new URLSearchParams();
    body.set('ACTION', 'client'); body.set('OP', op); body.set('MAC', mac);
    if (name != null) body.set('NAME', name);
    if (ip != null) body.set('IP', ip);
    if (net && (op === 'allow' || op === 'block' || op === 'default' || op === 'fixip')) body.set('NET', net);
    clUndoHide();
    /* with another action still unanswered the list does not tell the previous state */
    var seq = ++clSeq, undoable = (op === 'allow' || op === 'block') && !clPending;
    clPending++;
    function sendAction(before) {
      return postOK('/system_apply.html', body).then(function () {
        clPending--;
        if (op !== 'disconnect') dvMergeState(op, mac, name, ip, net);
        if (before && seq === clSeq) clOfferUndo(label + (op === 'block' ? ' blocked' : ' allowed') + only + '.', mac, label, before);
        clSay(op === 'block' ? label + ' blocked' + where + '. Unblock it under Network → Devices.'
          : op === 'allow' ? label + (where ? ' allowed' + where + '.' : ' allowed: it may join the networks open only to the allowed devices (Network → Devices).')
          : op === 'default' ? label + ' is back to the default access.'
          : op === 'name' ? (name ? label + ' named ' + name + '.' : 'Name removed.')
          : op === 'fixip' ? (ip ? label + ' gets ' + ip + ' from its next request (reconnect it to apply at once).' : 'Fixed address removed.')
          : label + ' disconnected; it may connect again.', 'good');
        setTimeout(clLoad, 1500);
      }, function (err) { clPending--; throw err; }).then(null, function (err) { clSay(err.message || 'Could not apply.', 'bad'); });
    }
    if (!undoable) return sendAction(null);
    /* the previous state is read now: the entry may have been saved elsewhere since the last reading.
     * No other action meanwhile, so the requests leave in the order of the clicks */
    clReading = true;
    return fetchState().then(function (s) { return clBefore(s, op, mac, name, net); }).then(null, function () { return null; })
      .then(function (before) { clReading = false; return sendAction(before); });
  }
}
var IPV4 = /^(25[0-5]|2[0-4]\d|1?\d?\d)(\.(25[0-5]|2[0-4]\d|1?\d?\d)){3}$/;
function getJSON(url) {
  return fetch(url + '?t=' + Date.now(), {cache: 'no-store', signal: AbortSignal.timeout(6000)}).then(function (r) { return r.json(); });
}
/* one line of a list: text, status badge, on/off and remove buttons */
function listItem(ul, text, status, good, on, toggle, remove) {
  var li = document.createElement('li'), span = document.createElement('span'), badge = document.createElement('span');
  var t = document.createElement('button'), x = document.createElement('button');
  span.textContent = text + ' ';
  badge.className = 'fwr-badge ' + (good ? 'good' : on ? 'warn' : '');
  badge.textContent = status;
  t.type = x.type = 'button'; t.className = x.className = 'mini secondary';
  t.textContent = on ? 'Turn off' : 'Turn on'; x.textContent = 'Remove';
  t.addEventListener('click', toggle); x.addEventListener('click', remove);
  li.appendChild(span); li.appendChild(badge); li.appendChild(t); li.appendChild(x); ul.appendChild(li);
}
function listEmpty(ul, text) { ul.textContent = ''; var li = document.createElement('li'); li.textContent = text; ul.appendChild(li); }

/* Group of devices: what a member applies from the group (state.group_managed, for example
 * "wifi:1,3;clients;fw;time;admin;maint") is said on the panes it concerns, where those settings
 * are locked (a disabled fieldset) until "Edit anyway", and a save of
 * one of them on a member asks first (grpGuard, from post). The Group tab's code (/group.js) is
 * loaded the first time the tab is shown, like firewall.js: groupTab(ui) gets this page's
 * helpers and returns {tab}, called at each tab change and once the settings are read. */
var GRP_CATS = ['clients', 'fw', 'time', 'admin', 'maint'];
var GRP_NAMES = {clients: 'devices and client limits', fw: 'traffic rules', time: 'time, LEDs and buttons', admin: 'admin credentials', maint: 'maintenance and logging'};
function grpParse(s) {
  var r = {wifi: []};
  GRP_CATS.forEach(function (c) { r[c] = false; });
  (s || '').split(';').forEach(function (t) {
    var m = /^wifi(?::([1-7](?:,[1-7])*))?$/.exec(t);
    if (m) r.wifi = m[1] ? m[1].split(',').map(Number) : [1];
    else if (GRP_CATS.indexOf(t) >= 0) r[t] = true;
  });
  return r;
}
function grpNets(list) { return (list.length > 1 ? 'Wi-Fi networks ' : 'Wi-Fi network ') + list.join(', '); }
function grpDescribe(s) {
  var g = grpParse(s), out = [];
  if (g.wifi.length) out.push(grpNets(g.wifi));
  GRP_CATS.forEach(function (c) { if (g[c]) out.push(GRP_NAMES[c]); });
  return out.length ? out.join(', ') : 'nothing';
}
/* "Edit anyway": the cards unlocked until the page is reloaded or the group manages something else */
var GRP_PANES = ['networks', 'rssi', 'clients', 'devices', 'firewall', 'time', 'leds', 'buttons', 'admin', 'restart', 'log', 'telnet'];
var GRP_FOCUS = {rssi: 'net1-head', clients: 'cl-down', devices: 'dv-open', firewall: 'fwr-add', time: 'tz-offset', leds: 'led-mode', buttons: 'btn-rst',
  admin: 'admin-user', restart: 'reboot-mode', log: 'log-server', telnet: 'telnet-mode'};
var grpOpen = {}, grpOpenFor = '';
/* networks: only the shared ones, and the minimum signal (a client limit) of each; their boxes are built by network.js */
function grpLockNets(shared, limits) {
  [1, 2, 3, 4, 5, 6, 7].forEach(function (n) {
    var body = $('net' + n + '-body'), on = $('net' + n + '-on'), rssi = $('net' + n + '-rssi-lock'), lock = shared.indexOf(n) >= 0;
    if (!body) return;
    /* network 1: its address settings are never shared, only the fields with a lock of their own are */
    if (n === 1) ['guest', 'ssid', 'security', 'password', 'isolate'].forEach(function (f) { $('net1-lock-' + f).disabled = lock; });
    else $('net' + n + '-lock-top').disabled = $('net' + n + '-lock-bottom').disabled = lock;
    /* the switch is outside the box; left alone otherwise (a switch being applied is disabled) */
    if (lock || on.grpLocked) on.disabled = on.grpLocked = lock;
    rssi.disabled = limits;
  });
}
GRP_PANES.forEach(function (k) {
  $('grp-e-' + k).addEventListener('click', function () {
    grpOpen[k] = true;
    grpBanners();
    /* the button is gone: the keyboard goes on from the first field (the box header for the networks) */
    var el = $(k === 'networks' ? 'net' + grpParse(state.group_managed).wifi[0] + '-head' : GRP_FOCUS[k]);
    if (el && el.focus) el.focus();
  });
});
function grpBanners() {
  clGroupShow();
  var now = state.group_role === 'member' && state.group_managed || '';
  if (now !== grpOpenFor) { grpOpen = {}; grpOpenFor = now; }
  var member = state.group_role === 'member' && !!state.group_managed, g = grpParse(member ? state.group_managed : '');
  var tail = ' A change made here is replaced at the next sync.';
  [['networks', g.wifi.length, 'From the group: ' + grpNets(g.wifi) + ' (name, security, password, client isolation, on/off; networks 2–7 also address, access, schedule and VLAN) come from the controller: change them there. The other networks' +
      (g.wifi.indexOf(1) >= 0 ? ' and the address settings of network 1' : '') + ' stay this device’s.' + tail],
    ['rssi', g.clients, 'From the group: the minimum signal of each network (“Refuse clients weaker than”) comes from the controller: change it there.' + tail],
    ['clients', g.clients, 'From the group: the speed limits come from the controller: change them there.' + tail],
    ['devices', g.clients, 'From the group: the devices (names, fixed addresses, access) and who may connect come from the controller: change them there.' + tail],
    ['firewall', g.fw, 'From the group: the traffic rules come from the controller: change them there.' + tail],
    ['time', g.time, 'From the group: the time zone comes from the controller (name and region stay this device’s).' + tail],
    ['leds', g.time, 'From the group: the LED mode and the LED functions come from the controller.' + tail],
    ['buttons', g.time, 'From the group: the button actions come from the controller.' + tail],
    ['admin', g.admin, 'From the group: user name and password come from the controller: change them there.' + tail],
    ['restart', g.maint, 'From the group: the daily restart and the restart without the main router come from the controller (this device restarts a few minutes after the time set there).' + tail],
    ['log', g.maint, 'From the group: the remote syslog server comes from the controller.' + tail],
    ['telnet', g.maint, 'From the group: Telnet on or off comes from the controller.' + tail]].forEach(function (b) {
    var k = b[0], el = $('grp-m-' + k), on = !!(member && b[1]), lock = on && !grpOpen[k] && !(k === 'rssi' && grpOpen.networks), fs = $('grp-f-' + k);
    el.hidden = !on;
    el.textContent = b[2];
    $('grp-e-' + k).hidden = !lock;
    if (fs) fs.disabled = lock;
  });
  /* "Edit anyway" of the networks unlocks their minimum signal menus too */
  grpLockNets(member && !grpOpen.networks ? g.wifi : [], !!(member && g.clients && !grpOpen.rssi && !grpOpen.networks));
}
/* the category a save changes: by page, or by ACTION of /system_apply.html */
var GRP_SAVES = {'/setup_apply.html': 'wifi', '/admin_apply.html': 'admin', '/fw_apply.html': 'fw'};
var GRP_ACTIONS = {time: 'time', led: 'time', button: 'time', netoff: 'wifi', clientlimits: 'clients', client: 'clients', wifiaccess: 'clients', devices: 'clients',
  log: 'maint', telnet: 'maint', uplink_wd: 'maint', reboot_at: 'maint'};
/* null: nothing to ask; otherwise a promise of the answer */
function grpGuard(url, body) {
  if (state.group_role !== 'member' || !state.group_managed) return null;
  var cat = GRP_SAVES[url] || (url === '/system_apply.html' && body && typeof body.get === 'function' ? GRP_ACTIONS[body.get('ACTION')] : '');
  var g = grpParse(state.group_managed);
  if (!cat || !(cat === 'wifi' ? g.wifi.length : g[cat])) return null;
  var ok = false;
  return Promise.resolve(ask({title: 'Change a setting that comes from the group?', action: 'Save here anyway',
    text: 'From the group: ' + (cat === 'wifi' ? grpNets(g.wifi) : GRP_NAMES[cat]) + '. The controller replaces a change made here at its next sync (within about a minute): change it on the controller instead.' + (url === '/setup_apply.html' ? ' The address range stays on this device.' : '')}, function () { ok = true; })).then(function () { return ok; });
}
function grpTab() {
  if (grp) return grp.tab();
  if (currentTab !== 'group' || !stateReady || grpLoading) return;
  grpLoading = true;
  var s = document.createElement('script');
  function failed() {
    grpLoading = false;
    if (s.parentNode) s.parentNode.removeChild(s);
    msg($('grp-msg'), 'Could not load the Group tab: select another tab and this one again to retry.', 'bad');
  }
  s.onload = function () {
    if (typeof glob.groupTab !== 'function') return failed();
    grpLoading = false;
    grp = glob.groupTab({$: $, msg: msg, badField: badField, unbad: unbad, post: post, getJSON: getJSON, delay: delay, asciiKey: asciiKey, copyText: copyText, pane: pane,
      ask: ask, asking: asking, parse: grpParse, nets: grpNets, describe: grpDescribe, banners: grpBanners, names: GRP_NAMES, cats: GRP_CATS,
      saveRestart: saveRestart, busyWith: busyWith, state: function () { return state; }, visible: function () { return currentTab === 'group' && stateReady; }});
    grp.tab();
  };
  s.onerror = failed;
  s.src = '/group.js';
  document.body.appendChild(s);
}

var DV_NAME_BYTES = 16;
function dvSaved(mac) {
  var d = (state.devices || []).filter(function (x) { return x.mac === mac.toLowerCase(); })[0];
  return d || {mac: mac, name: '', acc: 'DDDDDDD', ip: {}, off: {}};
}
/* a name the firmware takes: no control characters, ';' '|' or '=', at most 16 bytes */
function dvCleanName(name) {
  var out = '', enc = new TextEncoder();
  Array.from(String(name).replace(/[;|=\u0000-\u001f\u007f]/g, '').trim()).some(function (ch) {
    if (enc.encode(out + ch).length > DV_NAME_BYTES) return true;
    out += ch; return false;
  });
  return out;
}
function dvNameOK(name) { return !/[;|=\u0000-\u001f\u007f]/.test(name) && new TextEncoder().encode(name).length <= DV_NAME_BYTES; }
/* The periodic refresh waits while the pointer is over the client table or the table is in use: a
 * button must not move or be replaced under it. The rows built meanwhile are shown on leaving. A touch
 * does not count as hovering. Every other load (first one, Refresh now, a client action) draws at once. */
var clHover = false, clLate = null;
function clShow(rows) {
  var body = $('cl-list');
  clLate = null;
  body.textContent = '';
  Array.prototype.slice.call(rows.children).forEach(function (tr) { body.appendChild(tr); });
}
function clFlush() { if (clLate && !clHover && !tableInUse($('cl-list'))) clShow(clLate); }
$('cl-list').addEventListener('pointerenter', function (e) { clHover = e.pointerType !== 'touch'; });
$('cl-list').addEventListener('pointerleave', function () { clHover = false; clFlush(); });
$('cl-list').addEventListener('focusout', function () { setTimeout(clFlush, 0); });	/* after the focus has moved */
/* "Whole group" (GET /group_clients.html): a choice of this browser only, off until it is made.
 * clAsked: the view of the last load, null before the first one */
var clGroupOn = false, clAsked = null;
try { clGroupOn = localStorage.getItem('clGroup') === '1'; } catch (e) {}
function clInGroup() { return state.group_role === 'controller' || state.group_role === 'member'; }
function clWhole() { return clGroupOn && clInGroup(); }
function clGroupShow() {
  $('cl-group-row').hidden = !clInGroup();
  $('cl-group').checked = clGroupOn;
  if (!clWhole()) $('cl-group-note').hidden = true;
  if (clAsked !== null && clAsked !== clWhole()) clLoad();
}
$('cl-group').addEventListener('change', function () {
  clGroupOn = !!this.checked;
  try { localStorage.setItem('clGroup', clGroupOn ? '1' : '0'); } catch (e) {}
  clGroupShow();
});
/* mac is how a repeater with address node shows device upstream (one MAC per client): the
 * node's first 3 bytes with the local bit, the device's last 3 (group_client_translated) */
function clTranslated(mac, node, device) {
  var b = parseInt(node.slice(0, 2), 16);
  return (b & 2) === 0 && parseInt(mac.slice(0, 2), 16) === (b | 2) &&
    mac.slice(2, 9) === node.slice(2, 9) && mac.slice(9) === device.slice(9);
}
/* a local client that is another device of the group, or one of its clients, translated */
function clViaRepeater(g, mac) {
  return g.nodes.some(function (n) {
    var via = String(n.mac).toLowerCase();
    return !n.self && n.state === 'ok' && (clTranslated(mac, via, via) || g.clients.some(function (d) {
      return String(d.node).toLowerCase() === via && clTranslated(mac, via, d.mac.toLowerCase());
    }));
  });
}
/* The clients of the other devices. moved: those still in the local list (the driver keeps a
 * client that left for some minutes) that the group gives to another device, and those that
 * are a repeater further down under a translated address */
function clRemote(g, list) {
  var nodes = {}, here = {}, own = {}, seen = {}, out = {rows: [], moved: {}};
  if (!g) return out;
  g.nodes.forEach(function (n) { nodes[String(n.mac).toLowerCase()] = n; });
  list.forEach(function (c) { here[c.mac.toLowerCase()] = true; });
  g.clients.forEach(function (c) { if (c.self) own[c.mac.toLowerCase()] = true; });
  Object.keys(here).forEach(function (mac) { if (clViaRepeater(g, mac)) out.moved[mac] = true; });
  g.clients.forEach(function (c) {
    var mac = c.mac.toLowerCase(), node = nodes[String(c.node).toLowerCase()] || {};
    if (c.self || own[mac] || seen[mac]) return;
    if (here[mac]) {
      if (node.state !== 'ok') return;
      out.moved[mac] = true;
    }
    seen[mac] = true;
    out.rows.push({c: c, on: node.name || c.node});
  });
  return out;
}
function clGroupWarn(g) {
  var out = [];
  if (!g) out.push('Could not read the client list of the group: only this device is shown.');
  else {
    g.nodes.forEach(function (n) {
      if (!n.self && n.state !== 'ok') out.push((n.name || n.mac) + (n.state === 'stale' ? ': client list out of date.' : ': client list not available.'));
    });
    if (g.complete === false && !out.length) out.push('Some devices of the group may be missing.');
  }
  return out.join(' ');
}
var CL_WIFI_SVG = '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M2.5 9a14 14 0 0 1 19 0M6 12.5a9 9 0 0 1 12 0M9.5 16a4 4 0 0 1 5 0" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round"/><circle cx="12" cy="19" r="1.6" fill="currentColor"/></svg>';
/* the first cells of a row, local or remote: network, device, signal */
function clRowStart(tr, c, shown) {
  /* Network: badge with the network name, like the OpenWrt station list */
  var tdNet = clCell(tr, ''), badge = document.createElement('div'), nm = document.createElement('span'), nn = document.createElement('small');
  tdNet.className = 'c-net'; tdNet.setAttribute('data-label', 'Network');
  badge.className = 'netbadge';
  badge.innerHTML = CL_WIFI_SVG;
  nm.textContent = c.ssid || ('Network ' + c.network); nn.textContent = 'network ' + c.network;
  badge.appendChild(nm); badge.appendChild(nn); tdNet.appendChild(badge);
  /* Device: name, IP, MAC */
  var tdDev = clCell(tr, shown || c.ip || 'Unknown device', (shown && c.ip ? c.ip + ' · ' : '') + c.mac);
  tdDev.className = 'c-dev'; tdDev.setAttribute('data-label', 'Device');
  /* Signal: box with bars, dBm and a word */
  var tdSig = clCell(tr, ''), box = document.createElement('div');
  clSignal(box, c.rssi); box.className = 'sigbox'; tdSig.appendChild(box);
  tdSig.className = 'c-sig'; tdSig.setAttribute('data-label', 'Signal');
  return tdDev;
}
function clWhere(td, text) {
  var s = document.createElement('span'); s.className = 'sub where'; s.textContent = text; td.appendChild(s);
}
function clRemoteRow(r) {
  var c = r.c, tr = document.createElement('tr');
  tr.className = 'remote';
  clWhere(clRowStart(tr, c, dvSaved(c.mac).name || c.name), 'on ' + r.on);
  [['c-rate', 'Speed now', '–'], ['c-act', 'Traffic total', '–'], ['c-conn', 'Connected', clDuration(c.connected)], ['right c-btn', 'Actions', '–']].forEach(function (x) {
    var td = clCell(tr, x[2]); td.className = x[0]; td.setAttribute('data-label', x[1]);
  });
  return tr;
}
function clLoad(periodic) {
  if (restarting) return Promise.resolve();
  var whole = clWhole();
  clAsked = whole;
  function get(url) {
    return fetch(url + '?t=' + Date.now(), {cache: 'no-store', signal: AbortSignal.timeout(4000)}).then(function (r) { return r.json(); });
  }
  var local = get('/clients.html'), group = !whole ? null : get('/group_clients.html').then(function (g) {
    return !g.error && g.nodes && g.clients ? g : null;
  }).then(null, function () { return null; });
  return Promise.all([local, group]).then(function (res) {
    if (whole !== clWhole()) return;	/* the view changed meanwhile: another load is on its way */
    var d = res[0], g = res[1];
    var t = Date.now(), list = d.clients || [], target = document.createElement('tbody');
    var remote = clRemote(g, list), mine = list.filter(function (c) { return !remote.moved[c.mac.toLowerCase()]; });
    if (!mine.length && !remote.rows.length) {
      var tr0 = document.createElement('tr'); clCell(tr0, 'No Wi-Fi clients connected.').colSpan = 7; target.appendChild(tr0);
    }
    mine.forEach(function (c) {
      var tr = document.createElement('tr'), old = clPrev && clPrev.c[c.mac], dt = clPrev ? (t - clPrev.t) / 1000 : 0;
      var saved = dvSaved(c.mac), shown = saved.name || c.name, here = saved.acc.charAt(c.network - 1);	/* the saved name first, the learned one as fallback */
      var tdDev = clRowStart(tr, c, shown);
      if (g) clWhere(tdDev, 'this device');
      /* Rates: towards the device (driver TX) and from it (last frame received) */
      var tdRate = clCell(tr, ''); tdRate.className = 'c-rate'; tdRate.setAttribute('data-label', 'Speed now');
      [['↓ ', c.rate, c.tx_phy], ['↑ ', c.rx_rate, c.rx_phy]].forEach(function (r) {
        var p = clPhy(r[1], r[2]), l = document.createElement('span'), dsub = document.createElement('span');
        l.className = 'rate-line'; l.textContent = r[0] + p[0]; tdRate.appendChild(l);
        if (p[1]) { dsub.className = 'rate-sub'; dsub.textContent = p[1]; tdRate.appendChild(dsub); }
      });
      if (c.power_save) { var ps = document.createElement('span'); ps.className = 'sub'; ps.textContent = 'power saving'; tdRate.appendChild(ps); }
      var act;
      // reassociated between two polls: the driver counters restart from 0 (not a wrap)
      var dTx = old ? devDelta(c.tx, old.tx) : 0, dRx = old ? devDelta(c.rx, old.rx) : 0;
      if (old && dt > 0 && c.connected >= old.connected && thSane(dTx, dt) && thSane(dRx, dt)) {
        var down = dTx / dt, up = dRx / dt;
        act = down + up >= 1 ? '↓ ' + devRate(down) + '  ↑ ' + devRate(up) : (c.idle >= 60 ? 'idle ' + clDuration(c.idle) : 'quiet');
      } else act = c.idle >= 60 ? 'idle ' + clDuration(c.idle) : '…';
      var actTd = clCell(tr, act, '↓ ' + devBytes(devTotal(c.tx_total, c.tx)) + ' / ↑ ' + devBytes(devTotal(c.rx_total, c.rx)));
      actTd.className = 'c-act'; actTd.setAttribute('data-label', 'Traffic total');
      /* speed limit reached since the last poll: frames dropped in that direction */
      var ld = (c.limit_drops_down || 0) - (old ? old.limit_drops_down || 0 : 0), lu = (c.limit_drops_up || 0) - (old ? old.limit_drops_up || 0 : 0);
      if (old && (ld > 0 || lu > 0)) {
        var lim = document.createElement('span'); lim.className = 'sub limited';
        lim.textContent = 'at the speed limit' + (ld > 0 ? ' ↓' : '') + (lu > 0 ? ' ↑' : '');
        actTd.appendChild(lim);
      }
      var tdConn = clCell(tr, clDuration(c.connected)); tdConn.className = 'c-conn'; tdConn.setAttribute('data-label', 'Connected');
      var actions = clCell(tr, ''), acts = document.createElement('div'); actions.className = 'right c-btn'; acts.className = 'acts'; actions.appendChild(acts);
      /* an allowed device offers Default instead of Allow, a blocked one Unblock instead of Block (both OP=default) */
      [['Disconnect', 'disconnect'], here === 'A' ? ['Default', 'default'] : ['Allow', 'allow'], here === 'B' ? ['Unblock', 'default'] : ['Block', 'block'], ['Name', 'name'], ['Fix IP', 'fixip']].forEach(function (a) {
        var b = document.createElement('button'); b.type = 'button'; b.className = a[1] === 'block' ? 'mini danger' : 'mini secondary';
        b.textContent = a[0];
        b.addEventListener('click', function () { clAction(a[1], c.mac, shown || c.ip || c.mac, c, saved, b); });
        acts.appendChild(b);
      });
      target.appendChild(tr);
    });
    remote.rows.forEach(function (r) { target.appendChild(clRemoteRow(r)); });
    if (periodic && (clHover || tableInUse($('cl-list')))) clLate = target;	/* the sampling goes on */
    else clShow(target);
    thSampleCl(list, t);
    clPrev = {t: t, c: {}};
    list.forEach(function (c) { clPrev.c[c.mac] = c; });
    $('h-clients').textContent = 'Wi-Fi clients (' + (g ? mine.length + ' here, ' + (mine.length + remote.rows.length) + ' in the group' : list.length) + ')';
    var warn = whole ? clGroupWarn(g) : '';
    $('cl-group-note').textContent = warn; $('cl-group-note').hidden = !warn;
    if (clNote && Date.now() < clNote.until) msg($('cl-msg'), clNote.text, clNote.kind);
    else msg($('cl-msg'), 'Name and IP come from traffic seen by this device: DHCP (when a client joins or renews), ARP and, for devices with a fixed address, the name they announce (mDNS or NetBIOS). They may be missing for a while.');
  }).then(null, function () { msg($('cl-msg'), 'Could not read the client list.', 'bad'); });
}
/* Refresh of Device and clients: chosen interval (5/10/30/60 s or off, default 30 s),
 * remembered in the browser; clients offset by half an interval from Device. The settings
 * state (/wifi_state.html, the heaviest request) at the same interval but not below 15 s,
 * only on the tabs that show it (Status; VPN for the WireGuard key). */
var refreshTimers = [];
function refreshEvery() {
  var v = '30';
  try { v = localStorage.getItem('refreshEvery') || '30'; } catch (e) {}
  return ['5', '10', '30', '60', '0'].indexOf(v) >= 0 ? v : '30';
}
function refreshStart() {
  var ms = +refreshEvery() * 1000;
  refreshTimers.forEach(function (h) { clearInterval(h); clearTimeout(h); });
  refreshTimers = [];
  if (!ms) return;	/* off: only with "Refresh now" */
  refreshTimers = [setInterval(function () { if (!document.hidden && currentTab === 'status') devLoad(); }, ms)];
  refreshTimers.push(setTimeout(function () {
    refreshTimers.push(setInterval(function () { if (!document.hidden && currentTab === 'status') clLoad(true); }, ms));
  }, ms / 2));
  refreshTimers.push(setInterval(function () { if (!document.hidden && (currentTab === 'status' || currentTab === 'vpn')) refresh(); }, Math.max(ms, 15000)));
  /* traffic rules: their status changes with the schedule; every 60 s, only while their pane is
   * open and in view (fw.refresh skips it while a rule is being edited) */
  refreshTimers.push(setInterval(function () { if (!document.hidden && !restarting && fw && fwVisible()) fw.refresh(); }, Math.max(ms, 60000)));
}
$('refresh-every').value = refreshEvery();
$('refresh-every').addEventListener('change', function () {
  try { localStorage.setItem('refreshEvery', this.value); } catch (e) {}
  refreshStart(); devLoad();
});
/* auto: not asked by the user, so the later requests stop if the page is no longer in view and
 * the client table is not rebuilt while in use */
function refreshNow(auto) {
  function off() { return auto && (document.hidden || currentTab !== 'status'); }
  devLoad();
  setTimeout(function () { if (!off()) clLoad(auto); }, 700);
  setTimeout(function () { if (!off()) refresh(); }, 1400);
}
$('refresh-now').addEventListener('click', function () { refreshNow(false); });
/* back on the page: the timers skip hidden pages, so do not wait for their next turn. Only after
 * half an interval away, so that switching to and fro asks for nothing */
var hiddenAt = document.hidden ? Date.now() : 0;
document.addEventListener('visibilitychange', function () {
  if (document.hidden) { hiddenAt = hiddenAt || Date.now(); return; }
  var away = hiddenAt ? Date.now() - hiddenAt : 0, ms = +refreshEvery() * 1000;
  hiddenAt = 0;
  if (ms && away >= ms / 2 && currentTab === 'status') refreshNow(true);
});
/* signal history: loaded and drawn only with the box open */
$('up-hist-box').addEventListener('toggle', function () { if (this.open) devLoad(); });
/* traffic history: collected at every refresh, drawn only with the box open */
$('th-if-box').addEventListener('toggle', function () { thDraw('if'); });
$('th-cl-box').addEventListener('toggle', function () { thDraw('cl'); });
document.querySelectorAll('.th-clear').forEach(function (b) {
  b.addEventListener('click', function () { TH = {ifs: {}, cl: {}, clcov: {}}; thSave(); thDraw('if'); thDraw('cl'); });
});
refreshStart();
/* first load (only in a real browser): settings state, then the device, then clients; the
 * device once more after 1.5 s only if the CPU load was not measured yet (the first request
 * starts the measurement; with another tab open or a recent reload it is already running) */
if (location.protocol) {
  Promise.race([stateLoaded, delay(5000)]).then(devLoad).then(function () {
    setTimeout(clLoad, 700);
    if (!devCpuReady) setTimeout(devLoad, 1500);
  });
}
/* Services of this file for the tab modules (see the Tab modules comment above); built here, at the end,
 * because some of them are variables assigned further up. A module reads the settings through watchState. */
var P = {
  watchState: function (fn) { stateWatchers.push(fn); fn(state); }, on: uiOn, ready: function () { return stateReady; }, tab: function () { return currentTab; },
  restarting: function () { return restarting; }, devLast: devLast, resetTraffic: resetTraffic, $: $,
  IPV4: IPV4, asciiKey: asciiKey, ask: ask, copyText: copyText, delay: delay,
  devUptime: devUptime, dvNameOK: dvNameOK, dvNetOf: dvNetOf, dvOne: dvOne, fetchState: fetchState,
  fin: fin, getJSON: getJSON, listEmpty: listEmpty, listItem: listItem,
  modeText: modeText, msg: msg, netError: netError, pane: pane,
  badField: badField, unbad: unbad, replyField: replyField,
  post: post, postOK: postOK, refresh: refresh, renderStatus: renderStatus,
  restartDone: restartDone, reveal: reveal, saveRestart: saveRestart, securityName: securityName,
  ssidOK: ssidOK,
  busyWith: busyWith, unsaved: function (fn) { unsavedHooks.push(fn); }
};
}());
