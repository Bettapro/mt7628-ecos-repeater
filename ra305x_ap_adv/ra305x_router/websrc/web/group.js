/* Group of devices: the Group tab of the main page (init/group.c). Loaded by index.js the first
 * time the tab is shown, which then calls groupTab(ui) with its helpers and gets {tab}; tab() is
 * called at each tab change and once the settings are read. /group_state.html is read when the
 * tab is shown and every 10 s while it stays shown (every 2 s while the group key is being made
 * or the group searched for); the form is filled the first time only, so choices not saved yet
 * survive a tab change. POST /group_apply.html: ROLE, KEY, SET (controller), ACCEPT and
 * RESTART (member);
 * FORGET=1 with ROLE=off; SYNC=1; COMMAND and MAC (controller: Identify, Sync, Restart for a member).
 * ES5 only: the page's helpers (post, getJSON, delay) return promises, used with then(). */
(function (glob) {
'use strict';
glob.groupTab = function (ui) {
var $ = ui.$, msg = ui.msg, badField = ui.badField, unbad = ui.unbad, post = ui.post, parse = ui.parse, nets = ui.nets, describe = ui.describe;
var CATS = ui.cats, NAMES = ui.names, saveRestart = ui.saveRestart;
var FULL = 'wifi:1,2,3,4,5,6,7;clients;fw;time;admin;maint';
/* what a member accepts with no choice saved (empty ACCEPT): admin and maint are opted in */
var DEFAULT_ACCEPT = 'wifi:1,2,3,4,5,6,7;clients;fw;time';
var CMD_LABEL = {identify: 'Identify', sync: 'Sync', restart: 'Restart'};
/* the group passphrase: 12-63 printable ASCII characters (the device checks the same) */
var KEY_OK = /^[\x20-\x7e]{12,63}$/;
var timer = null, fastTimer = null, data = null, shareNets = [], acceptNets = [];

function netBoxes(box, prefix, list) {
  for (var n = 1; n <= 7; n++) {
    var l = document.createElement('label'), c = document.createElement('input');
    l.className = 'check'; c.type = 'checkbox'; c.id = prefix + n;
    l.appendChild(c); l.appendChild(document.createTextNode(' ' + n)); $(box).appendChild(l); list.push(c);
  }
}
netBoxes('grp-nets', 'grp-n', shareNets);
netBoxes('grp-a-nets', 'grp-an', acceptNets);
/* the boxes of one fieldset (prefix grp-c- shared, grp-a- accepted) as SET / ACCEPT text */
function boxText(prefix, list) {
  var n, chosen = [], parts = [];
  for (n = 1; n <= 7; n++) if (list[n - 1].checked) chosen.push(n);
  if ($(prefix + 'wifi').checked && chosen.length) parts.push('wifi:' + chosen.join(','));
  CATS.forEach(function (c) { if ($(prefix + c).checked) parts.push(c); });
  return parts.length ? parts.join(';') : 'none';
}
function boxFill(prefix, list, s) {
  var g = parse(s);
  $(prefix + 'wifi').checked = g.wifi.length > 0;
  for (var n = 1; n <= 7; n++) list[n - 1].checked = g.wifi.indexOf(n) >= 0;
  CATS.forEach(function (c) { $(prefix + c).checked = g[c]; });
}
/* what a new text names that the old one did not */
function added(before, after) {
  var a = parse(before), b = parse(after), out = [];
  var more = b.wifi.filter(function (n) { return a.wifi.indexOf(n) < 0; });
  if (more.length) out.push(nets(more));
  CATS.forEach(function (c) { if (b[c] && !a[c]) out.push(NAMES[c]); });
  return out.join(', ');
}
function acceptText(s) {
  return s === FULL ? 'everything' : !s || s === DEFAULT_ACCEPT ? 'everything but admin and maintenance'
    : s === 'none' ? 'nothing (paused)' : describe(s);
}

/* the panes follow the role chosen in the menu, before it is saved */
function showRole() {
  var role = $('grp-role').value, member = data && data.role === 'member', n;
  $('grp-cfg').hidden = role === 'off';
  $('grp-share').hidden = role !== 'controller';
  $('grp-accept').hidden = role !== 'member';
  $('grp-share-actions').hidden = role === 'off';
  $('grp-restart-cfg').hidden = role !== 'member';
  $('grp-restart-noat').hidden = $('grp-restart-when').value !== '1' || !!ui.state().reboot_at;
  $('grp-sync').hidden = role !== 'member' || !member;
  /* role off (here and on the device) and a stored passphrase: it can be forgotten */
  var forgettable = role === 'off' && !!(data && data.role === 'off' && data.key);
  $('grp-forget').hidden = !forgettable;
  $('grp-forget-info').hidden = !forgettable;
  for (n = 1; n <= 7; n++) {
    shareNets[n - 1].disabled = !$('grp-c-wifi').checked;
    acceptNets[n - 1].disabled = !$('grp-a-wifi').checked;
  }
  $('grp-share-info').textContent = role === 'controller' ? 'The members copy what is ticked here (each only the part it accepts), and nothing else. A setting you untick stays on the members as their own.'
    : role === 'member' ? (member && data.managed ? 'This device is a member: it applies ' + describe(data.managed) + ' from the controller.' : 'This device is a member: nothing received yet.') + ' What is shared is chosen on the controller; below, what this device accepts of it.'
    : 'Only the controller of a group chooses what is shared, and each member what it accepts. Choose the role in Role and passphrase.';
}
$('grp-role').addEventListener('change', function () {
  showRole();
  /* a new controller chooses next what it shares */
  var d = ui.pane('h-grp-share');
  if ($('grp-role').value === 'controller' && d) d.open = true;
});
$('grp-c-wifi').addEventListener('change', showRole);
$('grp-a-wifi').addEventListener('change', showRole);

/* passphrase: shown or hidden, generated (and then shown), copied; short or hard to retype: a warning */
function keyShow(on) {
  $('grp-key').type = on ? 'text' : 'password';
  $('grp-key-show').textContent = on ? 'Hide' : 'Show';
  $('grp-key-show').setAttribute('aria-pressed', String(on));
}
$('grp-key-show').addEventListener('click', function () { keyShow($('grp-key').type === 'password'); });
/* 20 characters from 56 letters and digits (no 0/o/O, 1/l/I): about 116 bits, easy to retype */
var GRP_KEY_CHARS = 'abcdefghijkmnpqrstuvwxyzABCDEFGHJKLMNPQRSTUVWXYZ23456789';
function grpKeyGenerate(rand) {
  var out = '', b = new Uint8Array(1);
  while (out.length < 20) {
    rand(b);
    if (b[0] < 224) out += GRP_KEY_CHARS.charAt(b[0] % 56);	/* 224 = 4 * 56: no bias */
  }
  return out;
}
function keyWarning(v) {
  var w = [];
  if (!v) return '';
  if (v.length < 12) w.push('short: 12 characters or more are required (Generate makes 20)');
  if (v.split('').some(function (c) { return GRP_KEY_CHARS.indexOf(c) < 0; })) w.push('it has characters easy to mistype on the other devices (spaces, symbols, 0 O o, 1 l I)');
  return w.length ? 'Passphrase ' + w.join('; ') + '.' : '';
}
function keyWarn() {
  var t = keyWarning($('grp-key').value);
  $('grp-key-warn').textContent = t;
  $('grp-key-warn').hidden = !t;
}
$('grp-key').addEventListener('input', keyWarn);
$('grp-key-gen').addEventListener('click', function () {
  var c = window.crypto || window.msCrypto;
  if (!c || !c.getRandomValues) return msg($('grp-msg'), 'This browser has no secure random generator: make a passphrase up.', 'bad');
  if ($('grp-key').errOut) unbad($('grp-key').errOut);
  $('grp-key').value = grpKeyGenerate(function (b) { c.getRandomValues(b); });
  keyShow(true);
  keyWarn();
  msg($('grp-msg'), 'Passphrase generated: copy or note it, type it on the other devices of the group, then Save.');
});
$('grp-key-copy').addEventListener('click', function () {
  var v = $('grp-key').value, out = $('grp-msg'), done;
  if (!v) return msg(out, 'Nothing to copy: type or generate a passphrase (a saved one cannot be shown again).', 'bad');
  try {
    if (navigator.clipboard && navigator.clipboard.writeText) done = navigator.clipboard.writeText(v);
    else if (!ui.copyText(v)) throw new Error('copy');	/* plain http: no clipboard API */
  } catch (e) { return msg(out, 'Copy failed: press Show and copy it manually.', 'bad'); }
  return Promise.resolve(done).then(function () { msg(out, 'Passphrase copied.', 'good'); },
    function () { msg(out, 'Copy failed: press Show and copy it manually.', 'bad'); });
});

function cell(tr, text, sub) {
  var td = document.createElement('td'), s;
  td.textContent = text;
  if (sub) { s = document.createElement('span'); s.className = 'sub'; s.textContent = sub; td.appendChild(s); }
  tr.appendChild(td);
  return td;
}
function memText(kb) { return kb >= 1024 ? (kb / 1024).toFixed(1) + ' MB' : kb + ' KB'; }
function uptime(s) {
  s = +s || 0;
  if (s >= 86400) return Math.floor(s / 86400) + ' d ' + Math.floor(s % 86400 / 3600) + ' h';
  if (s >= 3600) return Math.floor(s / 3600) + ' h ' + Math.floor(s % 3600 / 60) + ' min';
  return Math.floor(s / 60) + ' min';
}
var BADGE = {'in sync': 'good', 'in sync (partial)': 'good', controller: '', error: 'bad'};
function peerRow(p, controller) {
  var tr = document.createElement('tr'), badge = document.createElement('span'), state = p.state || (p.sync ? 'in sync' : 'not in sync');
  var member = p.role === 'member', up = p.uplink === 'wifi' ? 'Wi-Fi' : 'cable', acts, open, td;
  if (p.uplink === 'wifi' && p.rssi) up += ' ' + p.rssi + ' dBm';
  if (p.uplink === 'wifi' && p.rate) up += ' · ' + p.rate + ' Mbps';
  if (p.channel) up += ' · ch ' + p.channel;
  cell(tr, p.name || p.mac, p.role).title = p.mac;
  cell(tr, p.ip);
  cell(tr, up);
  cell(tr, p.clients == null ? '–' : String(p.clients));
  cell(tr, p.cpu == null ? '–' : p.cpu + '%' + (p.mem_kb == null ? '' : ' · ' + memText(p.mem_kb) + ' free'));
  cell(tr, p.fw, p.uptime == null ? '' : 'up ' + uptime(p.uptime));
  cell(tr, member ? acceptText(p.accept) : '–');
  badge.className = 'fwr-badge' + (BADGE[state] != null ? (BADGE[state] ? ' ' + BADGE[state] : '') : ' warn');
  badge.textContent = state;
  cell(tr, '').appendChild(badge);
  if (p.pending) tr.lastChild.appendChild(document.createTextNode(' ' + CMD_LABEL[p.pending] + ' waiting'));
  if (p.age > 35) tr.lastChild.appendChild(document.createTextNode(' not heard for ' + p.age + ' s'));
  /* small buttons side by side in one row, as in the Wi-Fi clients table; Restart in red like Block */
  td = cell(tr, '');
  td.className = 'right c-btn';
  acts = document.createElement('div');
  acts.className = 'grp-acts';
  td.appendChild(acts);
  open = document.createElement('a');
  open.href = 'http://' + p.ip + '/'; open.target = '_blank'; open.rel = 'noopener'; open.textContent = 'Open';
  open.className = 'mini-link';
  acts.appendChild(open);
  if (controller && member) ['identify', 'sync', 'restart'].forEach(function (c) {
    var b = document.createElement('button');
    b.type = 'button'; b.className = c === 'restart' ? 'mini danger' : 'mini secondary'; b.textContent = CMD_LABEL[c];
    b.addEventListener('click', function () { return command(p, c, b); });
    acts.appendChild(b);
  });
  return tr;
}
function command(p, cmd, b) {
  var who = p.name || p.mac, out = $('grp-peers-msg'), body = new URLSearchParams();
  body.set('COMMAND', cmd);
  body.set('MAC', p.mac);
  if (cmd !== 'restart') return send();
  return ui.ask({title: 'Restart ' + who + '?', text: 'Its clients lose the connection for about a minute.', action: 'Restart device', from: b}, send);
  function send() {
  b.disabled = true;
  return post('/group_apply.html', body).then(function (text) {
    if (text !== 'OK') throw new Error(text.replace(/^ERROR:\s*/, ''));
    msg(out, CMD_LABEL[cmd] + ' sent to ' + who + ': it takes it within a few seconds.', 'good');
  }).then(null, function (err) {
    msg(out, err.message || 'Could not send the command.', 'bad');
  }).then(function () { b.disabled = false; });
  }
}

/* what the device says of the key and the search for the group (state.join), and of devices
 * of the old protocol or of another group on the LAN */
function joinText(d) {
  var t = '';
  if (d.join === 'deriving') t = ' Making the group key from the passphrase (about a second)…';
  else if (d.join === 'searching') t = ' Searching for the group this passphrase opens (up to a minute): the controller must be on and on the same network.' + (d.heard ? ' Groups heard so far: ' + d.heard + '.' : '');
  else if (d.join === 'nomatch') t = ' No group heard matches this passphrase (groups heard: ' + (d.heard || 0) + '): check it against the one on the controller.';
  else if (d.join === 'nogroup') t = ' No group heard: check that the controller is on and on the same network, then save again.';
  else if (d.role !== 'off' && !d.key) t = ' No valid group key: enter the group passphrase and save (a key saved by an older firmware is no longer valid).';
  if (d.old_protocol) t += ' A device with the old group protocol (LVG2) is on the LAN: update every device of the group together.';
  if (d.role !== 'off' && d.other_group) t += ' Another group (other passphrase or salt) is heard on the LAN.';
  return t;
}
/* 2 s while the key is made or the group searched for, else the 10 s of tab() */
function fastPoll(on) {
  if (on && !fastTimer) fastTimer = setInterval(function () { if (!document.hidden && ui.visible()) load(false); }, 2000);
  if (!on && fastTimer) { clearInterval(fastTimer); fastTimer = null; }
}

function fill(d, form) {
  data = d;
  if (form) {
    $('grp-role').value = d.role;
    $('grp-restart-when').value = String(d.restart_when || 0);
    boxFill('grp-c-', shareNets, d.set);
    boxFill('grp-a-', acceptNets, d.accept || DEFAULT_ACCEPT);
    $('grp-key').value = '';
    keyShow(false);
    keyWarn();
    $('grp-key').placeholder = d.key ? 'saved (unchanged)' : 'required';
  }
  showRole();
  $('grp-pending').hidden = !d.restart_pending;
  var st = d.role === 'off' ? 'Not in a group.' : 'State: ' + d.state + '.';
  if (d.role === 'controller') st += ' Generation ' + d.gen + '; shares ' + describe(d.set) + '.';
  if (d.role === 'member') {
    st += d.managed ? ' Generation ' + d.gen + ' applied; from the group: ' + describe(d.managed) + '.' : ' Nothing received yet.';
    if (d.accept && d.accept !== DEFAULT_ACCEPT) st += ' Accepts: ' + acceptText(d.accept) + '.';
    if (d.local) st += ' A setting received from the group was changed here: the controller’s value comes back within about a minute.';
  }
  if (d.role === 'member' && d.gap) {
    var gap = [];
    for (var k = 1; k <= 7; k++) if (d.gap & (1 << (k - 1))) gap.push(k);
    st += ' ' + nets(gap) + ': not switched on or off as on the controller, because the networks here are numbered without gaps.';
  }
  if (d.last) st += ' Last: ' + d.last + '.';
  st += joinText(d);
  $('grp-state').textContent = st;
  fastPoll(d.role !== 'off' && (d.join === 'deriving' || d.join === 'searching'));
  var tb = $('grp-peers'), peers = d.role === 'off' ? [] : d.peers || [], held = ui.asking(tb);
  if (!held) tb.textContent = '';
  $('grp-table').hidden = !peers.length;
  $('grp-none').hidden = peers.length > 0;
  $('grp-none').textContent = d.role === 'off' ? 'Not in a group.' : 'No other device of the group heard yet.';
  if (!held) peers.forEach(function (p) { tb.appendChild(peerRow(p, d.role === 'controller')); });
}
function load(form) {
  return ui.getJSON('/group_state.html').then(function (d) { if (d.error) throw new Error(d.error); fill(d, form); })
    .then(null, function (e) { msg($('grp-msg'), 'Could not read the group state' + (e && e.message ? ': ' + e.message : '.'), 'bad'); });
}
function tab() {
  clearInterval(timer);
  timer = null;
  if (!ui.visible()) { fastPoll(false); return; }
  load(!data);
  timer = setInterval(function () { if (!document.hidden && ui.visible()) load(false); }, 10000);
}

/* both Save buttons send the whole choice: role, passphrase if typed, and SET on a controller
 * or ACCEPT on a member */
function save(b, out) {
  var body = new URLSearchParams(), role = $('grp-role').value, key = $('grp-key').value, set = '', accept = null, s = ui.state(), question = null;
  unbad(out);
  if (role !== 'off' && !s.admin_password_set) return msg(out, 'Set an admin password first (System > Access): the group carries the Wi-Fi passwords.', 'bad');
  if (role !== 'off' && key && !KEY_OK.test(key)) return badField(out, $('grp-key'), 'Passphrase: 12–63 printable ASCII characters.');
  if (role !== 'off' && !key && !(data && data.key)) return badField(out, $('grp-key'), 'Enter the group passphrase in Role and passphrase (make one up, the same on every device of the group).');
  body.set('ROLE', role);
  if (key && role !== 'off') body.set('KEY', key);
  if (role === 'controller') {
    set = boxText('grp-c-', shareNets);
    if ($('grp-c-wifi').checked && set.indexOf('wifi:') < 0) return badField(out, $('grp-c-wifi'), 'Choose at least one Wi-Fi network, or untick Wi-Fi networks.');
    var more = data && data.role === 'controller' && (data.peers || []).length ? added(data.set, set) : '';
    if (more) question = {title: 'Replace settings on the members?', text: 'The members will replace their ' + more + ' with this device’s (each member only if it accepts them).'};
    body.set('SET', set);
  }
  if (role === 'member') {
    accept = boxText('grp-a-', acceptNets);
    if ($('grp-a-wifi').checked && accept.indexOf('wifi:') < 0) return badField(out, $('grp-a-wifi'), 'Choose at least one Wi-Fi network to accept, or untick Wi-Fi networks.');
    if (accept === DEFAULT_ACCEPT) accept = '';
    var newly = data && data.role === 'member' && data.managed ? added(data.accept || DEFAULT_ACCEPT, accept || DEFAULT_ACCEPT) : '';
    if (newly) question = {title: 'Replace settings on this device?', text: 'This device will replace its ' + newly + ' with the controller’s, if the controller shares them.'};
    body.set('ACCEPT', accept);
    body.set('RESTART', $('grp-restart-when').value);
  }
  if (!question) return send();
  question.action = 'Save and replace'; question.risk = true; question.from = b;
  return ui.ask(question, send);
  function send() {
  b.disabled = true;
  return post('/group_apply.html', body, 15000).then(function (text) {
    if (text !== 'OK') throw new Error(text.replace(/^ERROR:\s*/, ''));
    s.group_role = role;
    if (role !== 'member') s.group_managed = '';
    ui.banners();
    /* a typed passphrase: the key is made, or the group searched for, after the answer */
    msg(out, role === 'off' ? 'Saved: not in a group. Settings received from a group stay as this device’s own.'
      : role === 'controller' ? (key ? 'Saved. The group key is being made from the passphrase; the members copy: ' : 'Saved. The members copy: ') + describe(set) + '.'
      : accept === 'none' ? 'Saved. The group is paused on this device: nothing is applied until something is ticked again.'
      : key ? 'Saved. This device searches for the group this passphrase opens (up to a minute), then fetches the controller’s settings.'
      : 'Saved. This device fetches the controller’s settings within a few seconds.', 'good');
    return ui.delay(1500).then(function () { return load(true); });
  }).then(null, function (err) {
    msg(out, err.message || 'Could not save.', 'bad');
  }).then(function () { b.disabled = false; });
  }
}
$('grp-save').addEventListener('click', function () { return save($('grp-save'), $('grp-msg')); });
$('grp-share-save').addEventListener('click', function () { return save($('grp-share-save'), $('grp-share-msg')); });
/* role off with a saved passphrase: removes the key (and its salt) and the shared settings */
$('grp-forget').addEventListener('click', function () {
  var b = $('grp-forget'), out = $('grp-msg'), body = new URLSearchParams();
  body.set('ROLE', 'off');
  body.set('FORGET', '1');
  return ui.ask({title: 'Forget the group?', text: 'The group passphrase and the shared settings stored on this device are removed.', action: 'Forget', from: b, risk: true}, function () {
  b.disabled = true;
  return post('/group_apply.html', body, 15000).then(function (text) {
    if (text !== 'OK') throw new Error(text.replace(/^ERROR:\s*/, ''));
    msg(out, 'Saved: the passphrase and the shared settings are forgotten.', 'good');
    return ui.delay(1500).then(function () { return load(true); });
  }).then(null, function (err) {
    msg(out, err.message || 'Could not save.', 'bad');
  }).then(function () { b.disabled = false; });
  });
});
$('grp-restart-when').addEventListener('change', showRole);
$('grp-restart-now').addEventListener('click', function () {
  var body = new URLSearchParams();
  body.set('ACTION', 'reboot');
  return ui.ask({title: 'Restart the device now?', text: 'It is unreachable for about a minute.', action: 'Restart', from: $('grp-restart-now')},
    function () { return saveRestart($('grp-restart-msg'), $('grp-restart-now'), '/system_apply.html', body, {text: 'Restarting…'}); });
});
/* Enter in the passphrase saves, as the button does */
$('grp-form').addEventListener('submit', function (e) { e.preventDefault(); return save($('grp-save'), $('grp-msg')); });
$('grp-sync').addEventListener('click', function () {
  var b = $('grp-sync'), out = $('grp-sync-msg'), body = new URLSearchParams();
  body.set('SYNC', '1');
  b.disabled = true;
  return post('/group_apply.html', body).then(function (text) {
    if (text !== 'OK') throw new Error(text.replace(/^ERROR:\s*/, ''));
    msg(out, 'Fetching the controller’s settings…');
    return ui.delay(3000).then(function () { return load(false); }).then(function () { msg(out, ''); });
  }).then(null, function (err) {
    msg(out, err.message || 'Could not start the sync.', 'bad');
  }).then(function () { b.disabled = false; });
});

return {tab: tab};
};
}(this));
