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
  if (signedOut) return Promise.reject(new Error('Signed out: use “Sign in again” at the top of the page.'));
  opt = Object.assign({}, opt || {});
  opt.headers = Object.assign({}, opt.headers || {}, {'X-Requested-With': 'XMLHttpRequest'});
  return nativeFetch.call(glob, url, opt).then(function (r) {
    if (r && (r.status === 401 || r.status === 403)) {
      signedOut = true;
      $('session-text').textContent = r.status === 401
        ? 'You are signed out of this page (the browser no longer sends the password). Automatic updates are paused.'
        : 'Access refused: too many wrong passwords from this device, or another device is signed in. Wait a few minutes.';
      $('session-banner').hidden = false;
    }
    return r;
  });
};
$('session-reload').addEventListener('click', function () { location.reload(); });
/* The page is static (cached by the browser, revalidated at every load); the settings come
 * from /wifi_state.html (stateInit). Until they arrive the forms hold defaults, not the
 * device's values: the settings tabs are inert and no form is sent. */
var state = {}, stateReady = false, SETTINGS_TABS = ['tab-network', 'tab-vpn', 'tab-group', 'tab-maint', 'tab-system'];
SETTINGS_TABS.forEach(function (id) { $(id).inert = true; });
if (document.addEventListener) document.addEventListener('submit', function (e) {
  if (!stateReady) { e.preventDefault(); e.stopImmediatePropagation(); }
}, true);
var setupForm = $('setup-form'), adminForm = $('admin-form');
var TABS = {status: 'tab-status', network: 'tab-network', vpn: 'tab-vpn', group: 'tab-group', maintenance: 'tab-maint', system: 'tab-system'};
var currentTab = 'status';
/* Cards: collapsible panes (<details class="pane"><summary><h2 id="h-…">), each opened and
 * closed on its own. All closed by default, except the Overview and main-router panes of
 * Status, open in the markup. What the user opens or closes is kept in this browser per
 * h2 id; panes opened by the page (a link, a field with an error) are not remembered. */
var PANE_KEY = 'panes', paneSaved = {};
try { paneSaved = JSON.parse(localStorage.getItem(PANE_KEY) || '{}') || {}; } catch (e) { paneSaved = {}; }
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
    fw = glob.firewallTab({$: $, msg: msg, post: post});
    if (fwVisible()) fwShow();
  };
  s.onerror = failed;
  s.src = '/firewall.js';
  document.body.appendChild(s);
}
pane('h-fwr-rules').addEventListener('toggle', fwOpen);
function showTab(name) {
  if (!TABS[name]) name = 'status';
  currentTab = name;
  Object.keys(TABS).forEach(function (t) { $(TABS[t]).hidden = t !== name; });
  Array.prototype.forEach.call(document.querySelectorAll('nav.tabs button'), function (b) {
    var on = b.getAttribute('data-tab') === name, nav = b.parentNode;
    b.setAttribute('aria-selected', String(on));
    /* one row that scrolls sideways on narrow screens: keep the selected tab in view */
    if (on && nav && nav.scrollWidth > nav.clientWidth) {
      if (b.offsetLeft < nav.scrollLeft) nav.scrollLeft = b.offsetLeft - 8;
      else if (b.offsetLeft + b.offsetWidth > nav.scrollLeft + nav.clientWidth) nav.scrollLeft = b.offsetLeft + b.offsetWidth - nav.clientWidth + 8;
    }
  });
  fwOpen();
  grpTab();
}
Array.prototype.forEach.call(document.querySelectorAll('nav.tabs button'), function (b) {
  b.addEventListener('click', function () { var t = b.getAttribute('data-tab'); try { history.replaceState(null, '', '#' + t); } catch (e) {} showTab(t); });
});
/* #<tab> selects a tab; #<id of a pane> (for example #admin, #firewall) also opens the pane and
 * scrolls to it */
function tabFromHash() {
  var h = (location.hash || '').replace('#', ''), d = !TABS[h] && /^[\w-]+$/.test(h) ? $(h) : null;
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

/* Channel menu: 1-13, or 1-11 where the saved Wi-Fi region is 0 (US, CA); the device checks the same
 * (wifi_region_channels). No region in the settings: 1-13. */
function channelLast() { return state.country_region === 0 ? 11 : 13; }
function channelMenu() {
  var sel = $('channel'), last = channelLast(), keep = sel.value;
  sel.textContent = '';
  for (var c = 1; c <= last; c++) {
    var o = document.createElement('option'); o.value = String(c); o.textContent = String(c); sel.appendChild(o);
  }
  if (keep && +keep <= last) sel.value = keep;
}
channelMenu();

function msg(el, text, kind) { el.textContent = text; el.className = 'msg' + (kind ? ' ' + kind : ''); }
function delay(ms) { return new Promise(function (r) { setTimeout(r, ms); }); }
function asciiKey(v) { return /^[\x20-\x7e]{8,63}$/.test(v); }
function ssidOK(v) { return v.length > 0 && new TextEncoder().encode(v).length <= 32 && !/[\x00-\x1f\x7f]/.test(v); }
/* reasons of init/restart_reason.c */
var RESTART_TEXT = {
  requested: 'Requested (page, command or settings change)', scheduled: 'Scheduled restart', ram_test: 'Test in RAM',
  watchdog: 'Watchdog (a thread stopped answering)', button: 'Reset button', group: 'Group controller',
  install: 'Firmware installed', uplink: 'No main router for too long',
  unannounced: 'Not announced (crash or hardware reset)', power_on: 'Power on, power loss or reset'
};

function uptime(s) {
  var d = Math.floor(s / 86400), h = Math.floor(s % 86400 / 3600), m = Math.floor(s % 3600 / 60);
  return (d ? d + ' d ' : '') + (d || h ? h + ' h ' : '') + m + ' min';
}
function bytes(n) {
  n = n || 0;
  return n < 1024 ? n + ' B' : n < 1048576 ? (n / 1024).toFixed(1) + ' KB' : (n / 1048576).toFixed(1) + ' MB';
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
  $('subtitle').textContent = 'Firmware ' + (state.version || '?') + (built ? ' · built ' + built : '');
  $('st-mode').textContent = (rep ? 'Wi-Fi' : 'Ethernet cable' + (state.wan_address ? ' (' + state.wan_address + ')' : '')) + (state.ethernet === 'net1' ? ' · Ethernet port in network 1' : '');
  $('st-ssid').textContent = (state.ssid || '–') + (state.device_security === 'open' ? ' (open)' : ' (WPA2)');
  var up = $('st-uplink');
  if (!rep) { up.textContent = 'Ethernet'; up.className = ''; }
  else {
    var s = (state.uplink_status || '').trim();
    var connected = /connected/i.test(s) && !/disconnected|not connected/i.test(s);
    up.textContent = (state.uplink || '–') + ' — ' + (connected ? 'connected' : 'not connected' + (s ? ' (' + s + ')' : '') + '. Check the password and channel.');
    up.className = connected ? 'ok' : 'bad';
  }
  $('st-channel').textContent = state.channel || '–';
  var mt = modeText(rep, nets.map(function (n) { return n.type === 'bridge' || !n.address ? 'bridge' : 'nat'; }));
  $('st-opmode').textContent = mt.charAt(0).toUpperCase() + mt.slice(1);
  $('st-telnet').textContent = state.telnet ? 'Enabled (TCP 23)' : state.telnet_off ? 'Off' : 'Disabled — requires an admin password and a WPA2 device network';
  $('st-uptime').textContent = state.uptime != null ? uptime(state.uptime) : '–';
  $('st-lastrestart').textContent = state.last_restart ? (RESTART_TEXT[state.last_restart] || state.last_restart) : '–';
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
  var wg = state.wireguard || {};
  var wgEl = $('st-wg');
  if (!wg.enabled) { wgEl.textContent = 'Off'; wgEl.className = ''; }
  else {
    wgEl.textContent = (wg.status || wg.state || '–') + (wg.handshake_age >= 0 ? ' · handshake ' + wg.handshake_age + ' s ago' : '') +
      (wg.state === 'connected' ? ' · ↓ ' + bytes(wg.rx_bytes) + ' ↑ ' + bytes(wg.tx_bytes) : '');
    wgEl.className = wg.state === 'connected' ? 'ok' : wg.state === 'error' ? 'bad' : '';
  }
  $('wg-public').textContent = wg.public_key || 'Generating… reload in a few seconds.';
  $('wg-psk-hint').textContent = wg.preshared_key_set ? 'A preshared key is set; leave empty to keep it.' : 'Leave empty for none.';
  $('admin-banner').hidden = !!state.admin_password_set;
  $('admin-open-warn').hidden = !!state.admin_password_set;
  $('current-field').hidden = !state.admin_password_set;
  /* the last firmware install did not finish: the flash holds no complete firmware, so the
   * device refuses every restart (a power cycle would leave it without a firmware) */
  if (state.firmware && state.firmware.incomplete) msg($('st-apply'), 'The firmware install did not complete. The device will not restart until the firmware is installed again (Firmware update). Do not power it off before that.', 'bad');
  else if (state.busy) msg($('st-apply'), 'Applying settings…');
  else if (state.error) msg($('st-apply'), 'The last change failed (error ' + state.error + ').', 'bad');
  else msg($('st-apply'), '');
}

function currentUplink() { var r = setupForm.querySelector('input[name=UPLINK]:checked'); return r ? r.value : 'cable'; }
function isRepeater() { return currentUplink() === 'wifi'; } /* has a Wi-Fi uplink */
var NET_MAX = 7; /* 8 beacons on the radio, one kept for a Wi-Fi uplink */
var REACH = [['device', 'This device (settings page)']].concat([1, 2, 3, 4, 5, 6, 7].map(function (n) { return ['net' + n, 'Network ' + n]; }), [['lan', 'Local network on the Internet side'], ['wg', 'WireGuard']]);
(function () {
  var list = $('net-list');
  for (var n = 1; n <= NET_MAX; n++) {
    var whole = document.createElement('div'), hdr = document.createElement('div');
    var hd = document.createElement('button'), hn = document.createElement('span'), hs = document.createElement('span'), tog = document.createElement('input');
    var body = document.createElement('div'), fs = body;
    whole.id = 'net' + n + '-box'; whole.className = 'net-box'; hdr.className = 'net-hd';
    /* the header row is a button that opens and closes the box (name, then a summary when closed, chevron at the
     * right); the on/off switch sits in the row, outside the button, so it does not toggle the box */
    hd.type = 'button'; hd.id = 'net' + n + '-head'; hd.className = 'net-head';
    hd.setAttribute('aria-expanded', 'true'); hd.setAttribute('aria-controls', 'net' + n + '-body');
    hn.textContent = 'Network ' + n; hn.className = 'net-name'; hs.id = 'net' + n + '-sum'; hs.className = 'net-sum'; hs.hidden = true;
    hd.appendChild(hn); hd.appendChild(hs); hdr.appendChild(hd);
    tog.type = 'checkbox'; tog.id = 'net' + n + '-on'; tog.className = 'fwr-switch net-tog'; tog.checked = true;
    tog.setAttribute('aria-label', 'Network ' + n + ' switched on');
    hdr.appendChild(tog); whole.appendChild(hdr);
    body.id = 'net' + n + '-body'; body.className = 'net-body'; whole.appendChild(body);
    (function (n, tog) {
      hd.addEventListener('click', function () { netShow(n, $('net' + n + '-body').hidden); });
      tog.addEventListener('change', function () { return netSwitch(n, tog); });
    })(n, tog);
    function add(el) { fs.appendChild(el); return el; }
    (function (n) {
      /* the switch is applied at once (ACTION=netoff), separate from Save & restart */
      var row = document.createElement('div'), sm = document.createElement('small');
      row.className = 'net-switch';
      sm.id = 'net' + n + '-on-hint';
      sm.textContent = n === 1 ? 'Off: hidden, nobody can join; the uplink and the Ethernet port keep working.' : 'Off: not broadcast at all.';
      sm.hidden = true;
      row.appendChild(sm);
      var gb = document.createElement('button');
      gb.type = 'button'; gb.id = 'net' + n + '-guest'; gb.className = 'mini secondary'; gb.textContent = 'Make it a guest network';
      gb.addEventListener('click', function () { netGuest(n); });
      row.appendChild(gb);
      add(row);
    })(n);
    function input(id, label, attrs) {
      var l = document.createElement('label'); l.htmlFor = id; l.textContent = label; add(l);
      var i = document.createElement('input'); i.id = id; Object.keys(attrs || {}).forEach(function (k) { i[k] = attrs[k]; }); return add(i);
    }
    function select(id, label, opts) {
      var l = document.createElement('label'); l.htmlFor = id; l.textContent = label; add(l);
      var s = document.createElement('select'); s.id = id;
      opts.forEach(function (o) { var op = document.createElement('option'); op.value = o[0]; op.textContent = o[1]; s.appendChild(op); });
      return add(s);
    }
    function check(id, label) {
      var l = document.createElement('label'); l.className = 'check';
      var c = document.createElement('input'); c.type = 'checkbox'; c.id = id; l.appendChild(c); l.appendChild(document.createTextNode(' ' + label)); return add(l);
    }
    /* two columns on wide screens (SSID | Security, Password | Type); the order of the fields stays the same */
    var g1 = document.createElement('div'), g1a = document.createElement('div'), g1b = document.createElement('div');
    var g2 = document.createElement('div'), g2a = document.createElement('div'), g2b = document.createElement('div');
    g1.className = g2.className = 'net-grid';
    g1.appendChild(g1a); g1.appendChild(g1b); g2.appendChild(g2a); g2.appendChild(g2b); add(g1); add(g2);
    fs = g1a; input('net' + n + '-ssid', 'Network name (SSID)', {maxLength: 32, spellcheck: false, autocomplete: 'off'});
    fs = g1b; select('net' + n + '-security', 'Security', [['wpa2', 'WPA2-Personal (AES)'], ['open', 'Open (no password)']]);
    fs = g2a;
    /* password with a Show button; the length hint only with WPA2 */
    var pl = document.createElement('label'), ph = document.createElement('small'), ph0 = document.createElement('div'), pr = document.createElement('div'), pb = document.createElement('button');
    pl.htmlFor = 'net' + n + '-password'; pl.textContent = 'Password'; ph0.className = 'pw-head';
    ph.id = 'net' + n + '-pw-hint'; ph.textContent = '8-63 characters'; ph0.appendChild(pl); ph0.appendChild(ph); add(ph0);
    pr.className = 'inline';
    var pi = document.createElement('input'); pi.id = 'net' + n + '-password'; pi.type = 'password'; pi.maxLength = 63; pi.autocomplete = 'new-password'; pi.spellcheck = false; pi.setAttribute('aria-describedby', ph.id); pi.placeholder = 'leave empty to keep the saved one';
    pb.type = 'button'; pb.id = 'net' + n + '-pw-show'; pb.className = 'secondary'; pb.textContent = 'Show';
    (function (n) { pb.addEventListener('click', function () { pwShow(n, $('net' + n + '-password').type === 'password'); }); })(n);
    pr.appendChild(pi); pr.appendChild(pb); add(pr);
    fs = g2b;
    select('net' + n + '-type', 'Type', [['nat', 'NAT: own address range and DHCP'], ['bridge', 'Bridge with the Internet side']]);
    fs = body;
    var nat = document.createElement('div'); nat.id = 'net' + n + '-nat'; add(nat);
    var keep = fs; fs = nat;
    input('net' + n + '-address', 'Address/prefix', {maxLength: 18, spellcheck: false, autocomplete: 'off', placeholder: n === 1 ? '192.168.11.1/24' : '10.0.' + n + '.1/24'});
    if (n === 1) check('net1-dhcp', 'Hand out addresses (DHCP)');
    select('net' + n + '-inet', 'Internet', [['none', 'No Internet'], ['wan', 'Direct'], ['wg', 'Through WireGuard']]);
    var p = document.createElement('p'); p.className = 'hint'; p.textContent = 'Clients of this network may also reach:'; add(p);
    var box = document.createElement('div'); box.className = 'checks'; box.id = 'net' + n + '-reach'; add(box);
    REACH.forEach(function (rr) {
      if (rr[0] === 'net' + n) return;
      var l = document.createElement('label'), t = document.createElement('span'); l.className = 'check'; l.id = 'net' + n + '-reach-lab-' + rr[0];
      var c = document.createElement('input'); c.type = 'checkbox'; c.id = 'net' + n + '-reach-' + rr[0];
      t.id = 'net' + n + '-reach-txt-' + rr[0]; t.textContent = rr[1];
      l.appendChild(c); l.appendChild(document.createTextNode(' ')); l.appendChild(t); box.appendChild(l);
    });
    fs = keep;
    check('net' + n + '-isolate', 'Clients cannot see each other');
    if (n > 1) {
      input('net' + n + '-sched', 'On only between (local time, optional)', {maxLength: 11, spellcheck: false, autocomplete: 'off', placeholder: '08:00-22:00'});
      var sh = document.createElement('small'); sh.id = 'net' + n + '-sched-hint'; add(sh);
      /* 802.1Q VLAN on the Ethernet port: bridged network, cable uplink */
      var vb = document.createElement('div'); vb.id = 'net' + n + '-vlan-box'; add(vb);
      keep = fs; fs = vb;
      input('net' + n + '-vlan', 'VLAN ID (optional)', {maxLength: 4, inputMode: 'numeric', spellcheck: false, autocomplete: 'off', placeholder: '3-4094'});
      var vh = document.createElement('small'); vh.textContent = 'Tagged on the Ethernet port; the main router handles this network (empty: none)'; add(vh);
      fs = keep;
    }
    list.appendChild(whole);
  }
}());

/* Network boxes: collapsible, one line of summary when closed. Closed by default with two or
 * more active networks; a box made visible by "Active networks" opens; a box with a wrong
 * field opens on save (bad() in the setup form). */
function netShow(n, open) {
  $('net' + n + '-body').hidden = !open;
  $('net' + n + '-head').setAttribute('aria-expanded', open ? 'true' : 'false');
  $('net' + n + '-sum').hidden = open;
  if (!open) netSum(n);
}
function netSum(n) {
  var nat = $('net' + n + '-type').value === 'nat', addr = $('net' + n + '-address').value.trim();
  $('net' + n + '-sum').textContent = [$('net' + n + '-ssid').value || 'no name', $('net' + n + '-security').value === 'open' ? 'open' : 'WPA2',
    nat ? 'NAT' + (addr ? ' ' + addr : '') : 'Bridge'].concat($('net' + n + '-on').checked ? [] : ['off']).join(' · ');
}
/* a network is a guest network when it is NAT, has Direct Internet, may reach nothing and isolates its clients (the
 * result of netGuest) */
function netIsGuest(n) {
  var any = false, count = +$('net-count').value;
  /* the reach box of a network beyond the active count is hidden but keeps its value: it does not count */
  REACH.forEach(function (rr) {
    var c = $('net' + n + '-reach-' + rr[0]), m = /^net(\d)$/.exec(rr[0]);
    if (c && c.checked && !(m && +m[1] > count)) any = true;
  });
  return $('net' + n + '-type').value === 'nat' && $('net' + n + '-inet').value === 'wan' && !any && $('net' + n + '-isolate').checked;
}
/* the "Off" hint only while the network is switched off; the guest button only while it is not a guest network yet */
function netGuestUi() {
  for (var n = 1; n <= NET_MAX; n++) {
    $('net' + n + '-on-hint').hidden = $('net' + n + '-on').checked;
    $('net' + n + '-guest').disabled = netIsGuest(n);
  }
}
function netSums() { netGuestUi(); for (var n = 1; n <= NET_MAX; n++) if ($('net' + n + '-body').hidden) netSum(n); }
/* "May reach": only the active networks, named with their live SSID; a hidden one keeps its box (and value) */
function netReach() {
  var count = +$('net-count').value, n, m;
  for (m = 1; m <= NET_MAX; m++) {
    var ss = $('net' + m + '-ssid').value;
    for (n = 1; n <= NET_MAX; n++) {
      if (n === m) continue;
      $('net' + n + '-reach-lab-net' + m).hidden = m > count;
      $('net' + n + '-reach-txt-net' + m).textContent = 'Network ' + m + (ss ? ' (' + ss + ')' : '');
    }
  }
}
function netDim(n, off) { $('net' + n + '-box').className = 'net-box' + (off ? ' net-off' : ''); }
function pwShow(n, on) {
  $('net' + n + '-password').type = on ? 'text' : 'password';
  $('net' + n + '-pw-show').textContent = on ? 'Hide' : 'Show';
}
/* Internet choice <-> INTERNETn (0/1) and VIAn (wan/wg) */
function netInetMode(x) { return x.internet === 0 ? 'none' : x.via === 'wg' ? 'wg' : 'wan'; }
/* a way back to this page when network 1 does not reach the device (as the form is now): another network that is
 * active and switched on and is NAT with "This device" in its reach; the rescue address, which exists only next to
 * a bridged network that is active and on (empty field: 192.168.11.1/24); or WireGuard saved as enabled (the page
 * does not know whether the tunnel may reach the device: enabled is enough) */
var WAY_BACK = 'Keep a way back first: keep a bridged network (it keeps the rescue address), enable WireGuard, or let another NAT network reach this device.';
function netWayBack() {
  var count = +$('net-count').value, wg = state.wireguard || {}, bridged = false, m;
  for (m = 2; m <= count; m++) {
    if (!$('net' + m + '-on').checked) continue;
    if ($('net' + m + '-type').value !== 'nat') bridged = true;
    else if ($('net' + m + '-reach-device').checked) return true;
  }
  return bridged || !!wg.enabled;
}
/* guest preset, nothing saved: NAT on the first free 10.0.K.1/24, Direct Internet, reaches nothing, clients isolated;
 * the name and the security stay. Network 1 carries the address of this page: confirmation and a way back first */
function netGuest(n) {
  var used = {}, k, m, out = $('setup-msg');
  if (n === 1) {
    if (!window.confirm('Network 1 carries this device’s address (and usually the Ethernet port). As a guest network, its clients and the cable will no longer reach this settings page. Continue?')) return;
    if (!netWayBack()) { msg(out, WAY_BACK, 'bad'); return; }
  } else if (location.hostname && location.hostname === $('net' + n + '-address').value.trim().replace(/\/.*/, '') &&
      !window.confirm('This page is open through network ' + n + '. As a guest network, its clients will no longer reach this settings page. Continue?')) return;
  for (m = 1; m <= NET_MAX; m++) if (m !== n && $('net' + m + '-type').value === 'nat') used[$('net' + m + '-address').value.trim().replace(/\.\d+\/\d+$/, '')] = 1;
  for (k = 0; k < 254 && used['10.0.' + (((n - 1 + k) % 254) + 1)]; k++);
  $('net' + n + '-type').value = 'nat';
  $('net' + n + '-address').value = '10.0.' + (((n - 1 + k) % 254) + 1) + '.1/24';
  $('net' + n + '-inet').value = 'wan';
  REACH.forEach(function (rr) { var c = $('net' + n + '-reach-' + rr[0]); if (c) c.checked = false; });
  $('net' + n + '-isolate').checked = true;
  update(); netShow(n, true); netSums();
  /* the button just disabled itself: keep keyboard focus in the box instead of letting it fall to the body */
  $('net' + n + '-ssid').focus();
}
var netCount = 0;	/* "Active networks" at the last update(); 0 before the first one */

function fillForms() {
  channelMenu();
  var up = state.uplink_type === 'wifi' ? 'wifi' : 'cable';
  setupForm.querySelector('input[name=UPLINK][value=' + up + ']').checked = true;
  $('channel').value = String(state.channel >= 1 && state.channel <= channelLast() ? state.channel : 6);
  $('uplink').value = state.uplink && state.uplink !== 'ECOSAPClient' ? state.uplink : '';
  $('uplink-security').value = securityName(state.security);
  $('ethernet').value = /^(net[1-7]|internet)$/.test(state.ethernet || '') ? state.ethernet : 'net1';
  $('uplink-mat').value = state.uplink_mat ? '1' : '0';
  $('admin-user').value = state.admin_user || 'admin';
  $('mdns-name').value = state.mdns_name || '';
  $('log-server').value = state.log_server || '';
  tzSelect(state.tz_setting || String(state.tz_offset != null ? state.tz_offset : -180));
  $('telnet-mode').value = state.telnet_off ? 'off' : 'on';
  grpBanners();
  $('serial-quiet').value = String(+state.serial_quiet || 0);
  $('serial-state').textContent = +state.serial_quiet ? (state.serial_sleeping ? 'Now: quiet.' : 'Now: active.') : '';
  $('drv-log').value = String(state.drv_log >= 0 && state.drv_log <= 4 ? state.drv_log : 1);
  $('radio-mode').value = ['9', '7', '6'].indexOf(String(state.radio_mode)) >= 0 ? String(state.radio_mode) : '9';
  $('radio-prot').value = ['0', '1', '2'].indexOf(String(state.bg_protection)) >= 0 ? String(state.bg_protection) : '0';
  $('radio-gi').value = String(state.ht_gi) === '0' ? '0' : '1';
  $('cl-rssi').value = ['-75', '-80', '-85'].indexOf(String(state.rssi_min)) >= 0 ? String(state.rssi_min) : '0';
  $('cl-down').value = String(+state.rate_down || 0);
  $('cl-up').value = String(+state.rate_up || 0);
  aclRender();
  dvFill();
  var pw = +state.tx_power || 100;
  $('radio-power').value = pw >= 88 ? '100' : pw >= 63 ? '75' : pw >= 38 ? '50' : '25';
  $('radio-bw').value = state.ht_bw ? '1' : '0';
  $('reboot-mode').value = state.reboot_at ? 'on' : 'off';
  $('uplink-wd').value = state.uplink_wd === '' || state.uplink_wd == null ? '10' : String(state.uplink_wd);
  if (!$('uplink-wd').value) $('uplink-wd').value = '10';
  $('reboot-time-box').hidden = !state.reboot_at;
  if (state.reboot_at) $('reboot-time').value = state.reboot_at;
  ledFill();
  btnFill();
  $('addr-mode').value = state.lan_static ? 'static' : 'auto';
  $('addr-fixed').hidden = !state.lan_static;
  if (state.lan_static) {
    $('addr-ip').value = state.lan_ip || ''; $('addr-mask').value = state.lan_mask || '';
    $('addr-gw').value = state.lan_gw || ''; $('addr-dns').value = state.lan_dns && state.lan_dns !== '0.0.0.0' ? state.lan_dns : '';
  }
  $('rescue-addr').value = state.rescue_address || '';
  $('rescue-wait').value = ['30', '120', 'off'].indexOf(state.rescue_wait) >= 0 ? state.rescue_wait : 'now';
  document.querySelectorAll('.rescue-now').forEach(function (el) { el.textContent = (state.rescue_address || '192.168.11.1/24').replace(/\/.*/, ''); });
  if (['IT','DE','FR','ES','GB','BR','CN','US','CA','JP'].indexOf(state.country_code) >= 0) $('region').value = state.country_code;
  $('tz-hint').textContent = 'Used by network schedules.' + (state.time ? ' Device time now: ' + state.time + '.' : ' The device does not know the time yet (needs Internet).');
  var nets = state.networks || [];
  $('net-count').value = String(Math.max(1, nets.filter(function (x) { return x.enabled; }).length));
  for (var n = 1; n <= NET_MAX; n++) {
    var x = nets[n - 1] || {};
    $('net' + n + '-on').checked = !x.off;
    netDim(n, x.off);
    $('net' + n + '-ssid').value = x.ssid || (n === 1 ? state.ssid || '' : '');
    $('net' + n + '-security').value = x.security === 'open' || (n === 1 && !x.security && state.device_security === 'open') ? 'open' : 'wpa2';
    $('net' + n + '-type').value = x.type === 'bridge' ? 'bridge' : 'nat';
    $('net' + n + '-address').value = x.address || (n === 1 ? '192.168.11.1/24' : '10.0.' + n + '.1/24');
    $('net' + n + '-inet').value = netInetMode(x);
    var reach = (x.reach || (n === 1 ? 'device' : '')).split(',');
    REACH.forEach(function (rr) { var c = $('net' + n + '-reach-' + rr[0]); if (c) c.checked = reach.indexOf(rr[0]) >= 0; });
    $('net' + n + '-isolate').checked = !!x.isolate;
    if (n > 1) {
      $('net' + n + '-sched').value = x.schedule || '';
      $('net' + n + '-sched-hint').textContent = x.off_by_schedule ? 'Off now (outside its window).' : 'Empty: always on. The window may cross midnight, e.g. 22:00-06:00.';
      $('net' + n + '-vlan').value = x.vlan || '';
    }
  }
  $('net1-dhcp').checked = state.lan ? !!state.lan.dhcp : true;
  for (n = 1; n <= NET_MAX; n++) netShow(n, n === 1 && +$('net-count').value < 2);
  netCount = +$('net-count').value;
  var wg = state.wireguard || {};
  $('wg-enabled').checked = !!wg.enabled;
  $('wg-address').value = wg.address || '';
  $('wg-peer').value = wg.peer_public_key || '';
  $('wg-endpoint').value = wg.endpoint || '';
  $('wg-port').value = String(wg.port || 51820);
  $('wg-keepalive').value = String(wg.keepalive != null && wg.port ? wg.keepalive : 25);
  $('wg-wss').checked = wg.transport === 'wss';
  $('wg-wss-path').value = wg.wss_path || '/wstunnel/events';
  $('wg-wss-name').value = wg.wss_name || '';
  $('wg-wss-key').value = wg.wss_key || '';
  $('wg-wss-fields').hidden = !$('wg-wss').checked;
  $('wg-dns').value = wg.dns || '1.1.1.1';
  $('wg-watchdog').value = String(wg.watchdog || 0);
  update();
}

function update() {
  var rep = isRepeater(), count = +$('net-count').value;
  $('uplink-fields').hidden = !rep;
  var upOpen = $('uplink-security').value === 'open';
  $('uplink-password').disabled = upOpen;
  $('uplink-password-hint').hidden = upOpen;
  $('channel').disabled = rep;
  $('channel-hint').textContent = rep ? 'With a Wi-Fi uplink the channel follows the selected network.' : '2.4 GHz channel for all networks.';
  for (var n = 1; n <= NET_MAX; n++) {
    var nat = $('net' + n + '-type').value === 'nat';
    if (netCount && n > netCount && n <= count) netShow(n, true);
    $('net' + n + '-box').hidden = n > count;
    $('net' + n + '-nat').hidden = !nat;
    $('net' + n + '-password').disabled = $('net' + n + '-security').value === 'open';
    $('net' + n + '-pw-hint').hidden = $('net' + n + '-security').value === 'open';
    if (n > 1) { $('net' + n + '-vlan-box').hidden = rep || nat; $('net' + n + '-vlan').disabled = rep || nat; }
  }
  netCount = count;
  netSums(); netReach();
  var types = [];
  for (n = 1; n <= count; n++) types.push($('net' + n + '-type').value);
  $('mode-line').textContent = 'Mode: ' + modeText(rep, types);
}
setupForm.addEventListener('change', update);
setupForm.addEventListener('input', function () { netSums(); netReach(); });
/* Uplink and Wi-Fi networks are saved together, with the button at the end of the networks:
 * a change in Uplink opens that pane */
function networksOpen() { var d = pane('h-networks'); if (d) d.open = true; }
pane('h-internet').addEventListener('change', networksOpen);

function fetchState() {
  return fetch('/wifi_state.html?t=' + Date.now(), {cache: 'no-store', signal: AbortSignal.timeout(4000)}).then(function (r) { return r.json(); });
}
function refresh() {
  if (!stateReady || restarting) return Promise.resolve();	/* stateInit is still trying; or the device is restarting */
  return fetchState().then(function (s) { state = s; renderStatus(); }).then(null, function () {});
}
/* First read of the settings, retried until the device answers (busy, timeout) */
function stateInit() {
  var i = 0;
  function attempt() {
    i++;
    return fetchState().then(function (s) { state = s; return true; }, function () {
      if (signedOut) return false;
      msg($('st-apply'), 'Reading the device settings…');
      return delay(Math.min(i * 2000, 10000)).then(attempt);
    });
  }
  return attempt().then(function (ok) {
    if (!ok) return;
    stateReady = true;
    SETTINGS_TABS.forEach(function (id) { $(id).inert = false; });
    renderStatus(); fillForms(); fillStartup(); paneAttention(); listsOpen(); grpTab();
  });
}
/* cards that need attention are open whatever was remembered: Access without an admin
 * password, the startup script after a failed line */
function paneAttention() {
  var need = {'h-admin': !state.admin_password_set, 'h-startup': (state.startup || []).some(function (l) { return l.command && !/^(ok|pending)$/.test(l.result || ''); })};
  Object.keys(need).forEach(function (id) { var d = pane(id); if (need[id] && d) d.open = true; });
}

/* Site survey: fixed-width table; columns located from the header line. */
function decodeSSID(s) {
  var m = /^0x((?:[0-9A-Fa-f]{2})+)$/.exec(s);
  if (!m) return s;
  var bytes = new Uint8Array(m[1].match(/../g).map(function (h) { return parseInt(h, 16); }));
  try { return new TextDecoder('utf-8', {fatal: true}).decode(bytes); } catch (e) { return s; }
}
function parseSurvey(raw) {
  var lines = raw.split(/\r?\n/), head = -1, i;
  for (i = 0; i < lines.length; i++) if (/^Ch\s+SSID\s+BSSID/.test(lines[i])) { head = i; break; }
  if (head < 0) return [];
  var h = lines[head];
  var col = {ssid: h.indexOf('SSID'), bssid: h.indexOf('BSSID'), sec: h.indexOf('Security'), sig: h.search(/Sig(?:an|na)l/) /* driver prints "Siganl" */, mode: h.indexOf('W-Mode')};
  var best = {};
  for (i = head + 1; i < lines.length; i++) {
    var l = lines[i];
    if (!/^\d+\s/.test(l)) continue;
    var ssid = decodeSSID(l.slice(col.ssid, col.bssid).trim());
    if (!ssid) continue; /* hidden network */
    var net = {ch: parseInt(l.slice(0, col.ssid), 10), ssid: ssid, sec: l.slice(col.sec, col.sig).trim(), signal: parseInt(l.slice(col.sig, col.mode), 10) || 0};
    if (!best[ssid] || best[ssid].signal < net.signal) best[ssid] = net;
  }
  return Object.keys(best).map(function (k) { return best[k]; }).sort(function (a, b) { return b.signal - a.signal; });
}
function surveySecurity(s) {
  if (/^NONE/.test(s)) return {value: 'open', label: 'Open'};
  if (/WPA3|SAE|8021X|EAP/i.test(s) || !/PSK/.test(s)) return {value: null, label: s};
  if (/WPA1|TKIP/.test(s)) return {value: 'mixed', label: 'WPA/WPA2'};
  return {value: 'wpa2', label: 'WPA2'};
}
function choose(net) {
  var sec = surveySecurity(net.sec);
  $('uplink').value = net.ssid;
  if (sec.value) $('uplink-security').value = sec.value;
  /* a channel outside the menu (the region does not allow it) leaves the menu as it is */
  for (var i = 0, oc = $('channel').children; i < oc.length; i++) if (oc[i].value === String(net.ch)) $('channel').value = String(net.ch);
  $('uplink-password').value = '';
  update(); networksOpen();
  if (!sec.value) return msg($('scan-msg'), '“' + net.ssid + '” uses unsupported security (' + sec.label + ').', 'bad');
  msg($('scan-msg'), 'Selected “' + net.ssid + '” on channel ' + net.ch + '.' + (sec.value === 'open' ? '' : ' Enter its password below.'));
  if (sec.value !== 'open') $('uplink-password').focus();
}
$('scan').addEventListener('click', function () {
  var b = this, tb = $('scan-table').tBodies[0];
  b.disabled = true; msg($('scan-msg'), 'Scanning… (about 5 seconds)');
  return fin(scanFetch().then(function (data) {
    var list = parseSurvey(data.raw);
    chanShow(data.raw);	/* the channel occupancy of the Wi-Fi radio card */
    tb.textContent = '';
    list.forEach(function (net) {
      var tr = document.createElement('tr'), sec = surveySecurity(net.sec);
      var cells = [document.createElement('td'), document.createElement('td'), document.createElement('td'), document.createElement('td')];
      var bar = document.createElement('span'), fill = document.createElement('i');
      tr.tabIndex = 0;
      cells[0].textContent = net.ssid;
      bar.className = 'bar'; fill.style.width = Math.min(100, net.signal) + '%'; bar.appendChild(fill);
      cells[1].appendChild(bar); cells[1].appendChild(document.createTextNode(net.signal + '%'));
      cells[2].textContent = net.ch;
      cells[3].textContent = sec.label;
      cells.forEach(function (c) { tr.appendChild(c); });
      tr.addEventListener('click', function () { choose(net); });
      tr.addEventListener('keydown', function (e) { if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); choose(net); } });
      tb.appendChild(tr);
    });
    $('scan-table').hidden = !list.length;
    msg($('scan-msg'), list.length ? list.length + ' networks found. Select one.' : 'No networks found.');
  }).then(null, function (e) { msg($('scan-msg'), e.message || 'Scan failed.', 'bad'); }), function () { b.disabled = false; });
});

/* Channel occupancy (Wi-Fi radio card): every access point of the scan, hidden ones and
 * several with the same name included, counted on its channel and, at 40 MHz (ExtCH ABOVE
 * or BELOW), also on its second channel (4 above or below). */
function surveyAll(raw) {
  var lines = raw.split(/\r?\n/), head = -1, i, out = [];
  for (i = 0; i < lines.length; i++) if (/^Ch\s+SSID\s+BSSID/.test(lines[i])) { head = i; break; }
  if (head < 0) return out;
  var h = lines[head], sig = h.search(/Sig(?:an|na)l/), mode = h.indexOf('W-Mode');
  for (i = head + 1; i < lines.length; i++) {
    var l = lines[i], ch = parseInt(l, 10), ext = /\b(ABOVE|BELOW)\b/.exec(mode > 0 ? l.slice(mode) : '');
    if (!/^\d+\s/.test(l) || ch < 1 || ch > 14) continue;
    var segs = [ch];
    if (ext) segs.push(ext[1] === 'ABOVE' ? ch + 4 : ch - 4);
    out.push({ch: ch, segs: segs, signal: parseInt(l.slice(sig, mode), 10) || 0});
  }
  return out;
}
/* per channel 1-13: networks and strongest signal; the least used of 1, 6 and 11 (overlap
 * within 4 channels, weighted by the signal; the current one wins a tie) */
function chanUse(aps, current) {
  var ch = [], c, best = null;
  for (c = 0; c <= 13; c++) ch.push({count: 0, best: 0, near: 0});
  aps.forEach(function (ap) {
    ap.segs.forEach(function (s) { if (s >= 1 && s <= 13) { ch[s].count++; ch[s].best = Math.max(ch[s].best, ap.signal); } });
  });
  [1, 6, 11].forEach(function (c) {
    var score = 0, near = 0;
    aps.forEach(function (ap) {
      var d = Math.min.apply(null, ap.segs.map(function (s) { return Math.abs(s - c); }));
      if (d <= 4) { near++; score += (1 + ap.signal / 25) * (d <= 2 ? 1 : 0.5); }
    });
    ch[c].near = near;
    if (!best || score < best.score - 1e-9 || (Math.abs(score - best.score) < 1e-9 && c === current)) best = {ch: c, score: score};
  });
  return {ch: ch, suggest: best.ch};
}
/* the site survey: the driver's text, or an Error with the message to show */
function scanFetch() {
  return fetch('/wifi_scan.html', {method: 'POST', cache: 'no-store', signal: AbortSignal.timeout(15000)}).then(function (r) { return r.json(); }).then(function (data) {
    if (data.error) throw new Error(data.error === 'busy' ? 'The device is busy; try again shortly.' : 'Scan failed.');
    return data;
  });
}
function chanLevel(best) { return best >= 60 ? 'bad' : best >= 30 ? 'warn' : 'good'; }
function chanShow(raw) {
  var aps = surveyAll(raw || ''), cur = +state.channel || 0, use = chanUse(aps, cur), chart = $('chan-chart'), max = 1, c;
  for (c = 1; c <= 13; c++) max = Math.max(max, use.ch[c].count);
  chart.textContent = '';
  for (c = 1; c <= 13; c++) {
    var x = use.ch[c], col = document.createElement('div'), bar = document.createElement('i'), n = document.createElement('b'), label = document.createElement('span');
    col.className = 'chan-col' + (c === cur ? ' cur' : '') + (c === use.suggest ? ' sug' : '');
    bar.className = x.count ? chanLevel(x.best) : '';
    bar.style.height = Math.round(x.count / max * 100) + '%';
    n.textContent = x.count ? String(x.count) : '';
    label.textContent = (c === cur ? '▲' : c === use.suggest ? '★' : '') + c;
    col.appendChild(n); col.appendChild(bar); col.appendChild(label);
    chart.appendChild(col);
  }
  chart.hidden = $('chan-legend').hidden = false;
  var busy = [];
  for (c = 1; c <= 13; c++) if (use.ch[c].count) busy.push(c + ': ' + use.ch[c].count + (use.ch[c].count === 1 ? ' network' : ' networks') + ', strongest ' + use.ch[c].best + '%');
  var curText = cur >= 1 && cur <= 13 ? 'Current channel ' + cur + ': ' + use.ch[cur].count + (use.ch[cur].count === 1 ? ' network' : ' networks') + '. ' : '';
  var sug = use.suggest === cur ? 'It is already the least used of 1, 6 and 11.'
    : 'Least used of 1, 6 and 11: channel ' + use.suggest + ' (' + use.ch[use.suggest].near + ' overlapping).' + (isRepeater() ? ' With a Wi-Fi uplink the channel follows the main router.' : ' Choose it above and save to move there.');
  msg($('chan-summary'), aps.length + (aps.length === 1 ? ' access point' : ' access points') + ' found. ' + curText + sug);
  $('chan-detail').textContent = busy.length ? 'Channels in use: ' + busy.join('; ') + '.' : 'No networks found.';
}
$('chan-scan').addEventListener('click', function () {
  var b = this;
  b.disabled = true; msg($('chan-summary'), 'Scanning… (about 5 seconds)');
  return fin(scanFetch().then(function (data) { chanShow(data.raw); }).then(null, function (e) { msg($('chan-summary'), e.message || 'Scan failed.', 'bad'); }), function () { b.disabled = false; });
});

function post(url, body, timeout) {
  if (!grpGuard(url, body)) return Promise.resolve('ERROR: Not saved.');
  return fetch(url, {method: 'POST', body: body, signal: AbortSignal.timeout(timeout || 8000)}).then(function (r) {
    return r.text().then(function (t) {
      var text = t.trim();
      /* an error page of the server (413, 431, 500...) is not a message for the user */
      if (r.ok === false && !/^(OK|ERROR)/.test(text)) return 'ERROR: HTTP ' + r.status;
      return text;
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
function netError(err) { return err.name === 'TimeoutError' || err.name === 'TypeError' || err.name === 'AbortError'; }
/* uptime in seconds; false if the device does not answer, Infinity if it gives none */
function devUptime() {
  return fetch('/device_state.html?t=' + Date.now(), {cache: 'no-store', signal: AbortSignal.timeout(3000)}).then(function (r) { return r.json(); })
    .then(function (d) { return typeof d.uptime === 'number' ? d.uptime : Infinity; }, function () { return false; });
}
/* Waits for the restart: 'back' (uptime lower than before, or the device went away and answers
 * again), 'down' (still away when the time is over), 'unchanged' (it never restarted; with
 * probing, after about 20 s). moved: the address changes, so the device is not expected back
 * at this one: 'down' is enough. */
function waitRestart(base, probing, moved) {
  var down = false, t0 = Date.now(), i = 0;
  function step() {
    if (!(i < 60 && Date.now() - t0 < 150000)) return Promise.resolve(down ? 'down' : 'unchanged');
    return delay(2000).then(devUptime).then(function (up) {
      var k = i++;
      if (up === false) { down = true; if (moved) return 'down'; }
      else if (down || (base !== false && up < base)) return 'back';
      else if (probing && k >= 9) return 'unchanged';
      return step();
    });
  }
  return step();
}
/* The text for the outcome; true when the restart is confirmed. sent: the device answered OK.
 * o.text: what was saved; o.moved: how to find the device when its address changes (no reload);
 * o.after: runs when confirmed; o.bad: text when it did not restart. */
function restartDone(out, sent, base, o) {
  var wait = Promise.resolve('down');
  restarting = true; restartOps++;
  devPrev = null; clPrev = null;	/* the counters start again with the restart */
  if (!o.moved || !sent) {
    msg(out, o.text + ' Waiting for the device… keep this page open.');
    wait = waitRestart(base, !sent, !!o.moved);
  }
  return fin(wait, function () { restarting = --restartOps > 0; }).then(function (res) {
    if (res === 'unchanged' && !sent) {
      msg(out, 'Not confirmed: the device did not restart. ' + (o.bad || 'The change was probably not saved: reload this page and check.'), 'bad');
      return false;
    }
    if (o.after) o.after();
    if (o.moved) msg(out, o.text + ' ' + o.moved, 'good');
    else if (res === 'back') {
      msg(out, 'The device restarted. Reloading the page…', 'good');
      if (typeof location.reload === 'function') location.reload();
    } else if (res === 'down') msg(out, o.text + ' The device is not answering yet: reconnect to its network, then reload this page.', sent ? 'good' : '');
    else msg(out, o.text + ' The device has not gone offline yet: reload this page in about a minute.', 'good');
    return true;
  });
}
/* POST that restarts the device: btn is disabled until the end. url/body/ms as post(). */
function saveRestart(out, btn, url, body, o) {
  var base, sent = false;
  btn.disabled = true;
  return fin(devUptime().then(function (b) {
    base = b;
    return postOK(url, body, o.ms || 5000).then(function () { sent = true; }, function (err) {
      if (!netError(err)) { msg(out, err.message || 'Could not save.', 'bad'); return 'stop'; }
    });
  }).then(function (stop) {
    if (stop === 'stop') return false;
    return restartDone(out, sent, base, o);
  }), function () { btn.disabled = false; });
}

setupForm.addEventListener('submit', function (e) {
  e.preventDefault();
  /* Uplink and Wi-Fi networks: one save, its button and message at the end of the networks;
   * a wrong field opens its pane and gets the focus */
  var out = $('setup-msg'), rep = isRepeater(), count = +$('net-count').value, body = new URLSearchParams();
  function say(text, kind) { msg(out, text, kind); }
  function bad(field, text) {
    var nb = /^net(\d)-/.exec(field);
    say(text, 'bad'); if (nb) netShow(+nb[1], true); reveal($(field));
  }
  var uplink = $('uplink').value, upOpen = $('uplink-security').value === 'open', upPw = $('uplink-password').value, bssid = $('uplink-bssid').value.trim();
  var cidr = /^(\d{1,3}\.){3}\d{1,3}\/\d{1,2}$/, bridged = rep && $('ethernet').value === 'internet';
  if (rep && !ssidOK(uplink)) return bad('uplink', 'Uplink: network name must be 1–32 bytes without control characters.');
  if (rep && !upOpen && (upPw ? !asciiKey(upPw) : uplink !== state.uplink)) return bad('uplink-password', 'Uplink: enter the uplink password (8–63 ASCII characters).');
  if (rep && bssid && !/^([0-9a-fA-F]{2}:){5}[0-9a-fA-F]{2}$/.test(bssid)) return bad('uplink-bssid', 'Uplink: BSSID aa:bb:cc:dd:ee:ff, or leave empty.');
  body.set('UPLINK', rep ? 'wifi' : 'cable');
  body.set('CHANNEL', $('channel').value);
  if (rep) {
    body.set('UPLINK_SSID', uplink); body.set('UPLINK_SECURITY', $('uplink-security').value); body.set('UPLINK_PASSWORD', upOpen ? '' : upPw);
    body.set('UPLINK_BSSID', bssid); body.set('ETHERNET', $('ethernet').value); body.set('UPLINK_MAT', $('uplink-mat').value);
  }
  body.set('COUNT', String(count));
  for (var n = 1; n <= count; n++) {
    var x = (state.networks || [])[n - 1] || {}, ssid = $('net' + n + '-ssid').value, sec = $('net' + n + '-security').value, pw = $('net' + n + '-password').value;
    var nat = $('net' + n + '-type').value === 'nat', addr = $('net' + n + '-address').value.trim();
    if (!ssidOK(ssid)) return bad('net' + n + '-ssid', 'Network ' + n + ': name must be 1–32 bytes.');
    if (sec === 'wpa2' && (pw ? !asciiKey(pw) : x.security !== 'wpa2')) return bad('net' + n + '-password', 'Network ' + n + ': password of 8–63 ASCII characters.');
    if (nat && !cidr.test(addr)) return bad('net' + n + '-address', 'Network ' + n + ': address/prefix, for example ' + (n === 1 ? '192.168.11.1/24' : '10.0.' + n + '.1/24') + '.');
    if (!nat) bridged = true;
    body.set('SSID' + n, ssid); body.set('SECURITY' + n, sec); body.set('PASSWORD' + n, sec === 'wpa2' ? pw : '');
    body.set('TYPE' + n, nat ? 'nat' : 'bridge');
    if (nat) {
      body.set('ADDRESS' + n, addr);
      var inet = $('net' + n + '-inet').value;
      body.set('INTERNET' + n, inet === 'none' ? '0' : '1');
      body.set('VIA' + n, inet === 'wg' || (inet === 'none' && x.via === 'wg') ? 'wg' : 'wan');
      body.set('REACH' + n, REACH.map(function (rr) { var c = $('net' + n + '-reach-' + rr[0]); return c && c.checked ? rr[0] : ''; }).filter(Boolean).join(','));
    }
    body.set('ISOLATE' + n, $('net' + n + '-isolate').checked ? '1' : '0');
    if (n > 1) {
      var sc = $('net' + n + '-sched').value.trim();
      if (sc && !/^([01]\d|2[0-3]):[0-5]\d-(([01]\d|2[0-3]):[0-5]\d|24:00)$/.test(sc)) return bad('net' + n + '-sched', 'Network ' + n + ': schedule HH:MM-HH:MM, for example 08:00-22:00, or empty.');
      body.set('SCHED' + n, sc);
      /* VLAN ID: bridged network with the cable uplink only; 1 and 2 are the driver's */
      var vl = !rep && !nat ? $('net' + n + '-vlan').value.trim() : '';
      if (vl && (!/^[1-9]\d{0,3}$/.test(vl) || +vl < 3 || +vl > 4094)) return bad('net' + n + '-vlan', 'Network ' + n + ': VLAN ID 3–4094 (1 and 2 are reserved), or empty.');
      for (var m = 2; m < n && vl; m++) if (body.get('VLAN' + m) === vl) return bad('net' + n + '-vlan', 'Network ' + n + ': VLAN ID ' + vl + ' is already used by network ' + m + '.');
      body.set('VLAN' + n, vl);
    }
  }
  body.set('DHCP1', $('net1-dhcp').checked ? '1' : '0');
  /* network 1 NAT that does not reach this page: something else must */
  if (body.get('TYPE1') === 'nat' && !$('net1-reach-device').checked && !netWayBack()) return bad('net1-reach-device', WAY_BACK);
  if (rep && $('ethernet').value === 'net1' && bridged) return bad('ethernet', 'Ethernet “part of network 1” needs network 1 as NAT and no bridged network.');
  var en = rep ? /^net([2-7])$/.exec($('ethernet').value) : null;
  if (en && (+en[1] > count || $('net' + en[1] + '-type').value !== 'nat')) return bad('ethernet', 'Ethernet “part of network ' + en[1] + '” needs network ' + en[1] + ' active and NAT.');
  if (!window.confirm('Save the uplink and network settings and restart the device?')) return;
  /* the address of the device changes with network 1 (NAT address, or NAT <-> bridged): no reload */
  var ipOf = function (a) { return String(a || '').replace(/\/.*/, ''); }, cur1 = (state.networks || [])[0] || {};
  var nat1 = body.get('TYPE1') === 'nat', moved = nat1 !== (cur1.type === 'nat') || (nat1 && ipOf(body.get('ADDRESS1')) !== ipOf(cur1.address));
  return saveRestart(out, $('apply'), '/setup_apply.html', body, {
    text: 'Saved. Restarting…',
    moved: moved ? (nat1 ? 'The address changes: reconnect, then open http://' + ipOf(body.get('ADDRESS1')) + '/ in about a minute.' : 'The address changes: reconnect, find the device on the main router and open it in about a minute.') : '',
    after: function () {
      $('uplink-password').value = '';
      for (var k = 1; k <= NET_MAX; k++) { $('net' + k + '-password').value = ''; pwShow(k, false); }
    }
  });
});

adminForm.addEventListener('submit', function (e) {
  e.preventDefault();
  var out = $('admin-msg');
  var user = $('admin-user').value, pw = $('admin-password').value, confirmPw = $('admin-confirm').value;
  if (!/^[\x21-\x39\x3b-\x7e]{1,31}$/.test(user)) return msg(out, 'User name: 1–31 printable ASCII characters, no spaces or colons.', 'bad');
  if (pw && !/^[\x21-\x7e]{8,63}$/.test(pw)) return msg(out, 'Password: 8–63 printable ASCII characters, no spaces.', 'bad');
  if (pw !== confirmPw) return msg(out, 'The new passwords do not match.', 'bad');
  if (!pw && state.admin_password_set && !window.confirm('Remove the admin password? Anyone on the network will be able to change settings, and Telnet will be disabled.')) return;
  var body = new URLSearchParams();
  body.set('USER', user); body.set('PASSWORD', pw); body.set('CONFIRM', confirmPw); body.set('CURRENT', $('admin-current').value);
  return postOK('/admin_apply.html', body).then(function () {
    ['admin-current', 'admin-password', 'admin-confirm'].forEach(function (id) { $(id).value = ''; });
    msg(out, pw ? 'Saved. Your browser will ask you to sign in with the new credentials.' : 'Saved. The admin password was removed.', 'good');
    return delay(1500).then(function () { refresh(); });
  }).then(null, function (err) { msg(out, err.message || 'Could not save the credentials.', 'bad'); });
});

var BOOT_LINES = 16;
function fillStartup() {
  var lines = (state.startup || []).map(function (l) { return l.command || ''; });
  while (lines.length && !lines[lines.length - 1]) lines.pop();
  $('startup-script').value = lines.join('\n');
  var list = $('startup-results'), any = false;
  list.textContent = '';
  (state.startup || []).forEach(function (l) {
    if (!l.command) return;
    var li = document.createElement('li');
    li.textContent = l.command + ' — ' + (l.result || '–');
    li.className = /^(ok|pending)$/.test(l.result || '') ? '' : 'bad';
    list.appendChild(li); any = true;
  });
  $('startup-results-title').hidden = !any;
}
$('startup-form').addEventListener('submit', function (e) {
  e.preventDefault();
  var out = $('startup-msg'), body = new URLSearchParams();
  var lines = $('startup-script').value.replace(/\r/g, '').split('\n').map(function (v) { return v.trim(); });
  while (lines.length && !lines[lines.length - 1]) lines.pop();
  if (lines.length > BOOT_LINES) return msg(out, 'Up to ' + BOOT_LINES + ' lines.', 'bad');
  for (var i = 0; i < lines.length; i++) {
    if (!/^[\x20-\x7e]{0,200}$/.test(lines[i])) return msg(out, 'Line ' + (i + 1) + ': printable ASCII, up to 200 characters.', 'bad');
    if (/^reboot\b/.test(lines[i])) return msg(out, 'Line ' + (i + 1) + ': reboot is not allowed in the startup script.', 'bad');
  }
  body.set('SCRIPT', lines.join('\n'));
  return postOK('/startup_apply.html', body).then(function () {
    msg(out, 'Saved. The script runs at the next boot.', 'good');
  }).then(null, function (err) { msg(out, err.message || 'Could not save the script.', 'bad'); });
});

/* copy without navigator.clipboard (only on https or localhost): hidden text box and execCommand */
function copyText(text) {
  var t = document.createElement('textarea'), ok = false;
  t.value = text; t.setAttribute('readonly', ''); t.style.position = 'fixed'; t.style.opacity = '0';
  document.body.appendChild(t);
  try { t.select(); ok = !!document.execCommand('copy'); } catch (e) {}
  t.remove();
  return ok;
}
$('wg-copy').addEventListener('click', function () {
  var key = (state.wireguard || {}).public_key, out = $('wg-msg'), p;
  if (!key) return msg(out, 'The device key is not ready yet.', 'bad');
  try {
    if (navigator.clipboard && navigator.clipboard.writeText) p = navigator.clipboard.writeText(key);
    else if (!copyText(key)) throw new Error('copy');	/* plain http: no clipboard API */
  } catch (e) { p = Promise.reject(e); }
  return Promise.resolve(p).then(function () { msg(out, 'Public key copied.', 'good'); }, function () { msg(out, 'Copy failed; select the key above and copy it manually.', 'bad'); });
});

$('wg-wss').addEventListener('change', function () { $('wg-wss-fields').hidden = !this.checked; });
$('wg-form').addEventListener('submit', function (e) {
  e.preventDefault();
  var out = $('wg-msg'), wg = state.wireguard || {};
  var en = $('wg-enabled').checked, addr = $('wg-address').value.trim(), peer = $('wg-peer').value.trim();
  var host = $('wg-endpoint').value.trim(), port = $('wg-port').value.trim(), ka = $('wg-keepalive').value.trim(), psk = $('wg-psk').value.trim();
  var key44 = /^[A-Za-z0-9+\/]{43}=$/;
  if (addr && !/^(\d{1,3}\.){3}\d{1,3}\/\d{1,2}$/.test(addr)) return msg(out, 'Tunnel address: IPv4/prefix, for example 10.8.0.30/24.', 'bad');
  if (peer && !key44.test(peer)) return msg(out, 'Server public key: 44 base64 characters ending in “=”.', 'bad');
  if (host && !/^[A-Za-z0-9.-]{1,63}$/.test(host)) return msg(out, 'Server endpoint: a host name or IPv4 address.', 'bad');
  if (!/^\d{1,5}$/.test(port) || +port < 1 || +port > 65535) return msg(out, 'Server port: 1–65535.', 'bad');
  if (!/^\d{1,4}$/.test(ka) || +ka > 3600) return msg(out, 'Keepalive: 0–3600 seconds.', 'bad');
  if (psk && !key44.test(psk)) return msg(out, 'Preshared key: 44 base64 characters ending in “=”.', 'bad');
  var dns = $('wg-dns').value.trim(), wd = $('wg-watchdog').value.trim() || '0';
  if (!/^\d{1,4}$/.test(wd) || (+wd !== 0 && (+wd < 5 || +wd > 1440))) return msg(out, 'Watchdog: 0 (off) or 5–1440 minutes.', 'bad');
  if (dns && !/^(\d{1,3}\.){3}\d{1,3}$/.test(dns)) return msg(out, 'DNS: an IPv4 address, for example 1.1.1.1.', 'bad');
  if (en && (!addr || !peer || !host)) return msg(out, 'Enter the tunnel address, server public key and endpoint to enable WireGuard.', 'bad');
  if (en && !state.admin_password_set) return msg(out, 'Set an admin password first (System → Access).', 'bad');
  var wss = $('wg-wss').checked, wpath = $('wg-wss-path').value.trim(), wname = $('wg-wss-name').value.trim(), wkey = $('wg-wss-key').value.trim().toLowerCase();
  if (wss && !/^\/[!-~]{0,94}$/.test(wpath)) return msg(out, 'WebSocket path: starts with “/”, no spaces.', 'bad');
  if (wname && !/^[A-Za-z0-9.-]{1,63}$/.test(wname)) return msg(out, 'TLS name: a host name.', 'bad');
  if ((wss || wkey) && !/^[0-9a-f]{64}$/.test(wkey)) return msg(out, 'Server TLS key: 64 hex characters.', 'bad');
  if (!window.confirm('Save WireGuard settings and restart the device?')) return;
  var body = new URLSearchParams();
  body.set('ENABLED', en ? '1' : '0'); body.set('ADDRESS', addr); body.set('PEER_PUBLIC_KEY', peer);
  body.set('ENDPOINT', host); body.set('PORT', port); body.set('KEEPALIVE', ka);
  body.set('PRESHARED_KEY', psk || (wg.preshared_key_set ? 'keep' : ''));
  body.set('TRANSPORT', wss ? 'wss' : 'udp');
  if (wss || wpath) body.set('WSS_PATH', wpath);
  body.set('WSS_NAME', wname); body.set('WSS_KEY', wkey);
  body.set('DNS', dns || '1.1.1.1');
  body.set('WATCHDOG', String(+wd));
  return saveRestart(out, $('wg-save'), '/wg_apply.html', body, {text: 'Saved. Restarting…', after: function () { $('wg-psk').value = ''; }});
});

function firmware(action) {
  var out = $('fw-msg'), f = $('fw-file').files && $('fw-file').files[0];
  if (!state.admin_password_set) return msg(out, 'Set an admin password first (System → Access).', 'bad');
  if (!f) return msg(out, 'Choose a firmware image (.img).', 'bad');
  if (f.size < 192 || f.size > 1048640) return msg(out, 'This file is not a firmware image for this device.', 'bad');
  if (action === 'install' && !window.confirm('Install ' + f.name + ' to flash and restart? Do not unplug the device during installation.')) return;
  if (action === 'test' && !window.confirm('Run ' + f.name + ' in RAM? A restart returns to the installed firmware.')) return;
  var body = new FormData(), sent = false, base, btns = ['fw-check', 'fw-test', 'fw-install'];
  body.append('firmware', f, f.name);
  function lock(on) { btns.forEach(function (id) { $(id).disabled = on; }); }
  lock(true);
  msg(out, 'Uploading ' + f.name + '…');
  return fin(devUptime().then(function (b) {
    base = b;
    return postOK('/firmware_apply.html?ACTION=' + action, body, 60000).then(function () { sent = true; }, function (err) {
      /* Test and Install restart the device before it answers: a network failure is then
       * judged by the uptime. Check never restarts: a failure is a failure. */
      if (action === 'check' || !netError(err)) { msg(out, action === 'check' && netError(err) ? 'The device did not answer, so the image was not checked.' : err.message, 'bad'); return 'stop'; }
    });
  }).then(function (stop) {
    if (stop === 'stop') return;
    if (action === 'check') return msg(out, 'The image is valid for this device.', 'good');
    if (action === 'test') return restartDone(out, sent, base, {text: 'Starting the image in RAM…', bad: 'The image did not reach the device.'});
    var i = 0;
    /* waits for the install to end: true when it failed (said), false otherwise */
    function poll() {
      if (!(sent && i < 40)) return Promise.resolve(false);
      i++;
      return delay(2000).then(fetchState).then(function (s) {
        var fw = s.firmware || {};
        if (fw.state === 'failed') { msg(out, 'Installation failed: ' + fw.error + '. The installed firmware is unchanged unless the error mentions programming.', 'bad'); return true; }
        if (fw.state === 'installed') return false;
        msg(out, 'Installing (' + (fw.state || '…') + ')… do not unplug the device.');
        return poll();
      }, function () { return false; });
    }
    return poll().then(function (failed) {
      if (failed) return;
      return restartDone(out, sent, base, {text: sent ? 'Installed. Restarting…' : 'Installing…', bad: 'The image did not reach the device: nothing was installed.'});
    });
  }), function () { lock(false); });
}
$('fw-check').addEventListener('click', function () { return firmware('check'); });
$('fw-test').addEventListener('click', function () { return firmware('test'); });
$('fw-install').addEventListener('click', function () { return firmware('install'); });

function system(action, question, btn, o) {
  if (!window.confirm(question)) return;
  var body = new URLSearchParams(); body.set('ACTION', action);
  return saveRestart($('system-msg'), btn, '/system_apply.html', body, o);
}
var logText = '', logTimer = null;
var logNoise = /DHCPSTATE_|DHCP de novo|\[DOT1X\]|Dot1xNetReceive|ether_type=0x888e/;
function logRender() {
  var v = $('log-view'), f = $('log-filter').value.trim().toLowerCase(), quiet = $('log-quiet').checked;
  var all = logText.split('\n').filter(function (l) { return l.trim() !== ''; });
  var shown = all.filter(function (l) { return (!quiet || !logNoise.test(l)) && (!f || l.toLowerCase().indexOf(f) >= 0); });
  var atEnd = v.hidden || v.scrollTop + v.clientHeight >= v.scrollHeight - 20;
  v.textContent = shown.length ? shown.join('\n') : '(nothing to show)';
  $('log-count').textContent = shown.length + ' of ' + all.length + ' lines, newest at the bottom';
  v.hidden = false; $('log-tools').hidden = false; $('log-download').hidden = false;
  if (atEnd) v.scrollTop = v.scrollHeight;
}
/* Incremental reading: /log.html?FROM=<logPos> answers "<start> <end>\n" and the text from
 * start; start = logPos - 64 (the 64 characters already here, to check it is the same log)
 * or the whole ring. A mismatch means the device restarted: read it all again. */
var logPos = -1, logBusy = false, LOG_OVERLAP = 64;
function logLoad() {
  var out = $('log-msg'), tries = 0;
  if (logBusy) return Promise.resolve();
  logBusy = true;
  function once() {
    return fetch('/log.html?FROM=' + Math.max(logPos, 0) + '&t=' + Date.now(), {cache: 'no-store', signal: AbortSignal.timeout(8000)}).then(function (r) { return r.text(); }).then(function (t) {
      var nl = t.indexOf('\n'), m = /^(\d+) (\d+)$/.exec(nl < 0 ? '' : t.slice(0, nl));
      if (!m) throw new Error('unexpected answer');
      var start = +m[1], end = +m[2], data = t.slice(nl + 1);
      /* anything after the text (a line break of the page template) is not part of the log:
       * with it the length check below failed and every refresh replaced the log with the
       * new piece only */
      if (data.length > end - start) data = data.slice(0, end - start);
      if (logPos >= LOG_OVERLAP && start === logPos - LOG_OVERLAP && data.length === end - start) {
        if (logText.slice(-LOG_OVERLAP) !== data.slice(0, LOG_OVERLAP)) { logPos = -1; return ++tries < 2 ? once() : undefined; }
        logText += data.slice(LOG_OVERLAP);
      } else logText = data;	/* the whole ring */
      logPos = end;
    });
  }
  return fin(once().then(function () {
    /* keep about one ring (32 KB) of lines */
    if (logText.length > 49152) logText = logText.slice(logText.indexOf('\n', logText.length - 32768) + 1);
    logRender();
    msg(out, '');
  }).then(null, function () { msg(out, 'Could not read the log.', 'bad'); }), function () { logBusy = false; });
}
$('log-refresh').addEventListener('click', logLoad);
/* the display options are visible before the first reading: render only once there is a log */
$('log-filter').addEventListener('input', function () { if (logPos >= 0) logRender(); });
$('log-quiet').addEventListener('change', function () { if (logPos >= 0) logRender(); });
$('log-auto').addEventListener('change', function () {
  if (logTimer) { clearInterval(logTimer); logTimer = null; }
  /* only while the log can be seen (Maintenance tab, page in front) */
  if (this.checked) { logLoad(); logTimer = setInterval(function () { if (!document.hidden && currentTab === 'maintenance') logLoad(); }, 5000); }
});
$('log-download').addEventListener('click', function () {
  var a = document.createElement('a');
  a.href = URL.createObjectURL(new Blob([logText], {type: 'text/plain'}));
  a.download = 'extender-log.txt';
  document.body.appendChild(a); a.click(); a.remove();
  setTimeout(function () { URL.revokeObjectURL(a.href); }, 1000);
});
$('log-save').addEventListener('click', function () {
  var out = $('log-msg'), srv = $('log-server').value.trim(), body = new URLSearchParams();
  if (srv && !/^(\d{1,3}\.){3}\d{1,3}(:\d{1,5})?$/.test(srv)) return msg(out, 'Server: an IPv4 address with an optional :port, or empty.', 'bad');
  body.set('ACTION', 'log'); body.set('SERVER', srv);
  return postOK('/system_apply.html', body).then(function () {
    msg(out, srv ? 'Saved. Console lines now go to ' + srv + '.' : 'Saved. Remote syslog is off.', 'good');
  }).then(null, function (err) { msg(out, err.message || 'Could not save the server.', 'bad'); });
});
$('radio-save').addEventListener('click', function () {
  var out = $('radio-msg'), body = new URLSearchParams();
  if (!window.confirm('Save the radio settings and restart the device?')) return;
  body.set('ACTION', 'radio'); body.set('TXPOWER', $('radio-power').value); body.set('BW', $('radio-bw').value);
  body.set('MODE', $('radio-mode').value); body.set('PROT', $('radio-prot').value); body.set('GI', $('radio-gi').value);
  /* the channel is sent only if editable: with a Wi-Fi uplink the main router decides it. It is
   * the saved one: the menu belongs to the Uplink card and may hold a change not saved yet */
  if (!$('channel').disabled && state.channel >= 1 && state.channel <= channelLast()) body.set('CHANNEL', String(state.channel));
  return saveRestart(out, $('radio-save'), '/system_apply.html', body, {text: 'Saved. The device is restarting…'});
});
$('reboot-mode').addEventListener('change', function () { $('reboot-time-box').hidden = this.value !== 'on'; });
$('reboot-save').addEventListener('click', function () {
  var out = $('reboot-msg'), body = new URLSearchParams(), on = $('reboot-mode').value === 'on', at = $('reboot-time').value;
  if (on && !/^([01]\d|2[0-3]):[0-5]\d$/.test(at)) return msg(out, 'Time: HH:MM, for example 04:00.', 'bad');
  body.set('ACTION', 'reboot_at'); body.set('AT', on ? at : '');
  return postOK('/system_apply.html', body).then(function () {
    state.reboot_at = on ? at : '';
    msg(out, on ? 'Saved. The device restarts every day at ' + at + '.' : 'Saved. Scheduled restart is off.', 'good');
  }).then(null, function (err) { msg(out, err.message || 'Could not save.', 'bad'); });
});
$('uplink-wd-save').addEventListener('click', function () {
  var out = $('uplink-wd-msg'), body = new URLSearchParams(), m = $('uplink-wd').value;
  body.set('ACTION', 'uplink_wd'); body.set('MINUTES', m);
  return postOK('/system_apply.html', body).then(function () {
    state.uplink_wd = m;
    msg(out, m === '0' ? 'Saved. No automatic restart for a missing main router.' : 'Saved. The device restarts after ' + m + ' minutes without the main router (at most once an hour).', 'good');
  }).then(null, function (err) { msg(out, err.message || 'Could not save.', 'bad'); });
});
$('diag-run').addEventListener('click', function () {
  var out = $('diag-out'), body = new URLSearchParams(), host = $('diag-host').value.trim(), btn = this;
  if (host && !/^[A-Za-z0-9.-]{1,63}$/.test(host)) { out.hidden = false; out.textContent = 'Use an IPv4 address or a host name.'; return; }
  body.set('ACTION', 'diag'); body.set('HOST', host);
  btn.disabled = true; out.hidden = false; out.textContent = 'Testing ' + (host || 'the main router') + '…';
  return fin(post('/system_apply.html', body, 30000).then(function (text) {
    if (!/^OK\n/.test(text)) throw new Error(text.replace(/^ERROR:\s*/, ''));
    out.textContent = text.replace(/^OK\n/, '').trim();
  }).then(null, function (err) { out.textContent = err.message || 'The test did not complete.'; }), function () { btn.disabled = false; });
});
/* Round-trip time from the firmware, measured in 10 ms system ticks: 0 means under 10 ms */
function rttText(ms) {
  return ms > 0 ? ms + ' ms' : '<10 ms';
}
/* Traceroute: one request per hop (ACTION=trace&TTL=n), each row shown as it arrives */
var traceBusy = false;
$('trace-run').addEventListener('click', function () {
  var out = $('diag-out'), host = $('diag-host').value.trim(), btn = this, ttl, dst = '', silent = 0;
  if (traceBusy) { traceBusy = false; return; }	/* second click: stop */
  if (host && !/^[A-Za-z0-9.-]{1,63}$/.test(host)) { out.hidden = false; out.textContent = 'Use an IPv4 address or a host name.'; return; }
  traceBusy = true; btn.textContent = 'Stop'; $('diag-run').disabled = true;
  out.hidden = false; out.textContent = 'Traceroute to ' + (host || 'the main router') + '…';
  ttl = 1;
  function hop() {
    if (!(ttl <= 30 && traceBusy)) return Promise.resolve();
    var body = new URLSearchParams();
    body.set('ACTION', 'trace'); body.set('HOST', host); body.set('TTL', String(ttl));
    return post('/system_apply.html', body, 10000).then(function (text) {
      if (!/^OK\n/.test(text)) throw new Error(text.replace(/^ERROR:\s*/, ''));
      var lines = text.split('\n'), f = (lines[2] || '').split(' ');
      if (ttl === 1) { dst = lines[1]; out.textContent = 'Traceroute to ' + (host || 'the main router') + (host && host !== dst ? ' (' + dst + ')' : '') + ', up to 30 hops'; }
      out.textContent += '\n' + (ttl < 10 ? ' ' : '') + ttl + '  ' + (f[1] === '*' ? '*' : f[1] + '  ' + rttText(+f[2]));
      silent = f[1] === '*' ? silent + 1 : 0;
      if (f[3] === '1') { out.textContent += '\nReached in ' + ttl + (ttl === 1 ? ' hop.' : ' hops.'); return; }
      if (silent >= 5) { out.textContent += '\nNo answer from 5 routers in a row: stopped (the destination or a router may ignore these requests).'; return; }
      ttl++;
      return hop();
    }).then(null, function (err) { out.textContent += '\n' + (err.message || 'The request did not complete.'); });
  }
  return hop().then(function () {
    if (ttl > 30) out.textContent += '\nNot reached within 30 hops.';
    if (!traceBusy) out.textContent += '\nStopped.';
    traceBusy = false; btn.textContent = 'Traceroute'; $('diag-run').disabled = false;
  });
});
$('addr-mode').addEventListener('change', function () {
  $('addr-fixed').hidden = this.value !== 'static';
  if (this.value === 'static' && !$('addr-ip').value) {
    /* suggestion: the current address received from the router */
    if (devPrev && devPrev.ip) $('addr-ip').value = devPrev.ip;
    if (devPrev && devPrev.netmask) $('addr-mask').value = devPrev.netmask;
    if (devPrev && devPrev.gateway) $('addr-gw').value = devPrev.gateway;
  }
});
$('addr-save').addEventListener('click', function () {
  var out = $('addr-msg'), body = new URLSearchParams(), mode = $('addr-mode').value;
  var ip4 = /^(25[0-5]|2[0-4]\d|1?\d?\d)(\.(25[0-5]|2[0-4]\d|1?\d?\d)){3}$/;
  var ip = $('addr-ip').value.trim(), mask = $('addr-mask').value.trim(), gw = $('addr-gw').value.trim(), dns = $('addr-dns').value.trim();
  body.set('ACTION', 'address'); body.set('MODE', mode);
  if (mode === 'static') {
    if (!ip4.test(ip)) return msg(out, 'IP address: four numbers 0–255 separated by dots.', 'bad');
    if (!ip4.test(mask)) return msg(out, 'Netmask: for example 255.255.255.0.', 'bad');
    if (!ip4.test(gw)) return msg(out, 'Gateway: the address of the main router.', 'bad');
    if (dns && !ip4.test(dns)) return msg(out, 'DNS server: an IPv4 address, or empty.', 'bad');
    body.set('IP', ip); body.set('MASK', mask); body.set('GW', gw); body.set('DNS', dns);
  }
  if (!window.confirm(mode === 'static' ? 'Save the fixed address ' + ip + ' and restart? Open http://' + ip + '/ afterwards.' : 'Use an automatic address and restart?')) return;
  /* the address changes: no automatic reload */
  return saveRestart(out, $('addr-save'), '/system_apply.html', body, {text: 'Saved. The device is restarting…',
    moved: mode === 'static' ? 'Open http://' + ip + '/ in about a minute.' : 'It will ask the main router for an address: find it there and open it in about a minute.'});
});
$('rescue-save').addEventListener('click', function () {
  var out = $('rescue-msg'), body = new URLSearchParams(), addr = $('rescue-addr').value.trim();
  var cidr = /^(25[0-5]|2[0-4]\d|1?\d?\d)(\.(25[0-5]|2[0-4]\d|1?\d?\d)){3}\/([89]|[12]\d|30)$/;
  if (addr && !cidr.test(addr)) return msg(out, 'Rescue address: address/prefix, for example 192.168.11.1/24, or empty.', 'bad');
  var ip = (addr || '192.168.11.1/24').replace(/\/.*/, '');
  if (!window.confirm('Use ' + ip + ' as the rescue address and restart?')) return;
  body.set('ACTION', 'rescue'); body.set('ADDRESS', addr); body.set('WAIT', $('rescue-wait').value);
  return saveRestart(out, $('rescue-save'), '/system_apply.html', body, {text: 'Saved. The device is restarting; the rescue address will be ' + ip + '.'});
});
$('telnet-save').addEventListener('click', function () {
  var out = $('telnet-msg'), body = new URLSearchParams();
  body.set('ACTION', 'telnet'); body.set('TELNET', $('telnet-mode').value);
  return postOK('/system_apply.html', body).then(function () {
    state.telnet_off = $('telnet-mode').value === 'off';
    msg(out, state.telnet_off ? 'Saved. Telnet is off.' : 'Saved. Telnet follows the admin password and WPA2 rules.', 'good');
  }).then(null, function (err) { msg(out, err.message || 'Could not save.', 'bad'); });
});
$('logging-save').addEventListener('click', function () {
  var out = $('logging-msg'), body = new URLSearchParams(), m = $('serial-quiet').value.trim(), lv = $('drv-log').value;
  if (!/^\d{1,3}$/.test(m) || +m > 120) { msg(out, 'Minutes must be a whole number from 0 to 120.', 'bad'); return; }
  if (lv === '3' && !window.confirm('At Trace level the Wi-Fi driver writes the Wi-Fi passwords in clear text to the log. Save anyway?')) return;
  body.set('ACTION', 'logging'); body.set('SERIAL', String(+m)); body.set('DRIVER', lv);
  return postOK('/system_apply.html', body).then(function () {
    state.serial_quiet = +m; state.drv_log = +lv;
    msg(out, (+m ? 'Saved. The serial console goes quiet ' + m + ' min after the last key.' : 'Saved. The serial console is always active.') + ' Wi-Fi driver level ' + $('drv-log').selectedOptions[0].textContent.split(' —')[0] + '.', 'good');
  }).then(null, function (err) { msg(out, err.message || 'Could not save.', 'bad'); });
});
$('region-save').addEventListener('click', function () {
  var out = $('region-msg'), body = new URLSearchParams();
  if (!window.confirm('Save the Wi-Fi region and restart the device?')) return;
  body.set('ACTION', 'region'); body.set('COUNTRY', $('region').value);
  return saveRestart(out, $('region-save'), '/system_apply.html', body, {text: 'Saved. The device is restarting…'});
});
/* fixed-offset time zones, generated here; the European ones with summer time are in the HTML */
var tzFixed = [[-720,''],[-660,'Samoa'],[-600,'Hawaii'],[-540,'Alaska, standard'],[-480,'Pacific, standard'],[-420,'Mountain, standard'],[-360,'Central America'],[-300,'Bogotá, Lima'],[-240,'Caracas, La Paz'],[-210,'Newfoundland, standard'],[-180,'São Paulo, Buenos Aires'],[-120,''],[-60,'Azores, standard'],[0,'UTC, Reykjavík'],[60,'West Africa'],[120,'Cairo, Johannesburg'],[180,'Moscow, Istanbul'],[210,'Tehran'],[240,'Dubai'],[270,'Kabul'],[300,'Karachi'],[330,'India'],[345,'Nepal'],[360,'Dhaka'],[390,'Yangon'],[420,'Bangkok, Jakarta'],[480,'China, Singapore, Perth'],[525,'Eucla'],[540,'Tokyo, Seoul'],[570,'Darwin'],[600,'Brisbane'],[630,'Lord Howe, standard'],[660,'Solomon Islands'],[720,'Fiji'],[765,'Chatham, standard'],[780,'Tonga'],[840,'Kiribati']];
function tzLabel(m) {
  var a = Math.abs(m), h = Math.floor(a / 60), mm = a % 60;
  return 'UTC' + (m < 0 ? '−' : '+') + String(h).padStart(2, '0') + ':' + String(mm).padStart(2, '0');
}
tzFixed.forEach(function (z) {
  var o = document.createElement('option');
  o.value = String(z[0]); o.textContent = tzLabel(z[0]) + (z[1] ? ' — ' + z[1] : '');
  $('tz-fixed').appendChild(o);
});
var tzKnown = ['EU:0', 'EU:60', 'EU:120'].concat(tzFixed.map(function (z) { return String(z[0]); }));
function tzSelect(v) {
  var sel = $('tz-offset');
  if (tzKnown.indexOf(v) < 0 && /^-?\d{1,3}$/.test(v)) {
    tzKnown.push(v);
    var o = document.createElement('option');
    o.value = v; o.textContent = tzLabel(+v) + ' — custom';
    $('tz-fixed').appendChild(o);
  }
  sel.value = v;
}
$('tz-save').addEventListener('click', function () {
  var out = $('mdns-msg'), tz = $('tz-offset').value, body = new URLSearchParams();
  if (!/^(EU:(0|60|120)|-?\d{1,3})$/.test(tz)) return msg(out, 'Choose a time zone.', 'bad');
  body.set('ACTION', 'time'); body.set('TZ', tz);
  return postOK('/system_apply.html', body).then(function () {
    msg(out, 'Saved.', 'good');
  }).then(null, function (err) { msg(out, err.message || 'Could not save the offset.', 'bad'); });
});
$('mdns-save').addEventListener('click', function () {
  var out = $('mdns-msg'), name = $('mdns-name').value.trim(), body = new URLSearchParams();
  if (name && !/^[A-Za-z0-9]([A-Za-z0-9-]{0,61}[A-Za-z0-9])?$/.test(name)) return msg(out, 'Name: letters, digits and “-” (not at the ends), up to 63; or empty.', 'bad');
  body.set('ACTION', 'name'); body.set('NAME', name);
  return postOK('/system_apply.html', body).then(function () {
    msg(out, name ? 'Saved. The device answers as ' + name + '.local now.' : 'Saved. mDNS is off.', 'good');
  }).then(null, function (err) { msg(out, err.message || 'Could not save the name.', 'bad'); });
});
$('backup').addEventListener('click', function () {
  var out = $('backup-msg');
  return fetch('/config_backup.html?t=' + Date.now(), {cache: 'no-store', signal: AbortSignal.timeout(10000)}).then(function (r) { return r.text(); }).then(function (text) {
    if (!/^#PROFILE/.test(text)) throw new Error(text.replace(/^ERROR:\s*/, '') || 'Could not read the settings.');
    var a = document.createElement('a');
    a.href = URL.createObjectURL(new Blob([text], {type: 'text/plain'}));
    a.download = (state.mdns_name || 'extender') + '-settings.txt';
    document.body.appendChild(a); a.click(); a.remove();
    msg(out, 'Settings downloaded. Keep the file private: it contains passwords.', 'good');
  }).then(null, function (err) { msg(out, err.message || 'Could not download the settings.', 'bad'); });
});
$('restore').addEventListener('click', function () {
  var out = $('backup-msg'), f = ($('restore-file').files || [])[0];
  if (!state.admin_password_set) return msg(out, 'Set an admin password first (System → Access).', 'bad');
  if (!f) return msg(out, 'Choose a settings file first.', 'bad');
  if (f.size > 32000) return msg(out, 'That file is too large to be a settings file.', 'bad');
  if (!window.confirm('Replace the settings with “' + f.name + '” and restart the device?')) return;
  var body = new FormData();
  body.append('config', f, f.name);
  /* the restored settings may change the network and the address: no automatic reload */
  return saveRestart(out, $('restore'), '/config_restore.html', body, {ms: 10000, text: 'Restored. Restarting…',
    moved: 'Reconnect with the restored settings in about one minute.', bad: 'The settings were probably not restored: reload this page and check.'});
});
/* Wi-Fi network on/off (ACTION=netoff with the numbers of the networks that are off) */
function netSwitch(n, c) {
  var out = $('setup-msg'), body = new URLSearchParams(), off = [], k;
  if (!c.checked && n === 1 && !window.confirm('Switch off network 1? It becomes hidden and nobody can join it; a device connected through it loses the connection. The page stays reachable through the main router\'s network, the Ethernet port and the rescue address ' + ((state.rescue_address || '192.168.11.1/24').replace(/\/.*/, '')) + '.')) { c.checked = true; return; }
  for (k = 1; k <= NET_MAX; k++) if (!$('net' + k + '-on').checked) off.push(k);
  body.set('ACTION', 'netoff'); body.set('OFF', off.join(','));
  c.disabled = true;
  return fin(postOK('/system_apply.html', body).then(function () {
    (state.networks || []).forEach(function (x, i) { x.off = off.indexOf(i + 1) >= 0 ? 1 : 0; });
    netDim(n, !c.checked);
    msg(out, 'Network ' + n + (c.checked ? ' switched on.' : ' switched off.') + ' Applied at once, kept after a restart.', 'good');
    netSums(); renderStatus();
  }).then(null, function (err) { c.checked = !c.checked; netSums(); msg(out, err.message || 'Could not change the network.', 'bad'); }), function () { c.disabled = false; });
}
$('counters-reset').addEventListener('click', function () {
  var out = $('system-msg'), body = new URLSearchParams();
  if (!window.confirm('Reset the traffic counters? The interface totals restart from zero, and the traffic history saved in this browser is cleared.')) return;
  body.set('ACTION', 'counters');
  return postOK('/system_apply.html', body).then(function () {
    TH = {ifs: {}, cl: {}, clcov: {}}; thSave(); thDraw('if'); thDraw('cl');
    devPrev = null; clPrev = null;	/* the totals restart: no rate from the old ones */
    msg(out, 'Traffic counters reset.', 'good');
    devLoad();
  }).then(null, function (err) { msg(out, err.message || 'Could not reset the counters.', 'bad'); });
});
$('reboot').addEventListener('click', function () { return system('reboot', 'Restart the device now?', $('reboot'), {text: 'Restarting…'}); });
$('factory').addEventListener('click', function () { return system('factory', 'Erase all settings and restore factory defaults? The device restarts with an open network named “Extender-<MAC>” and no admin password.', $('factory'), {text: 'Restoring defaults…', moved: 'Reconnect to the “Extender-…” network in about one minute.'}); });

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
var TH_IFCOLOR = {apcli0: TH_COLORS[0], ra0: TH_COLORS[1], eth0: TH_COLORS[2], eth1: TH_COLORS[4]};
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
function thOk(dt) { return dt > 0 && dt <= 180; }
function thSane(bytes, dt) { return bytes / dt < 125e6; }
function thSampleIfs(list, t) {
  if (!devPrev) return;
  var dt = (t - devPrev.t) / 1000, t1 = t / 1000;
  if (!thOk(dt)) return;
  list.forEach(function (x) {
    var old = devPrev.ifs[x.name];
    if (!old) return;
    var rx = devDelta(x.rx, old.rx), tx = devDelta(x.tx, old.tx);
    if (!thSane(rx, dt) || !thSane(tx, dt)) return;
    var h = TH.ifs[x.name] || (TH.ifs[x.name] = {s: {}});
    h.n = {eth0: 'Ethernet', ra0: 'Wi-Fi AP', apcli0: 'Uplink', eth1: 'WAN'}[x.name] || x.label || x.name;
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
  var order = ['apcli0', 'ra0', 'eth0', 'eth1'], groups;
  if (isCl) {
    var macs = Object.keys(TH.cl).map(function (m) { return [m, thStats(TH.cl[m].s, dir).bytes]; }).sort(function (a, b) { return b[1] - a[1]; });
    groups = macs.slice(0, 7).map(function (m, i) { return {keys: [m[0]], name: TH.cl[m[0]].n, color: TH_COLORS[i], bytes: m[1]}; });
    if (macs.length > 7) groups.push({keys: macs.slice(7).map(function (m) { return m[0]; }), name: (macs.length - 7) + ' other devices', color: TH_COLORS[7],
      bytes: macs.slice(7).reduce(function (a, m) { return a + m[1]; }, 0)});
  } else {
    groups = Object.keys(TH.ifs).sort(function (a, b) { return order.indexOf(a) - order.indexOf(b); })
      .map(function (n) { return {keys: [n], name: TH.ifs[n].n, color: TH_IFCOLOR[n] || TH_COLORS[7], bytes: thStats(TH.ifs[n].s, dir).bytes}; });
  }
  var items = id('items');
  items.textContent = '';
  thChip(items, 'All', !single, '', '', function () { V.sel = ''; thSaveView(); thDraw(g0); });
  groups.forEach(function (g) {
    var one = g.keys.length === 1, b = thChip(items, g.name, single === g.keys[0], g.color, devBytes(g.bytes),
      one ? function () { V.sel = V.sel === g.keys[0] ? '' : g.keys[0]; thSaveView(); thDraw(g0); } : null);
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
function devDelta(now, old) { var d = now - old; return d < 0 ? d + 4294967296 : d; }
/* the user has the focus inside the table, or text selected in it: rebuilding the rows would lose both */
function tableInUse(box) {
  var a = document.activeElement, s = window.getSelection ? window.getSelection() : null;
  if (!box.contains) return false;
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
      $('dev-ip').textContent = d.ip ? d.ip + (bits ? '/' + bits : '') + (src ? ' — ' + src : '') + (d.ip !== d.rescue_ip ? '; also reachable at ' + d.rescue_ip : '') : 'none yet';
      $('dev-gw').textContent = d.gateway || '–';
    }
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
      $('dev-net-txt').textContent = 'packets ' + cl + '% · headers ' + mb + '%' + (peak ? ' · peak ' + peak + '%' : '') + (d.net_drops ? ' · ' + d.net_drops + '× full' : '');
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
      var shortName = {eth0: 'Ethernet', ra0: 'Wi-Fi AP', apcli0: 'Uplink', eth1: 'WAN'}[x.name] || x.label;
      var now = old && dt > 0;
      [shortName + (x.up ? '' : ' (down)'),
       now ? devSpeed(x.rx, old.rx, dt) : '–', now ? devSpeed(x.tx, old.tx, dt) : '–',
       devBytes(x.rx_total ? x.rx_total[0] * 4294967296 + x.rx_total[1] : x.rx), devBytes(x.tx_total ? x.tx_total[0] * 4294967296 + x.tx_total[1] : x.tx)].forEach(function (v, i) {
        var td = document.createElement('td'); td.textContent = v; if (i) td.className = 'nowrap'; tr.appendChild(td);
      });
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
function clAction(op, mac, label, c, saved) {
  var out = $('cl-msg'), body = new URLSearchParams(), name = null, ip = null;
  if (op === 'block' && !window.confirm('Block ' + label + ' (' + mac + ')? It will be disconnected and refused on the networks open to everyone.')) return;
  if (op === 'name') {
    var nm = window.prompt('Name of ' + label + ' (up to 16 bytes, without ; | =), empty to remove it:', saved.name || dvCleanName(c.name || ''));
    if (nm == null) return;
    name = nm.trim();
    if (!dvNameOK(name)) return msg(out, 'The name may have up to 16 bytes (fewer with accented letters), without ; | =.', 'bad');
  } else if (op === 'fixip') {
    var ad = window.prompt('Fixed address of ' + label + ' (empty to remove it):', c.ip || saved.ip || '');
    if (ad == null) return;
    ip = ad.trim();
    if (ip && !IPV4.test(ip)) return msg(out, 'Address: four numbers 0-255, for example 10.0.1.50.', 'bad');
    if (ip && (state.devices || []).some(function (d) { return d.mac !== mac && d.ip === ip; })) return msg(out, ip + ' is already the fixed address of another device.', 'bad');
  } else if ((op === 'allow' || op === 'block') && !saved.name && c.name) name = dvCleanName(c.name) || null;
  body.set('ACTION', 'client'); body.set('OP', op); body.set('MAC', mac);
  if (name != null) body.set('NAME', name);
  if (ip != null) body.set('IP', ip);
  return postOK('/system_apply.html', body).then(function () {
    if (op !== 'disconnect') dvMerge(op, mac, name, ip);
    msg(out, op === 'block' ? label + ' blocked. Unblock it under Network → Devices.'
      : op === 'allow' ? label + ' allowed: it may join the networks open only to the allowed devices (Network → Client access).'
      : op === 'default' ? label + ' is back to the default access.'
      : op === 'name' ? (name ? label + ' named ' + name + '.' : 'Name removed.')
      : op === 'fixip' ? (ip ? label + ' gets ' + ip + ' from its next request (reconnect it to apply at once).' : 'Fixed address removed.')
      : label + ' disconnected; it may connect again.', 'good');
    setTimeout(clLoad, 1500);
  }).then(null, function (err) { msg(out, err.message || 'Could not apply.', 'bad'); });
}
/* Port forwarding and static routes (panes of the Network tab): read from the device when
 * the pane opens (and after a save, for the status of each line); edited as a list, saved
 * whole with one request. */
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

var pfRules = [], pfLoaded = false, pfDirty = false, PF_PROTO = {tcp: 'TCP', udp: 'UDP', tcpudp: 'TCP+UDP'};
function pfPorts(s) { var m = /^(\d{1,5})(?:-(\d{1,5}))?$/.exec(s); if (!m) return null; var a = +m[1], b = m[2] ? +m[2] : a; return a >= 1 && b <= 65535 && a <= b ? [a, b] : null; }
function pfText(r) {
  var e = pfPorts(r.ext) || [0, 0], i = r.int ? +r.int : e[0];
  return (r.name ? r.name + ': ' : '') + PF_PROTO[r.proto] + ' ' + r.ext + ' → ' + r.ip + ':' + (e[1] > e[0] ? i + '-' + (i + e[1] - e[0]) : i);
}
function pfOverlap(a, b) {
  var x = pfPorts(a.ext), y = pfPorts(b.ext);
  return a.on && b.on && (a.proto === b.proto || a.proto === 'tcpudp' || b.proto === 'tcpudp') && x[0] <= y[1] && y[0] <= x[1];
}
function pfRender() {
  var ul = $('pf-list');
  if (!pfRules.length) return listEmpty(ul, 'None.');
  ul.textContent = '';
  pfRules.forEach(function (r, i) {
    listItem(ul, pfText(r), r.status || 'not saved', r.status === 'applied', r.on,
      function () { r.on = !r.on; r.status = 'not saved'; pfDirty = true; pfRender(); msg($('pf-msg'), 'Changed: press Save to apply.'); },
      function () { pfRules.splice(i, 1); pfDirty = true; pfRender(); msg($('pf-msg'), 'Removed from the list: press Save to apply.'); });
  });
}
function pfLoad() {
  return getJSON('/port_fwd.html').then(function (d) {
    pfRules = (d.rules || []).map(function (r) { return {on: !!r.on, name: r.name || '', proto: r.proto, ext: r.ext, ip: r.ip, int: r.int || '', status: r.status}; });
    pfLoaded = true; pfDirty = false;
    $('pf-where').textContent = d.available
      ? 'Forwarded from ' + (d.address || 'the Internet-side address (not known yet)') + ' to NAT network' + ((d.networks || []).length > 1 ? 's ' : ' ') + (d.networks || []).join(', ') + '.'
      : 'Not available now: forwarding needs a NAT network behind this device (a router mode, or a NAT network next to bridged ones).';
    pfRender();
  }).then(null, function () { msg($('pf-msg'), 'Could not read the forwarding rules.', 'bad'); });
}
$('pf-add').addEventListener('click', function () {
  var out = $('pf-msg'), r = {on: true, name: $('pf-name').value.trim(), proto: $('pf-proto').value, ext: $('pf-ext').value.trim(), ip: $('pf-ip').value.trim(), int: $('pf-int').value.trim()};
  var e = pfPorts(r.ext), tcp = r.proto !== 'udp', udp = r.proto !== 'tcp';
  if (!pfLoaded) return msg(out, 'The rules are not loaded yet.', 'bad');
  if (!/^[\x20-\x3a\x3c-\x7e]{0,32}$/.test(r.name)) return msg(out, 'Name: up to 32 printable ASCII characters, without “;”.', 'bad');
  if (!e) return msg(out, 'External port: 1–65535, or a range such as 6000-6010.', 'bad');
  if (!IPV4.test(r.ip)) return msg(out, 'Device address: four numbers 0-255, for example 10.0.1.50.', 'bad');
  if (r.int && (!/^\d{1,5}$/.test(r.int) || +r.int < 1 || +r.int + e[1] - e[0] > 65535)) return msg(out, 'Device port: 1–65535 (the range must fit), or empty for the external port.', 'bad');
  if (+r.int === e[0]) r.int = '';
  if ((tcp && e[0] <= 80 && e[1] >= 80) || (tcp && e[0] <= 23 && e[1] >= 23) || (udp && e[0] <= 68 && e[1] >= 67)) return msg(out, 'TCP 80 (web page), TCP 23 (Telnet) and UDP 67-68 (DHCP) stay with this device.', 'bad');
  if (pfRules.length >= 16) return msg(out, 'At most 16 rules.', 'bad');
  if (pfRules.some(function (x) { return pfOverlap(x, r); })) return msg(out, 'That external port is already forwarded.', 'bad');
  pfRules.push(r); pfDirty = true;
  ['pf-name', 'pf-ext', 'pf-ip', 'pf-int'].forEach(function (id) { $(id).value = ''; });
  pfRender(); msg(out, 'Added to the list: press Save to apply.');
});
$('pf-save').addEventListener('click', function () {
  var out = $('pf-msg'), body = new URLSearchParams();
  if (!pfLoaded) return msg(out, 'The rules are not loaded yet.', 'bad');
  body.set('RULES', pfRules.map(function (r) { return [r.on ? 1 : 0, r.name, r.proto, r.ext, r.ip, r.int].join(';'); }).join('\n'));
  return postOK('/port_fwd_apply.html', body).then(function () {
    msg(out, pfRules.length ? 'Saved and applied: ' + pfRules.length + (pfRules.length === 1 ? ' rule.' : ' rules.') : 'Saved: no forwarding.', 'good');
    pfDirty = false;
    return pfLoad();
  }).then(null, function (err) { msg(out, err.message || 'Could not save the rules.', 'bad'); });
});

var rtRoutes = [], rtLoaded = false, rtDirty = false;
function rtRender() {
  var ul = $('rt-list');
  if (!rtRoutes.length) return listEmpty(ul, 'None.');
  ul.textContent = '';
  rtRoutes.forEach(function (r, i) {
    listItem(ul, r.dest + ' via ' + r.gateway, r.status || 'not saved', r.status === 'active', r.on,
      function () { r.on = !r.on; r.status = 'not saved'; rtDirty = true; rtRender(); msg($('rt-msg'), 'Changed: press Save to apply.'); },
      function () { rtRoutes.splice(i, 1); rtDirty = true; rtRender(); msg($('rt-msg'), 'Removed from the list: press Save to apply.'); });
  });
}
function rtLoad() {
  return getJSON('/routes.html').then(function (d) {
    rtRoutes = (d.routes || []).map(function (r) { return {on: !!r.on, dest: r.dest, gateway: r.gateway, status: r.status}; });
    rtLoaded = true; rtDirty = false;
    rtRender();
  }).then(null, function () { msg($('rt-msg'), 'Could not read the routes.', 'bad'); });
}
$('rt-add').addEventListener('click', function () {
  var out = $('rt-msg'), dest = $('rt-dest').value.trim(), gw = $('rt-gw').value.trim(), m = /^([\d.]+)\/(\d{1,2})$/.exec(dest);
  if (!rtLoaded) return msg(out, 'The routes are not loaded yet.', 'bad');
  if (!m || !IPV4.test(m[1]) || +m[2] < 1 || +m[2] > 32) return msg(out, 'Destination: network/prefix, for example 10.9.0.0/16.', 'bad');
  if (!IPV4.test(gw)) return msg(out, 'Gateway: four numbers 0-255, for example 192.168.1.2.', 'bad');
  /* the network address of the destination (as the device stores it) */
  var bits = +m[2], n = m[1].split('.').reduce(function (a, o) { return a * 256 + +o; }, 0), size = Math.pow(2, 32 - bits);
  n = n - n % size;
  dest = [n >>> 24 & 255, n >>> 16 & 255, n >>> 8 & 255, n & 255].join('.') + '/' + bits;
  if (rtRoutes.length >= 16) return msg(out, 'At most 16 routes.', 'bad');
  if (rtRoutes.some(function (r) { return r.dest === dest; })) return msg(out, dest + ' is already in the list.', 'bad');
  rtRoutes.push({on: true, dest: dest, gateway: gw}); rtDirty = true;
  $('rt-dest').value = ''; $('rt-gw').value = '';
  rtRender(); msg(out, 'Added to the list: press Save to apply.');
});
$('rt-save').addEventListener('click', function () {
  var out = $('rt-msg'), body = new URLSearchParams();
  if (!rtLoaded) return msg(out, 'The routes are not loaded yet.', 'bad');
  body.set('ROUTES', rtRoutes.map(function (r) { return [r.on ? 1 : 0, r.dest, r.gateway].join(';'); }).join('\n'));
  return postOK('/routes_apply.html', body).then(function () {
    msg(out, rtRoutes.length ? 'Saved and applied: ' + rtRoutes.length + (rtRoutes.length === 1 ? ' route.' : ' routes.') : 'Saved: no static routes.', 'good');
    rtDirty = false;
    return rtLoad();
  }).then(null, function (err) { msg(out, err.message || 'Could not save the routes.', 'bad'); });
});
/* read when the pane opens (not over changes not saved yet); at the start for the panes that were left open */
function listsOpen() {
  if (pane('h-pfwd').open) pfLoad();
  if (pane('h-routes').open) rtLoad();
}
/* reopening a card keeps a list with changes not saved yet */
pane('h-pfwd').addEventListener('toggle', function () { if (pane('h-pfwd').open && stateReady && !pfDirty) pfLoad(); });
pane('h-routes').addEventListener('toggle', function () { if (pane('h-routes').open && stateReady && !rtDirty) rtLoad(); });

/* Group of devices: what a member applies from the group (state.group_managed, for example
 * "wifi:1,3;clients;fw;time;admin;maint") is said on the panes it concerns, and a save of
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
function grpBanners() {
  var member = state.group_role === 'member' && !!state.group_managed, g = grpParse(member ? state.group_managed : '');
  var tail = ' A change made here is replaced at the next sync.';
  [['networks', g.wifi.length, 'From the group: ' + grpNets(g.wifi) + ' (name, security, password, on/off, VLAN) come from the controller: change them there. The other networks stay this device’s.' + tail],
    ['clients', g.clients, 'From the group: the minimum signal and the speed limits come from the controller: change them there.' + tail],
    ['devices', g.clients, 'From the group: the devices (names, fixed addresses, access) come from the controller: change them there.' + tail],
    ['firewall', g.fw, 'From the group: the traffic rules come from the controller: change them there.' + tail],
    ['time', g.time, 'From the group: the time zone comes from the controller (name and region stay this device’s).' + tail],
    ['leds', g.time, 'From the group: the LED mode and the LED functions come from the controller.' + tail],
    ['buttons', g.time, 'From the group: the button actions come from the controller.' + tail],
    ['admin', g.admin, 'From the group: user name and password come from the controller: change them there.' + tail],
    ['restart', g.maint, 'From the group: the daily restart and the restart without the main router come from the controller (this device restarts a few minutes after the time set there).' + tail],
    ['log', g.maint, 'From the group: the remote syslog server comes from the controller.' + tail],
    ['telnet', g.maint, 'From the group: Telnet on or off comes from the controller.' + tail]].forEach(function (b) {
    var el = $('grp-m-' + b[0]);
    el.hidden = !(member && b[1]);
    el.textContent = b[2];
  });
}
/* the category a save changes: by page, or by ACTION of /system_apply.html */
var GRP_SAVES = {'/setup_apply.html': 'wifi', '/admin_apply.html': 'admin', '/fw_apply.html': 'fw'};
var GRP_ACTIONS = {time: 'time', led: 'time', button: 'time', netoff: 'wifi', clientlimits: 'clients', client: 'clients', wifiaccess: 'clients', devices: 'clients',
  log: 'maint', telnet: 'maint', uplink_wd: 'maint', reboot_at: 'maint'};
function grpGuard(url, body) {
  if (state.group_role !== 'member' || !state.group_managed) return true;
  var cat = GRP_SAVES[url] || (url === '/system_apply.html' && body && typeof body.get === 'function' ? GRP_ACTIONS[body.get('ACTION')] : '');
  var g = grpParse(state.group_managed);
  if (!cat || !(cat === 'wifi' ? g.wifi.length : g[cat])) return true;
  return window.confirm('From the group: ' + (cat === 'wifi' ? grpNets(g.wifi) : GRP_NAMES[cat]) + '. The controller replaces a change made here at its next sync (within about a minute): change it on the controller instead. Save here anyway?');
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
    grp = glob.groupTab({$: $, msg: msg, post: post, getJSON: getJSON, delay: delay, asciiKey: asciiKey, copyText: copyText, pane: pane,
      parse: grpParse, nets: grpNets, describe: grpDescribe, banners: grpBanners, names: GRP_NAMES, cats: GRP_CATS,
      state: function () { return state; }, visible: function () { return currentTab === 'group' && stateReady; }});
    grp.tab();
  };
  s.onerror = failed;
  s.src = '/group.js';
  document.body.appendChild(s);
}

/* LEDs (System tab): on, off, or off during a window */
function ledFill() {
  var v = state.led || '', w = /^(\d\d:\d\d)-(\d\d:\d\d)$/.exec(v);
  $('led-mode').value = v === 'off' ? 'off' : w ? 'night' : 'on';
  if (w) { $('led-from').value = w[1]; $('led-to').value = w[2]; }
  $('led-night').hidden = !w;
  $('led-msg').textContent = state.led_off ? 'Now: off.' : '';
  /* LED functions: the configured entries, compacted in rows 1..n (the others hidden); pin
   * choices are the pins usable now (led_pins), plus a saved pin that is not */
  var pins = (state.led_pins || []).slice(), names = {37: 'WPS LED on this board', 39: 'Ethernet P4 LED', 40: 'Ethernet P3 LED', 41: 'Ethernet P2 LED', 42: 'Ethernet P1 LED', 43: 'Ethernet P0 LED', 44: 'Wi-Fi LED'};
  var leds = (state.leds || []).filter(function (l) { return l && l.pin != null; }).slice(0, LED_MAX);
  leds.forEach(function (l) { if (pins.indexOf(l.pin) < 0) pins.push(l.pin); });
  for (var n = 1; n <= LED_MAX; n++) {
    var sel = $('led' + n + '-pin'), o = document.createElement('option');
    sel.textContent = ''; o.value = ''; o.textContent = 'Choose a pin'; sel.appendChild(o);
    pins.forEach(function (p) {
      var po = document.createElement('option');
      po.value = String(p);
      po.textContent = 'GPIO' + p + (names[p] ? ' (' + names[p] + ')' : '') + ((state.led_pins || []).indexOf(p) < 0 ? ' - not usable now' : '');
      sel.appendChild(po);
    });
    ledSet(n, leds[n - 1] || {});
  }
  ledCount = leds.length;
  ledShow();
}
var LED_FUNCS = ['hardware', 'off', 'on', 'uplink', 'signal', 'clients', 'activity'], LED_MAX = 5, ledCount = 0;
/* row n: values of entry l ({pin, level, function}; {} = a new row) */
function ledSet(n, l) {
  $('led' + n + '-pin').value = l.pin == null ? '' : String(l.pin);
  $('led' + n + '-level').value = l.level === 'low' ? 'low' : 'high';
  $('led' + n + '-func').value = LED_FUNCS.indexOf(l.function) >= 0 ? l.function : 'hardware';
}
function ledGet(n) {
  var pin = $('led' + n + '-pin').value;
  return {pin: pin === '' ? null : +pin, level: $('led' + n + '-level').value, function: $('led' + n + '-func').value};
}
function ledShow() {
  for (var n = 1; n <= LED_MAX; n++) $('led' + n + '-row').hidden = n > ledCount;
  $('led-add').disabled = ledCount >= LED_MAX;
}
/* "<pin>;<high|low>;<function>" of LED row n, '' when unused */
function ledEntry(n) {
  var l = ledGet(n);
  return n > ledCount || l.pin == null ? '' : l.pin + ';' + l.level + ';' + l.function;
}
$('led-add').addEventListener('click', function () {
  if (ledCount >= LED_MAX) return;
  ledCount++; ledSet(ledCount, {}); ledShow();
});
/* Remove: the rows below move up one place (order kept); saved with Save */
[1, 2, 3, 4, 5].forEach(function (n) {
  $('led' + n + '-remove').addEventListener('click', function () {
    for (var k = n; k < ledCount; k++) ledSet(k, ledGet(k + 1));
    ledCount = Math.max(0, ledCount - 1); ledShow();
  });
});
$('led-mode').addEventListener('change', function () { $('led-night').hidden = $('led-mode').value !== 'night'; });
$('led-save').addEventListener('click', function () {
  var out = $('led-msg'), mode = $('led-mode').value, from = $('led-from').value, to = $('led-to').value, hhmm = /^([01]\d|2[0-3]):[0-5]\d$/;
  var v = mode === 'night' ? from + '-' + to : mode, body = new URLSearchParams(), used = {}, n, pin;
  if (mode === 'night' && (!hhmm.test(from) || !hhmm.test(to))) return msg(out, 'Times: HH:MM, for example 22:00 and 07:00.', 'bad');
  if (mode === 'night' && from === to) return msg(out, 'Choose two different times.', 'bad');
  for (n = 1; n <= ledCount; n++) {
    pin = $('led' + n + '-pin').value;
    if (pin === '') return msg(out, 'LED ' + n + ': choose a GPIO pin, or remove the LED.', 'bad');
    if (used[pin]) return msg(out, 'LED ' + n + ': GPIO' + pin + ' is already used by LED ' + used[pin] + '.', 'bad');
    used[pin] = n;
  }
  body.set('ACTION', 'led'); body.set('LED', v);
  for (n = 1; n <= LED_MAX; n++) body.set('LED' + n, ledEntry(n));
  return postOK('/system_apply.html', body).then(function () {
    state.led = mode === 'on' ? '' : v;
    state.leds = [];
    for (n = 1; n <= LED_MAX; n++) state.leds.push(n <= ledCount ? ledGet(n) : {pin: null, level: 'high', function: 'hardware'});
    msg(out, mode === 'on' ? 'Saved. The LEDs are on.' : mode === 'off' ? 'Saved. The LEDs are off.' : 'Saved. The LEDs are off every day from ' + from + ' to ' + to + ' (device time).', 'good');
  }).then(null, function (err) { msg(out, err.message || 'Could not save.', 'bad'); });
});

/* Buttons (System tab): short press of the reset button, extra buttons on GPIO pins */
var BTN_ACTS = ['none', 'reboot', 'leds', 'uplink'], BTN_MAX = 2, btnCount = 0;
function btnFill() {
  $('btn-rst').value = BTN_ACTS.indexOf(state.btn_rst) >= 0 ? state.btn_rst : 'reboot';
  /* the configured buttons, compacted in rows 1..n; pin choices: usable now (btn_pins) plus a saved pin */
  var pins = (state.btn_pins || []).slice();
  var btns = (state.buttons || []).filter(function (b) { return b && b.pin != null; }).slice(0, BTN_MAX);
  btns.forEach(function (b) { if (pins.indexOf(b.pin) < 0) pins.push(b.pin); });
  for (var n = 1; n <= BTN_MAX; n++) {
    var sel = $('btn' + n + '-pin'), o = document.createElement('option');
    sel.textContent = ''; o.value = ''; o.textContent = 'Choose a pin'; sel.appendChild(o);
    pins.slice().sort(function (a, b) { return a - b; }).forEach(function (p) {
      var po = document.createElement('option');
      po.value = String(p);
      po.textContent = 'GPIO' + p + ((state.btn_pins || []).indexOf(p) < 0 ? ' - not usable now' : '');
      sel.appendChild(po);
    });
    btnSet(n, btns[n - 1] || {});
  }
  btnCount = btns.length;
  btnShow();
}
function btnSet(n, b) {
  $('btn' + n + '-pin').value = b.pin == null ? '' : String(b.pin);
  $('btn' + n + '-level').value = b.level === 'high' ? 'high' : 'low';
  $('btn' + n + '-short').value = BTN_ACTS.indexOf(b.short) >= 0 ? b.short : 'none';
  $('btn' + n + '-long').value = BTN_ACTS.indexOf(b.long) >= 0 ? b.long : 'none';
}
function btnGet(n) {
  var pin = $('btn' + n + '-pin').value;
  return {pin: pin === '' ? null : +pin, level: $('btn' + n + '-level').value, short: $('btn' + n + '-short').value, long: $('btn' + n + '-long').value};
}
function btnShow() {
  for (var n = 1; n <= BTN_MAX; n++) $('btn' + n + '-row').hidden = n > btnCount;
  $('btn-add').disabled = btnCount >= BTN_MAX;
}
/* "<pin>;<low|high>;<short>;<long>" of button row n, '' when unused */
function btnEntry(n) {
  var b = btnGet(n);
  return n > btnCount || b.pin == null ? '' : b.pin + ';' + b.level + ';' + b.short + ';' + b.long;
}
$('btn-add').addEventListener('click', function () {
  if (btnCount >= BTN_MAX) return;
  btnCount++; btnSet(btnCount, {}); btnShow();
});
[1, 2].forEach(function (n) {
  $('btn' + n + '-remove').addEventListener('click', function () {
    for (var k = n; k < btnCount; k++) btnSet(k, btnGet(k + 1));
    btnCount = Math.max(0, btnCount - 1); btnShow();
  });
});
$('btn-save').addEventListener('click', function () {
  var out = $('btn-msg'), body = new URLSearchParams(), used = {}, ledPins = {}, n, pin;
  (state.leds || []).forEach(function (l, i) { if (l && l.pin != null) ledPins[l.pin] = i + 1; });
  for (n = 1; n <= btnCount; n++) {
    pin = $('btn' + n + '-pin').value;
    if (pin === '') return msg(out, 'Button ' + n + ': choose a GPIO pin, or remove the button.', 'bad');
    if (used[pin]) return msg(out, 'Button ' + n + ': GPIO' + pin + ' is already used by button ' + used[pin] + '.', 'bad');
    if (ledPins[pin]) return msg(out, 'Button ' + n + ': GPIO' + pin + ' is used by LED ' + ledPins[pin] + '.', 'bad');
    used[pin] = n;
  }
  body.set('ACTION', 'button'); body.set('BTN_RST', $('btn-rst').value);
  for (n = 1; n <= BTN_MAX; n++) body.set('BTN' + n, btnEntry(n));
  return postOK('/system_apply.html', body).then(function () {
    state.btn_rst = $('btn-rst').value;
    state.buttons = [];
    for (n = 1; n <= BTN_MAX; n++) state.buttons.push(n <= btnCount ? btnGet(n) : {pin: null, level: 'low', short: 'none', long: 'none'});
    msg(out, 'Saved. Applied at once.', 'good');
  }).then(null, function (err) { msg(out, err.message || 'Could not save.', 'bad'); });
});

/* Devices (init/wifi_acl.c): state.devices = [{mac, name, ip, access: default|allow|block, nets: [] (all) or [n..]}],
 * state.devices_max, state.allow_nets = networks open only to the allowed devices. dvList is the list being edited,
 * sent whole with Save (ACTION=devices); the Status tab changes one device at once (ACTION=client). */
var DV_NAME_BYTES = 16, dvList = [], dvNew = {nets: []}, dvGone = {};	/* dvGone: devices removed in the list being edited, not saved yet */
var DV_ACCESS = [['default', 'Default'], ['allow', 'Allow'], ['block', 'Block']];
function dvSaved(mac) {
  var d = (state.devices || []).filter(function (x) { return x.mac === mac.toLowerCase(); })[0];
  return d || {mac: mac, name: '', ip: '', access: 'default', nets: []};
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
function dvActive() { var a = []; (state.networks || []).forEach(function (x, i) { if (x.enabled) a.push(i + 1); }); return a; }
function dvMax() { return +state.devices_max || 48; }
/* first problem of a list: {i: row, f: field, text}, or null */
function dvCheck(list) {
  var macs = {}, ips = {}, i, d, who;
  for (i = 0; i < list.length; i++) {
    d = list[i]; who = (d.name ? d.name + ' ' : '') + '(' + d.mac + '): ';
    if (!/^([0-9a-f]{2}:){5}[0-9a-f]{2}$/.test(d.mac)) return {i: i, f: 'mac', text: 'MAC: six pairs of hexadecimal digits, for example aa:bb:cc:dd:ee:ff.'};
    if (parseInt(d.mac.slice(0, 2), 16) & 1) return {i: i, f: 'mac', text: d.mac + ' is a group address, not a device.'};
    if (macs[d.mac]) return {i: i, f: 'mac', text: d.mac + ' is already in the list.'};
    macs[d.mac] = 1;
    if (!dvNameOK(d.name)) return {i: i, f: 'name', text: who + 'the name may have up to 16 bytes (fewer with accented letters), without ; | =.'};
    if (d.ip && !IPV4.test(d.ip)) return {i: i, f: 'ip', text: who + 'address: four numbers 0-255, for example 10.0.1.50.'};
    if (d.ip && ips[d.ip]) return {i: i, f: 'ip', text: d.ip + ' is already the fixed address of another device.'};
    if (d.ip) ips[d.ip] = 1;
    if (!d.name && !d.ip && d.access === 'default') return {i: i, f: 'name', text: who + 'give it a name, a fixed address or an access.'};
  }
  return list.length > dvMax() ? {i: dvMax(), f: 'mac', text: 'At most ' + dvMax() + ' devices.'} : null;
}
function dvNorm(d) { return {mac: String(d.mac).trim().toLowerCase().replace(/-/g, ':'), name: String(d.name || '').trim(), ip: String(d.ip || '').trim(), access: d.access || 'default', nets: (d.nets || []).slice()}; }
function dvToggleNet(d, n, on) {
  d.nets = d.nets.filter(function (x) { return x !== n; });
  if (on) d.nets.push(n);
  d.nets.sort(function (a, b) { return a - b; });
}
/* ticks for the active networks; none ticked = all. Networks not active keep their value in d.nets */
function dvNetBoxes(box, d, idp, who) {
  var act = dvActive();
  box.textContent = '';
  if (act.length < 2) { box.textContent = 'All'; return; }
  act.forEach(function (n) {
    var l = document.createElement('label'), c = document.createElement('input');
    l.className = 'check'; c.type = 'checkbox'; c.id = idp + n; c.checked = d.nets.indexOf(n) >= 0;
    c.setAttribute('aria-label', 'Network ' + n + ' for ' + who);
    c.addEventListener('change', function () { dvToggleNet(d, n, c.checked); });
    l.appendChild(c); l.appendChild(document.createTextNode(' ' + n)); box.appendChild(l);
  });
}
function dvSelect(id, value, label) {
  var s = document.createElement('select');
  s.id = id; s.setAttribute('aria-label', label);
  DV_ACCESS.forEach(function (o) { var op = document.createElement('option'); op.value = o[0]; op.textContent = o[1]; s.appendChild(op); });
  s.value = value; return s;
}
function dvRender() {
  var body = $('dv-list');
  body.textContent = '';
  if (!dvList.length) {
    var tr0 = document.createElement('tr'), td0 = document.createElement('td');
    td0.colSpan = 6; td0.textContent = 'No devices.'; tr0.appendChild(td0); body.appendChild(tr0);
  }
  dvList.forEach(function (d, i) {
    var tr = document.createElement('tr'), id = 'dv-r' + i + '-', cells = [], k;
    for (k = 0; k < 6; k++) { cells.push(document.createElement('td')); tr.appendChild(cells[k]); }
    var nm = document.createElement('input'), ip = document.createElement('input'), ac = dvSelect(id + 'access', d.access, 'Access of ' + d.mac);
    nm.id = id + 'name'; nm.maxLength = 16; nm.autocomplete = 'off'; nm.spellcheck = false; nm.value = d.name; nm.setAttribute('aria-label', 'Name of ' + d.mac);
    nm.addEventListener('input', function () { d.name = nm.value; });
    ip.id = id + 'ip'; ip.maxLength = 15; ip.autocomplete = 'off'; ip.spellcheck = false; ip.value = d.ip; ip.placeholder = 'none'; ip.setAttribute('aria-label', 'Fixed address of ' + d.mac);
    ip.addEventListener('input', function () { d.ip = ip.value; });
    ac.addEventListener('change', function () { d.access = ac.value; });
    cells[0].appendChild(nm);
    var mac = document.createElement('span'); mac.className = 'mono'; mac.textContent = d.mac; cells[1].appendChild(mac);
    cells[2].appendChild(ip); cells[3].appendChild(ac);
    cells[4].className = 'dv-nets'; dvNetBoxes(cells[4], d, id + 'net', d.name || d.mac);
    var rm = document.createElement('button');
    rm.type = 'button'; rm.id = id + 'rm'; rm.className = 'mini secondary'; rm.textContent = 'Remove';
    rm.addEventListener('click', function () { dvGone[d.mac] = 1; dvList.splice(i, 1); dvRender(); msg($('dv-msg'), 'Removed from the list: press Save to apply.'); });
    cells[5].className = 'right'; cells[5].appendChild(rm);
    body.appendChild(tr);
  });
}
function dvFill() {
  dvList = (state.devices || []).map(dvNorm);
  dvNew = {nets: []}; dvGone = {};
  dvNetBoxes($('dv-nets'), dvNew, 'dv-n', 'the new device');
  dvRender();
}
/* one device changed by the Status tab (as the firmware merges ACTION=client): in the saved list and in the one being edited */
function dvMerge(op, mac, name, ip) {
  mac = mac.toLowerCase();
  /* a device missing from the list being edited is added to it, unless it was removed there and not saved yet:
   * an action of the Status tab does not bring that one back (the saved list does get the change) */
  function one(list, create) {
    var i, d = null;
    for (i = 0; i < list.length; i++) if (list[i].mac === mac) { d = list[i]; break; }
    if (op === 'remove') { if (d) list.splice(i, 1); return; }
    if (!d && !create) return;
    if (!d) { d = {mac: mac, name: '', ip: '', access: 'default', nets: []}; list.push(d); }
    if (op === 'allow' || op === 'block' || op === 'default') d.access = op;
    if (op === 'name') d.name = name;
    if (op === 'fixip') d.ip = ip;
    if ((op === 'allow' || op === 'block') && name && !d.name) d.name = name;
    if (!d.name && !d.ip && d.access === 'default') list.splice(list.indexOf(d), 1);
  }
  state.devices = state.devices || [];
  one(state.devices, true); one(dvList, !dvGone[mac]);
  dvRender();
}
$('dv-add').addEventListener('click', function () {
  var out = $('dv-msg'), item = dvNorm({mac: $('dv-mac').value, name: $('dv-name').value, ip: $('dv-ip').value, access: $('dv-access').value, nets: dvNew.nets});
  var err = dvCheck(dvList.concat([item]));
  if (err && err.i === dvList.length) { msg(out, err.text, 'bad'); return reveal($('dv-' + err.f)); }
  dvList.push(item); delete dvGone[item.mac];
  $('dv-mac').value = ''; $('dv-name').value = ''; $('dv-ip').value = ''; $('dv-access').value = 'default';
  dvNew = {nets: []}; dvNetBoxes($('dv-nets'), dvNew, 'dv-n', 'the new device');
  dvRender(); msg(out, 'Added to the list: press Save to apply.');
});
$('dv-save').addEventListener('click', function () {
  var out = $('dv-msg'), list = dvList.map(dvNorm), body = new URLSearchParams(), err = dvCheck(list);
  if (err) {
    msg(out, err.text, 'bad');
    if (err.i < list.length) reveal($('dv-r' + err.i + '-' + (err.f === 'mac' ? 'name' : err.f)));
    return;
  }
  body.set('ACTION', 'devices');
  body.set('LIST', list.map(function (d) { return [d.mac, d.name, d.ip, d.access, d.nets.join(',')].join('|'); }).join(';'));
  return postOK('/system_apply.html', body).then(function () {
    dvList = list; dvGone = {}; state.devices = list.map(dvNorm); dvRender();
    msg(out, list.length ? 'Saved: ' + list.length + (list.length === 1 ? ' device' : ' devices') + '. A fixed address is given at the next request of the device (reconnect it to apply at once).' : 'Saved: no devices.', 'good');
  }).then(null, function (err2) { msg(out, err2.message || 'Could not save the devices.', 'bad'); });
});
/* who may connect, per active network (ACTION=wifiaccess) */
function aclRender() {
  var box = $('acl-nets'), on = state.allow_nets || [];
  box.textContent = '';
  (state.networks || []).forEach(function (x, i) {
    if (!x.enabled) return;
    var n = i + 1, div = document.createElement('div'), lab = document.createElement('label'), sel = document.createElement('select');
    lab.htmlFor = 'acl-net' + n; lab.textContent = 'Network ' + n + (x.ssid ? ' (' + x.ssid + ')' : '');
    sel.id = 'acl-net' + n;
    [['all', 'Everyone except the blocked devices'], ['allowed', 'Only the allowed devices']].forEach(function (o) {
      var opt = document.createElement('option'); opt.value = o[0]; opt.textContent = o[1]; sel.appendChild(opt);
    });
    sel.value = on.indexOf(n) >= 0 ? 'allowed' : 'all';
    div.appendChild(lab); div.appendChild(sel); box.appendChild(div);
  });
}
$('acl-save').addEventListener('click', function () {
  var out = $('acl-msg'), nets = [], body = new URLSearchParams();
  /* a network not shown (not active) keeps its saved choice */
  for (var n = 1; n <= NET_MAX; n++) {
    var sel = $('acl-net' + n);
    if (sel ? sel.value === 'allowed' : (state.allow_nets || []).indexOf(n) >= 0) nets.push(n);
  }
  if (nets.length && !(state.devices || []).some(function (d) { return d.access === 'allow'; })) { msg(out, 'Allow at least one device first: in Devices, or Allow in the client list.', 'bad'); return; }
  body.set('ACTION', 'wifiaccess'); body.set('ALLOW_NETS', nets.join(','));
  return postOK('/system_apply.html', body).then(function () {
    state.allow_nets = nets;
    msg(out, nets.length ? 'Saved. Applied at once: network ' + nets.join(', ') + ' refuses the devices not allowed.' : 'Saved. Every network is open to everyone except the blocked devices.', 'good');
  }).then(null, function (err) { msg(out, err.message || 'Could not save.', 'bad'); });
});
/* Client limits: one request sets the minimum signal (Wi-Fi radio pane) and the speed limits
 * (Client access pane) together; each pane saves its own part and sends the saved value of the
 * other, so nothing else changes */
function clientLimits(rssi, dn, up, out, done) {
  var body = new URLSearchParams();
  body.set('ACTION', 'clientlimits'); body.set('RSSI', String(rssi)); body.set('DOWN', String(dn)); body.set('UP', String(up));
  return postOK('/system_apply.html', body).then(function () {
    state.rssi_min = +rssi; state.rate_down = +dn; state.rate_up = +up;
    msg(out, done, 'good');
  }).then(null, function (err) { msg(out, err.message || 'Could not save.', 'bad'); });
}
$('rssi-save').addEventListener('click', function () {
  var v = $('cl-rssi').value;
  return clientLimits(v, +state.rate_down || 0, +state.rate_up || 0, $('rssi-msg'), +v ? 'Saved and applied: clients weaker than ' + v + ' dBm are refused.' : 'Saved and applied: no minimum signal.');
});
$('climits-save').addEventListener('click', function () {
  var out = $('climits-msg'), dn = $('cl-down').value.trim() || '0', up = $('cl-up').value.trim() || '0';
  if (!/^\d{1,3}$/.test(dn) || +dn > 200) { msg(out, 'Speed limits: whole numbers from 0 (none) to 200 Mbps.', 'bad'); return reveal($('cl-down')); }
  if (!/^\d{1,3}$/.test(up) || +up > 200) { msg(out, 'Speed limits: whole numbers from 0 (none) to 200 Mbps.', 'bad'); return reveal($('cl-up')); }
  return clientLimits(+state.rssi_min || 0, +dn, +up, out, 'Saved and applied.' + (+dn || +up ? ' Limit per client: ↓ ' + (+dn ? +dn + ' Mbps' : 'none') + ', ↑ ' + (+up ? +up + ' Mbps' : 'none') + '.' : ' No speed limit.'));
});
function clLoad() {
  if (restarting) return Promise.resolve();
  return fetch('/clients.html?t=' + Date.now(), {cache: 'no-store', signal: AbortSignal.timeout(4000)}).then(function (r) { return r.json(); }).then(function (d) {
    var t = Date.now(), list = d.clients || [], body = $('cl-list');
    /* Keep the table while the user is selecting text or has the focus in it; the sampling goes on */
    var target = tableInUse(body) ? document.createElement('tbody') : body;
    if (target === body) body.textContent = '';
    if (!list.length) {
      var tr0 = document.createElement('tr'); clCell(tr0, 'No Wi-Fi clients connected.').colSpan = 7; target.appendChild(tr0);
    }
    list.forEach(function (c) {
      var tr = document.createElement('tr'), old = clPrev && clPrev.c[c.mac], dt = clPrev ? (t - clPrev.t) / 1000 : 0;
      /* Network: badge with the network name, like the OpenWrt station list */
      var tdNet = clCell(tr, ''), badge = document.createElement('div'), nm = document.createElement('span'), nn = document.createElement('small');
      tdNet.className = 'c-net'; tdNet.setAttribute('data-label', 'Network');
      badge.className = 'netbadge';
      badge.innerHTML = '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M2.5 9a14 14 0 0 1 19 0M6 12.5a9 9 0 0 1 12 0M9.5 16a4 4 0 0 1 5 0" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round"/><circle cx="12" cy="19" r="1.6" fill="currentColor"/></svg>';
      nm.textContent = c.ssid || ('Network ' + c.network); nn.textContent = 'network ' + c.network;
      badge.appendChild(nm); badge.appendChild(nn); tdNet.appendChild(badge);
      /* Device: name, IP, MAC */
      var saved = dvSaved(c.mac), shown = saved.name || c.name;	/* the saved name first, the learned one as fallback */
      var tdDev = clCell(tr, shown || c.ip || 'Unknown device', (shown && c.ip ? c.ip + ' · ' : '') + c.mac);
      tdDev.className = 'c-dev'; tdDev.setAttribute('data-label', 'Device');
      /* Signal: box with bars, dBm and a word */
      var tdSig = clCell(tr, ''), box = document.createElement('div');
      clSignal(box, c.rssi); box.className = 'sigbox'; tdSig.appendChild(box);
      tdSig.className = 'c-sig'; tdSig.setAttribute('data-label', 'Signal');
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
      var actTd = clCell(tr, act, '↓ ' + devBytes(c.tx) + ' / ↑ ' + devBytes(c.rx));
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
      [['Disconnect', 'disconnect'], saved.access === 'allow' ? ['Default', 'default'] : ['Allow', 'allow'], saved.access === 'block' ? ['Unblock', 'default'] : ['Block', 'block'], ['Name', 'name'], ['Fix IP', 'fixip']].forEach(function (a) {
        var b = document.createElement('button'); b.type = 'button'; b.className = a[1] === 'block' ? 'mini danger' : 'mini secondary';
        b.textContent = a[0];
        b.addEventListener('click', function () { clAction(a[1], c.mac, shown || c.ip || c.mac, c, saved); });
        acts.appendChild(b);
      });
      target.appendChild(tr);
    });
    thSampleCl(list, t);
    clPrev = {t: t, c: {}};
    list.forEach(function (c) { clPrev.c[c.mac] = c; });
    $('h-clients').textContent = 'Wi-Fi clients (' + list.length + ')';
    msg($('cl-msg'), 'Name and IP come from traffic seen by this device: DHCP (when a client joins or renews), ARP and, for devices with a fixed address, the name they announce (mDNS or NetBIOS). They may be missing for a while.');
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
    refreshTimers.push(setInterval(function () { if (!document.hidden && currentTab === 'status') clLoad(); }, ms));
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
$('refresh-now').addEventListener('click', function () { devLoad(); setTimeout(clLoad, 700); setTimeout(refresh, 1400); });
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
}());
