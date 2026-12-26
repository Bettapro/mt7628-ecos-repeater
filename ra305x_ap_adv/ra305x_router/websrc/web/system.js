/* System tab: admin access, startup script, time and region, LEDs and buttons, Telnet, mDNS.
 * Loaded by index.js the first time the tab is shown. ES5 only. */
(function (glob) {
'use strict';
(glob.lvwrMods = glob.lvwrMods || {}).system = {api: 3, init: function (P) {
var $ = P.$, delay = P.delay, msg = P.msg, postOK = P.postOK, refresh = P.refresh;
var saveRestart = P.saveRestart, ask = P.ask;
var badField = P.badField, unbad = P.unbad, replyField = P.replyField;
var state = {};
P.watchState(function (s) { state = s; });
var adminForm = $('admin-form');
adminForm.addEventListener('submit', function (e) {
  e.preventDefault();
  var out = $('admin-msg');
  unbad(out);
  var user = $('admin-user').value, pw = $('admin-password').value, confirmPw = $('admin-confirm').value;
  if (!/^[\x21-\x39\x3b-\x7e]{1,31}$/.test(user)) return badField(out, $('admin-user'), 'User name: 1–31 printable ASCII characters, no spaces or colons.');
  if (pw && !/^[\x21-\x7e]{8,63}$/.test(pw)) return badField(out, $('admin-password'), 'Password: 8–63 printable ASCII characters, no spaces.');
  if (pw !== confirmPw) return badField(out, $('admin-confirm'), 'The new passwords do not match.');
  var body = new URLSearchParams();
  body.set('USER', user); body.set('PASSWORD', pw); body.set('CONFIRM', confirmPw); body.set('CURRENT', $('admin-current').value);
  if (!pw && state.admin_password_set) return ask({risk: true, title: 'Remove the admin password?', text: 'Anyone on the network will be able to change settings, and Telnet will be disabled.',
    action: 'Remove password', from: e.submitter || $('admin-password')}, function () { return adminSave(body, pw, out); });
  return adminSave(body, pw, out);
});
function adminSave(body, pw, out) {
  return postOK('/admin_apply.html', body).then(function () {
    ['admin-current', 'admin-password', 'admin-confirm'].forEach(function (id) { $(id).value = ''; });
    msg(out, pw ? 'Saved. Your browser will ask you to sign in with the new credentials.' : 'Saved. The admin password was removed.', 'good');
    return delay(1500).then(function () { refresh(); });
  }).then(null, function (err) { msg(out, err.message || 'Could not save the credentials.', 'bad'); });
}

/* API tokens (POST /token_apply.html). The value of a new token is only in the page, until Done,
 * the pane is closed or the token revoked. tokens: the names, unset until they are read */
var tokens, tokenMax = 3, tokenShown = '', tokenBusy = false;
function tokenCall(action, name) {
  var body = new URLSearchParams();
  body.set('ACTION', action);
  if (name !== undefined) body.set('NAME', name);
  return P.post('/token_apply.html', body).then(function (text) {
    var d;
    try { d = JSON.parse(text); } catch (e) { d = {error: text.replace(/^ERROR:\s*/, '')}; }
    if (d.error) throw new Error(d.error);
    return d;
  });
}
function tokenFailed(what, err) { msg($('token-msg'), what + ': ' + err.message, 'bad'); }
function tokenRender() {
  var list = $('token-list'), full = !!tokens && tokens.length >= tokenMax;
  list.textContent = '';
  if (tokens && !tokens.length) {
    var none = document.createElement('li'); none.textContent = 'No tokens.'; list.appendChild(none);
  }
  (tokens || []).forEach(function (name) {
    var li = document.createElement('li'), label = document.createElement('span'), b = document.createElement('button');
    label.textContent = name;
    b.type = 'button'; b.className = 'mini danger'; b.textContent = 'Revoke'; b.setAttribute('aria-label', 'Revoke ' + name);
    b.addEventListener('click', function () {
      ask({risk: true, title: 'Revoke the token “' + name + '”?', text: 'Programs that use it lose access at once. The other tokens keep working.',
        action: 'Revoke', from: b}, function () { return tokenRevoke(name); });
    });
    li.appendChild(label); li.appendChild(b); list.appendChild(li);
  });
  $('token-nopass').hidden = !!state.admin_password_set;
  $('token-form').hidden = !state.admin_password_set;
  $('token-create').disabled = full || tokenBusy;
  $('token-hint').textContent = full ? 'There are already ' + tokenMax + ' tokens: revoke one to create another.' :
    '1–20 letters, digits, spaces, “-”, “_” or “.”. Up to ' + tokenMax + ' tokens.';
}
function tokenLoad() {
  return tokenCall('status').then(function (d) {
    tokens = d.tokens || []; tokenMax = d.max || 3; tokenRender();
  }).then(null, function (err) { tokenFailed('Could not read the tokens', err); });
}
function tokenForget() { tokenShown = ''; $('token-value').textContent = ''; $('token-new').hidden = true; }
function tokenRevoke(name) {
  return tokenCall('revoke', name).then(function () {
    if (tokenShown === name) tokenForget();
    msg($('token-msg'), 'Token “' + name + '” revoked.', 'good');
  }).then(null, function (err) { tokenFailed('Could not revoke the token', err); }).then(tokenLoad).then(function () { $('token-name').focus(); });
}
$('token-form').addEventListener('submit', function (e) {
  e.preventDefault();
  var out = $('token-msg'), name = $('token-name').value.trim();
  unbad(out);
  if (tokenBusy || (tokens && tokens.length >= tokenMax)) return;
  if (!/^[A-Za-z0-9 _.-]{1,20}$/.test(name)) return badField(out, $('token-name'), 'Name: 1–20 letters, digits, spaces, “-”, “_” or “.”.');
  tokenBusy = true; $('token-create').disabled = true;
  tokenForget();
  return tokenCall('generate', name).then(function (d) {
    $('token-name').value = '';
    tokenShown = name; $('token-value').textContent = d.token; $('token-new').hidden = false;
    msg(out, 'Token “' + name + '” created.', 'good');
    $('token-copy').focus();
  }).then(null, function (err) { tokenFailed('Could not create the token', err); }).then(function () {
    tokenBusy = false;
    return tokenLoad();	/* also after an error: a lost answer may have created it */
  });
});
$('token-copy').addEventListener('click', function () {
  /* copyText, not the Clipboard API: the page is on plain HTTP */
  var ok = P.copyText($('token-value').textContent);
  msg($('token-msg'), ok ? 'Token copied.' : 'Could not copy: select the token and copy it by hand.', ok ? 'good' : 'bad');
  $('token-copy').focus();
});
$('token-done').addEventListener('click', function () { tokenForget(); $('token-name').focus(); });
var tokenPane = P.pane('h-token');
function tokenShow() { if (tokenPane.open) return tokenLoad(); }
tokenPane.addEventListener('toggle', function () { if (tokenPane.open) tokenLoad(); else tokenForget(); });
/* a value left on screen must not be there again when the user comes back */
P.on('tab', function (name) { if (name !== 'system') tokenForget(); });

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
  unbad(out);
  var lines = $('startup-script').value.replace(/\r/g, '').split('\n').map(function (v) { return v.trim(); });
  while (lines.length && !lines[lines.length - 1]) lines.pop();
  if (lines.length > BOOT_LINES) return badField(out, $('startup-script'), 'Up to ' + BOOT_LINES + ' lines.');
  for (var i = 0; i < lines.length; i++) {
    if (!/^[\x20-\x7e]{0,200}$/.test(lines[i])) return badField(out, $('startup-script'), 'Line ' + (i + 1) + ': printable ASCII, up to 200 characters.');
    if (/^reboot\b/.test(lines[i])) return badField(out, $('startup-script'), 'Line ' + (i + 1) + ': reboot is not allowed in the startup script.');
  }
  body.set('SCRIPT', lines.join('\n'));
  return postOK('/startup_apply.html', body).then(function () {
    msg(out, 'Saved. The script runs at the next boot.', 'good');
  }).then(null, function (err) { msg(out, err.message || 'Could not save the script.', 'bad'); });
});

/* copy without navigator.clipboard (only on https or localhost): hidden text box and execCommand */
$('telnet-save').addEventListener('click', function () {
  var out = $('telnet-msg'), body = new URLSearchParams();
  body.set('ACTION', 'telnet'); body.set('TELNET', $('telnet-mode').value);
  return postOK('/system_apply.html', body).then(function () {
    state.telnet_off = $('telnet-mode').value === 'off';
    msg(out, state.telnet_off ? 'Saved. Telnet is off.' : 'Saved. Telnet follows the admin password and WPA2 rules.', 'good');
  }).then(null, function (err) { msg(out, err.message || 'Could not save.', 'bad'); });
});
$('region-save').addEventListener('click', function () {
  var out = $('region-msg'), body = new URLSearchParams();
  body.set('ACTION', 'region'); body.set('COUNTRY', $('region').value);
  return ask({title: 'Save the Wi-Fi region?', text: 'The device restarts to apply it.', action: 'Save and restart', from: $('region-save')},
    function () { return saveRestart(out, $('region-save'), '/system_apply.html', body, {text: 'Saved. The device is restarting…'}); });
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
/* the same rule as the device (time_server.h) */
function timeServerOK(s) {
  if (!s) return true;
  if (s.length > 63 || !/^[A-Za-z0-9]([A-Za-z0-9-]*[A-Za-z0-9])?(\.[A-Za-z0-9]([A-Za-z0-9-]*[A-Za-z0-9])?)*$/.test(s)) return false;
  return /[A-Za-z-]/.test(s) || /^((25[0-5]|2[0-4]\d|1\d\d|[1-9]?\d)(\.|$)){4}$/.test(s) && s.split('.').length === 4;
}
$('tz-save').addEventListener('click', function () {
  var out = $('mdns-msg'), tz = $('tz-offset').value, body = new URLSearchParams();
  var ntp = $('time-server').value.trim();
  unbad(out);
  if (!/^(EU:(0|60|120)|-?\d{1,3})$/.test(tz)) return badField(out, $('tz-offset'), 'Choose a time zone.');
  if (!timeServerOK(ntp)) return badField(out, $('time-server'), 'Time server: a host name or an IPv4 address, or empty.');
  body.set('ACTION', 'time'); body.set('TZ', tz); body.set('NTP', ntp);
  return postOK('/system_apply.html', body).then(function () {
    msg(out, 'Saved.', 'good');
  }).then(null, function (err) { msg(out, err.message || 'Could not save the time settings.', 'bad'); });
});
$('mdns-save').addEventListener('click', function () {
  var out = $('mdns-msg'), name = $('device-name').value.trim(), body = new URLSearchParams();
  unbad(out);
  if (!/^[A-Za-z0-9]([A-Za-z0-9-]{0,61}[A-Za-z0-9])?$/.test(name)) return badField(out, $('device-name'), 'Name: 1-63 letters, digits or “-” (not at the ends).');
  body.set('ACTION', 'name'); body.set('NAME', name);
  /* opened by the old .local name: after the restart the device answers only as the new one */
  var host = (location.hostname || '').toLowerCase(), moved = /\.local$/.test(host) && host !== name.toLowerCase() + '.local';
  return saveRestart(out, $('mdns-save'), '/system_apply.html', body, {text: 'Saved. The device restarts and answers as ' + name + '.local.',
    moved: moved ? 'Open http://' + name + '.local/ in about a minute.' : '',
    failed: function (text) {
      var el = replyField(text, {NAME: 'device-name'});
      if (el) badField(out, el, text);
    }});
});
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
  unbad(out);
  var v = mode === 'night' ? from + '-' + to : mode, body = new URLSearchParams(), used = {}, n, pin;
  if (mode === 'night' && (!hhmm.test(from) || !hhmm.test(to))) return badField(out, $(hhmm.test(from) ? 'led-to' : 'led-from'), 'Times: HH:MM, for example 22:00 and 07:00.');
  if (mode === 'night' && from === to) return badField(out, $('led-to'), 'Choose two different times.');
  for (n = 1; n <= ledCount; n++) {
    pin = $('led' + n + '-pin').value;
    if (pin === '') return badField(out, $('led' + n + '-pin'), 'LED ' + n + ': choose a GPIO pin, or remove the LED.');
    if (used[pin]) return badField(out, $('led' + n + '-pin'), 'LED ' + n + ': GPIO' + pin + ' is already used by LED ' + used[pin] + '.');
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
  unbad(out);
  (state.leds || []).forEach(function (l, i) { if (l && l.pin != null) ledPins[l.pin] = i + 1; });
  for (n = 1; n <= btnCount; n++) {
    pin = $('btn' + n + '-pin').value;
    if (pin === '') return badField(out, $('btn' + n + '-pin'), 'Button ' + n + ': choose a GPIO pin, or remove the button.');
    if (used[pin]) return badField(out, $('btn' + n + '-pin'), 'Button ' + n + ': GPIO' + pin + ' is already used by button ' + used[pin] + '.');
    if (ledPins[pin]) return badField(out, $('btn' + n + '-pin'), 'Button ' + n + ': GPIO' + pin + ' is used by LED ' + ledPins[pin] + '.');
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

function fillSystem() {
  $('admin-user').value = state.admin_user || 'admin';
  $('device-name').value = state.device_name || '';
  tzSelect(state.tz_setting || String(state.tz_offset != null ? state.tz_offset : 0));
  $('time-server').value = state.ntp_server || '';
  $('telnet-mode').value = state.telnet_off ? 'off' : 'on';
  ledFill();
  btnFill();
  if (['IT','DE','FR','ES','GB','BR','CN','US','CA','JP'].indexOf(state.country_code) >= 0) $('region').value = state.country_code;
  $('tz-hint').textContent = 'Used by network schedules.' + (state.time ? ' Device time now: ' + state.time + '.' : ' The device does not know the time yet (needs Internet).');
  fillStartup();
  tokenRender();
}
return {fill: fillSystem, show: tokenShow};
}};
}(typeof globalThis !== 'undefined' ? globalThis : window));
