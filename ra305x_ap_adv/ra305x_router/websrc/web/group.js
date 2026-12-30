/* Group of devices: the Group tab of the main page (init/group.c). Loaded by index.js the first
 * time the tab is shown, which then calls groupTab(ui) with its helpers and gets {tab}; tab() is
 * called at each tab change and once the settings are read. /group_state.html is read when the
 * tab is shown and every 10 s while it stays shown (every 2 s while the group key is being made
 * or the group searched for); the form is filled the first time only, so choices not saved yet
 * survive a tab change. POST /group_apply.html: ROLE, KEY, SET (controller), ACCEPT and
 * RESTART (member);
 * FORGET=1 with ROLE=off; SYNC=1; COMMAND and MAC (controller: Identify, Sync, Restart for a member).
 * The tab shows a summary line and one card per device; "Restart all" (controller) is run by this page.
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
var pending = null, readError = '';	/* the state request in flight; the read error on screen */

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

function memText(kb) { return kb >= 1024 ? (kb / 1024).toFixed(1) + ' MB' : kb + ' KB'; }
function uptime(s) {
  s = +s || 0;
  if (s >= 86400) return Math.floor(s / 86400) + ' d ' + Math.floor(s % 86400 / 3600) + ' h';
  if (s >= 3600) return Math.floor(s / 3600) + ' h ' + Math.floor(s % 3600 / 60) + ' min';
  return Math.floor(s / 60) + ' min';
}
function el(tag, cls, text) {
  var e = document.createElement(tag);
  if (cls) e.className = cls;
  if (text) e.textContent = text;
  return e;
}
/* only when it changes: live regions are not announced again at each reading */
function set(e, text) { if (e.textContent !== text) e.textContent = text; }
function who(p) { return p.name || p.mac; }
/* "link" (online, silent, offline) wins over "state": the other values of a device not heard are old */
function down(p) { return p.link === 'silent' || p.link === 'offline'; }
var STATES = {'in sync': ['In sync', 'good'], 'in sync (partial)': ['Partial', 'good'], controller: ['Online', 'good'], waiting: ['Syncing', 'warn'],
  'changed here': ['Changed locally', 'warn'], paused: ['Paused', 'warn'], error: ['Error', 'bad']};
function status(p) {
  if (p.link === 'offline') return ['Offline', 'bad'];
  if (p.link === 'silent') return ['Not responding', 'warn'];
  return STATES[p.state] || [p.state || (p.sync ? 'In sync' : 'Not in sync'), p.sync ? 'good' : 'warn'];
}
function heard(age) { return 'Last heard ' + (age < 120 ? age + ' s' : Math.floor(age / 60) + ' min') + ' ago.'; }
function validIP(ip) {
  var m = /^(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3})$/.exec(ip || '');
  return !!m && ip !== '0.0.0.0' && m.slice(1).every(function (n) { return +n <= 255; });
}
/* since the restart command: a new announcement with an uptime shorter than the command's age */
function restarted(p) { return p.uptime != null && p.uptime + p.age + 2 < p.cmd_age; }
/* the outcome of the last command given to a member: [text, class] */
function outcome(p) {
  var c = CMD_LABEL[p.cmd], age = +p.cmd_age || 0;
  if (!c) return ['', ''];
  if (p.cmd_state === 'expired') return [c + ': no answer, the device did not take the command.', 'bad'];
  if (p.cmd_state !== 'taken') return [c + ' sent, waiting for the device…', ''];
  if (p.cmd === 'identify') return age > 40 ? ['', ''] : ['Identify: the LEDs blink for 30 s.', 'good'];
  if (p.cmd === 'restart') {
    if (!restarted(p)) return age > 180 ? ['Restart: taken, but the device was not seen restarting.', 'bad'] : ['Restarting…', ''];
    if (age > 600) return ['', ''];
    if (!down(p) && /^in sync/.test(p.state)) return ['Restarted, in sync.', 'good'];
    return ['Restarted.', ''];
  }
  if (!down(p) && /^in sync/.test(p.state)) return age > 600 ? ['', ''] : ['Sync: done.', 'good'];
  return ['Sync taken by the device.', ''];
}

/* one card per device, kept from one reading to the next: an open "Details", the focused button and
 * the button a question came from stay as they are */
var cards = {}, order = '', running = false, stopAsked = false;
var release;	/* ends the "busy" state of Restart all */
function pair(dl, label) {
  var box = el('div'), dd = el('dd');
  box.appendChild(el('dt', '', label));
  box.appendChild(dd);
  dl.appendChild(box);
  return dd;
}
function newCard() {
  var c = {el: el('div'), name: el('h3'), role: el('span', 'grp-who'), badge: el('span'), seen: el('p', 'grp-seen'), acts: el('div', 'grp-acts'),
    result: el('p'), det: el('details', 'more'), note: el('small', '', 'Stays listed until this device restarts or needs the room for a new one.'), btns: {}};
  var head = el('div', 'grp-head'), dl = el('dl', 'grp-grid'), more = el('dl');
  c.el.setAttribute('role', 'group');
  head.appendChild(c.name); head.appendChild(c.role); head.appendChild(c.badge);
  c.uplink = pair(dl, 'Uplink'); c.clients = pair(dl, 'Clients'); c.fw = pair(dl, 'Firmware'); c.up = pair(dl, 'Uptime');
  c.open = el('a', 'mini-link', 'Open');
  c.open.target = '_blank'; c.open.rel = 'noopener';
  c.acts.appendChild(c.open);
  ['identify', 'sync', 'restart'].forEach(function (cmd) {
    var b = el('button', cmd === 'restart' ? 'mini danger' : 'mini secondary', CMD_LABEL[cmd]);
    b.type = 'button';
    b.addEventListener('click', function () { return command(c.peer, cmd, b); });
    c.btns[cmd] = b;
    c.acts.appendChild(b);
  });
  c.result.setAttribute('role', 'status');
  c.det.appendChild(el('summary', '', 'Details'));
  c.dd = {};
  [['ip', 'Address'], ['channel', 'Channel'], ['cpu', 'CPU'], ['mem', 'Free memory'], ['accept', 'Accepts']].forEach(function (f) {
    var dt = el('dt', '', f[1]), dd = el('dd');
    more.appendChild(dt); more.appendChild(dd);
    c.dd[f[0]] = dd; c.dd[f[0] + 'Label'] = dt;
  });
  c.det.appendChild(more);
  [head, c.seen, dl, c.acts, c.result, c.det, c.note].forEach(function (e) { c.el.appendChild(e); });
  return c;
}
function updateCard(c, p, self, controller) {
  var st = status(p), gone = down(p), member = p.role === 'member', up = p.uplink === 'wifi' ? 'Wi-Fi' : 'Cable';
  var other = !p.self && self && p.fw && self.fw && p.fw !== self.fw, commands = controller && member && !p.self && !gone, out = outcome(p);
  c.peer = p;
  c.el.className = 'grp-card' + (gone ? ' down' : '') + (p.link === 'offline' ? ' off' : '');
  c.el.setAttribute('aria-label', who(p));
  set(c.name, who(p));
  c.name.title = p.mac;
  set(c.role, (p.self ? 'this device · ' : '') + p.role);
  c.badge.className = 'fwr-badge ' + st[1];
  set(c.badge, st[0]);
  c.seen.hidden = !gone;
  set(c.seen, gone ? heard(p.age) + ' The values below are the last known ones.' : '');
  if (p.uplink === 'wifi' && p.rssi) up += ' ' + p.rssi + ' dBm';
  if (p.uplink === 'wifi' && p.rate) up += ', ' + p.rate + ' Mbps';
  set(c.uplink, up);
  set(c.clients, p.clients == null ? '–' : String(p.clients));
  set(c.fw, (p.fw || '–') + (other ? ', different' : ''));
  c.fw.className = other ? 'warn-text' : '';
  set(c.up, p.uptime == null ? '–' : uptime(p.uptime));
  c.open.hidden = !!p.self || p.link === 'offline' || !validIP(p.ip);
  if (!c.open.hidden) { c.open.href = 'http://' + p.ip + '/'; c.open.setAttribute('aria-label', 'Open the page of ' + who(p)); }
  ['identify', 'sync', 'restart'].forEach(function (cmd) {
    var b = c.btns[cmd];
    b.hidden = !commands;
    b.disabled = running || !!b.busy;
    b.setAttribute('aria-label', CMD_LABEL[cmd] + ' ' + who(p));
  });
  c.acts.hidden = c.open.hidden && !commands;
  if (!controller || p.self) out = ['', ''];
  c.result.className = 'msg' + (out[1] ? ' ' + out[1] : '');
  c.result.hidden = !out[0];
  set(c.result, out[0]);
  set(c.dd.ip, p.ip || '–');
  set(c.dd.channel, p.channel ? String(p.channel) : '–');
  set(c.dd.cpu, p.cpu == null ? '–' : p.cpu + '%');
  set(c.dd.mem, p.mem_kb == null ? '–' : memText(p.mem_kb));
  c.dd.accept.hidden = c.dd.acceptLabel.hidden = !member;
  set(c.dd.accept, member ? acceptText(p.accept) : '');
  c.note.hidden = p.link !== 'offline';
}
function peersOf(d) {
  var list = d.role === 'off' ? [] : d.peers || [];
  return list.filter(function (p) { return p.self; }).concat(list.filter(function (p) { return !p.self; }));
}
function others(d) { return d ? peersOf(d).filter(function (p) { return !p.self; }) : []; }
function renderCards(d) {
  var box = $('grp-peers'), list = peersOf(d), self = list[0] && list[0].self ? list[0] : null, kept = {}, keys = [], f;
  list.forEach(function (p) {
    kept[p.mac] = cards[p.mac] || newCard();
    updateCard(kept[p.mac], p, self, d.role === 'controller');
    keys.push(p.mac);
  });
  cards = kept;
  if (keys.join() !== order) {
    order = keys.join();
    f = document.activeElement;
    if (!(f && box.contains && box.contains(f))) f = null;
    box.textContent = '';
    keys.forEach(function (k) { box.appendChild(cards[k].el); });
    if (f && f.focus) f.focus();
  }
  box.hidden = !list.length;
  $('grp-none').hidden = others(d).length > 0;
  $('grp-none').textContent = d.role === 'off' ? 'Not in a group. Choose a role in Role and passphrase.' : 'No other device of the group heard yet.';
}

/* the line above the sections */
function summary(d) {
  var rest = others(d), all = rest.length + 1, n;
  if (d.role === 'off') return 'Not in a group.';
  if (!rest.length) return 'No other device of the group heard yet.';
  n = rest.filter(down).length;
  if (n) return n + ' of ' + all + ' devices not responding';
  function count(re) { return peersOf(d).filter(function (p) { return re.test(p.state); }).length; }
  if ((n = count(/^error$/))) return all + ' devices, ' + n + ' with a sync error';
  if ((n = count(/^(waiting|changed here|paused)$/))) return all + ' devices, ' + n + ' not in sync';
  return all + ' devices, all in sync' + (count(/partial/) ? ' (some partially)' : '');
}
function alerts(d) {
  var t = [];
  if (d.role !== 'off' && d.no_controller) t.push('Controller not heard. This device keeps its settings; changes and commands wait.');
  if ((d.role === 'member' && d.controllers > 1) || (d.role === 'controller' && d.controllers > 0)) t.push('Two controllers in this group.');
  return t.join(' ');
}

function command(p, cmd, b) {
  var name = who(p), out = $('grp-peers-msg');
  if (cmd !== 'restart') return send();
  return ui.ask({title: 'Restart ' + name + '?', text: 'Its clients lose the connection for about a minute.', action: 'Restart device', from: b}, send);
  function send() {
  b.busy = b.disabled = true;
  return sendCommand(p, cmd).then(function () {
    msg(out, CMD_LABEL[cmd] + ' sent to ' + name + ': it takes it within a few seconds.', 'good');
    return load(false);
  }).then(null, function (err) {
    msg(out, err.message || 'Could not send the command.', 'bad');
  }).then(function () { b.busy = b.disabled = false; });
  }
}
function sendCommand(p, cmd) {
  var body = new URLSearchParams();
  body.set('COMMAND', cmd);
  body.set('MAC', p.mac);
  return post('/group_apply.html', body).then(function (text) {
    if (text !== 'OK') throw new Error(text.replace(/^ERROR:\s*/, ''));
  });
}

/* Restart all (controller): one member at a time, the next only once the one before has restarted and
 * is in sync again; this device last. It stops at the first failure; Cancel acts between two devices. */
function readState() {
  return getState().then(function (d) {
    if (d.error) return null;
    fill(d, false);
    return d;
  }, function () { return null; });
}
function find(d, mac) { return peersOf(d).filter(function (p) { return p.mac === mac; })[0]; }
/* a member restart (of a card, or of another page) not over yet */
function restarting(d) {
  return others(d).some(function (p) {
    return p.role === 'member' && p.cmd === 'restart' && (p.cmd_state === 'waiting' || (p.cmd_state === 'taken' && !restarted(p) && p.cmd_age < 180));
  });
}
var BUSY = 'A restart is already in progress', SLEPT = 'slept';
/* resolves with '' when the member is back, else with what went wrong. was: its state before the
 * restart; one paused or changed there may never be in sync: back online is enough, unless in error.
 * slept: true when the page was suspended since the check before */
function waitBack(mac, was, slept) {
  var t0 = Date.now(), n = 0, seen = false, held = was === 'paused' || was === 'changed here';
  function step() {
    return ui.delay(3000).then(readState).then(function (d) {
      var p = d && find(d, mac);
      if (slept()) return SLEPT;
      if (d && !p) return 'is no longer listed';
      if (p) {
        if (p.cmd !== 'restart') return 'lost the restart command';
        if (p.cmd_state === 'expired') return 'did not take the command';
        if (restarted(p)) {
          seen = true;
          if (!down(p)) {
            if (/^in sync/.test(p.state) || (held && p.state !== 'error')) return '';
            if (/^(error|paused|changed here)$/.test(p.state)) return 'restarted but is not in sync (' + status(p)[0] + ')';
          }
        }
      }
      if (++n >= 60 || Date.now() - t0 >= 180000) return seen ? 'restarted but was not back in sync within 3 minutes' : 'did not come back within 3 minutes';
      return step();
    });
  }
  return step();
}
function allRunning(on) {
  running = on;
  $('grp-restart-cancel').hidden = !on;
  $('grp-restart-cancel').disabled = false;
  $('grp-restart-all').disabled = on;
  if (data) renderCards(data);
}
function restartSequence(members, skipped) {
  var out = $('grp-all-msg'), done = [], missed = [], i = 0, sent = false, downSince = 0, polls = 0, checked = Date.now();
  stopAsked = false;
  allRunning(true);
  function tail() {
    var no = skipped.concat(missed);
    return (done.length ? ' Restarted: ' + done.join(', ') + '.' : '') + (no.length ? ' Skipped, not responding: ' + no.join(', ') + '.' : '');
  }
  function end(text, cls) { allRunning(false); msg(out, text + tail(), cls); }
  /* more than 3 minutes between two checks: not a device that takes long, the page was suspended
   * (the checks are 3 s apart), and the confirmation is too old to go on */
  function slept() {
    var now = Date.now(), gap = now - checked > 180000;
    checked = now;
    return gap;
  }
  function suspended() { end('Restart all stopped: this page was suspended for more than 3 minutes. This device and the ones not yet restarted were left as they are.', 'bad'); }
  function again(text) {
    msg(out, text + ' Keep this page open.' + tail());
    return ui.delay(3000).then(next);
  }
  function next() {
    return readState().then(function (d) {
      var m = members[i], p, was;
      if (slept()) return suspended();
      if (stopAsked) return end('Restart all cancelled: the other devices were not restarted.');
      if (d && restarting(d)) {
        if (!sent) return end(BUSY + ': nothing was restarted.', 'bad');
        downSince = 0;
        return again(BUSY + ': waiting for it.');
      }
      if (!m) {
        if (missed.length) return end('Restart all stopped: ' + missed.join(', ') + ' did not answer, so this device was not restarted.', 'bad');
        return last();
      }
      /* one heard at the confirmation may hang below the one just restarted: up to 90 s for it */
      p = d && find(d, m.mac);
      if (!p || down(p)) {
        if (!downSince) { downSince = Date.now(); polls = 0; }
        if (++polls <= 30 && Date.now() - downSince < 90000) return again('Waiting for ' + who(m) + ', not responding.');
        missed.push(who(m));
        downSince = 0;
        i++;
        return next();
      }
      downSince = 0;
      sent = true;
      i++;
      msg(out, 'Restarting ' + who(m) + ' (' + i + ' of ' + members.length + ') and waiting for it. Keep this page open.' + tail());
      was = p.state;
      return sendCommand(m, 'restart').then(function () { return waitBack(m.mac, was, slept); }).then(function (why) {
        if (why === SLEPT) return suspended();
        if (why) return end('Restart all stopped: ' + who(m) + ' ' + why + '. This device and the ones after it were not restarted.', 'bad');
        done.push(who(m));
        return next();
      }, function (err) {
        end('Restart all stopped: ' + who(m) + ': ' + (err.message || 'could not send the command') + '.', 'bad');
      });
    });
  }
  function last() {
    var body = new URLSearchParams();
    body.set('ACTION', 'reboot');
    $('grp-restart-cancel').hidden = true;
    return ui.saveRestart(out, $('grp-restart-all'), '/system_apply.html', body, {text: (tail() + ' Restarting this device…').slice(1)})
      .then(function () { running = false; if (data) renderCards(data); });
  }
  var run = next();
  /* leaving the page stops the sequence: the browser asks until it ends or is cancelled */
  ui.busyWith(new Promise(function (resolve) {
    release = resolve;
    run.then(resolve, resolve);
  }));
  return run;
}
$('grp-restart-all').addEventListener('click', function () {
  var b = $('grp-restart-all'), out = $('grp-all-msg');
  if (running) return;
  return readState().then(function (d) {
    var members, online, skipped, self;
    if (!d || d.role !== 'controller') return msg(out, 'Could not read the group state: nothing was restarted.', 'bad');
    if (restarting(d)) return msg(out, BUSY + ': nothing was restarted.', 'bad');
    self = peersOf(d).filter(function (p) { return p.self; })[0];
    members = others(d).filter(function (p) { return p.role === 'member'; });
    /* Wi-Fi uplinks first: they may hang below another member */
    online = members.filter(function (p) { return !down(p) && p.uplink === 'wifi'; })
      .concat(members.filter(function (p) { return !down(p) && p.uplink !== 'wifi'; }));
    skipped = members.filter(down).map(who);
    return ui.ask({title: 'Restart all devices?', action: 'Restart all', from: b, risk: true,
      text: 'One at a time, each once the one before is back online (and in sync, unless paused or changed there), in this order: ' + online.map(who).concat('this device' + (self ? ' (' + who(self) + ')' : '')).join(', then ') + '.' +
        (skipped.length ? ' Skipped, not responding: ' + skipped.join(', ') + '.' : '') +
        ' Clients lose the connection for about a minute at each restart. If one of these stops responding, this device is not restarted. Keep this page open until the end: closing it stops the sequence.'},
      function () { return restartSequence(online, skipped); });
  });
});
$('grp-restart-cancel').addEventListener('click', function () {
  stopAsked = true;
  release();	/* no further device is sent the command: nothing to lose by leaving */
  $('grp-restart-cancel').disabled = true;
  msg($('grp-all-msg'), 'Cancelling: no further device is restarted after the one now restarting.');
});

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
  if (on && !fastTimer) fastTimer = setInterval(function () { if (!document.hidden && ui.visible()) poll(); }, 2000);
  if (!on && fastTimer) { clearInterval(fastTimer); fastTimer = null; }
}

function fill(d, form) {
  data = d;
  if (readError && $('grp-msg').textContent === readError) msg($('grp-msg'), '');
  readError = '';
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
  set($('grp-summary'), summary(d));
  var al = alerts(d), st = '';
  set($('grp-alert'), al);
  $('grp-alert').hidden = !al;
  if (d.role === 'controller') st += ' Shares ' + describe(d.set) + '.';
  if (d.role === 'member') {
    st += d.managed ? ' From the group: ' + describe(d.managed) + '.' : ' Nothing received yet.';
    if (d.accept && d.accept !== DEFAULT_ACCEPT) st += ' Accepts: ' + acceptText(d.accept) + '.';
    if (d.local) st += ' A setting received from the group was changed here: the controller’s value comes back within about a minute.';
  }
  if (d.role === 'member' && d.gap) {
    var gap = [];
    for (var k = 1; k <= 7; k++) if (d.gap & (1 << (k - 1))) gap.push(k);
    st += ' ' + nets(gap) + ': not switched on or off as on the controller, because the networks here are numbered without gaps.';
  }
  if (d.role !== 'off' && !/^(off|controller|in sync|waiting)?$/.test(d.state || '')) st += ' State: ' + d.state + '.' + (d.last ? ' Last: ' + d.last + '.' : '');
  st += joinText(d);
  set($('grp-state'), st.slice(1));
  $('grp-state').hidden = !st;
  fastPoll(d.role !== 'off' && (d.join === 'deriving' || d.join === 'searching'));
  $('grp-sync').hidden = d.role !== 'member';
  $('grp-restart-all').hidden = d.role !== 'controller' || !others(d).some(function (p) { return p.role === 'member'; });
  renderCards(d);
}
/* one state request at a time (the device's server is small): a caller that needs an answer newer
 * than the request in flight waits for it, then asks again */
function getState() {
  if (pending) return pending.then(getState, getState);
  pending = ui.getJSON('/group_state.html');
  pending.then(done, done);
  return pending;
}
function done() { pending = null; }
function load(form) {
  return getState().then(function (d) { if (d.error) throw new Error(d.error); fill(d, form); })
    .then(null, function (e) {
      readError = 'Could not read the group state' + (e && e.message ? ': ' + e.message : '.');
      msg($('grp-msg'), readError, 'bad');
    });
}
/* the timers: a request in flight stands for this one */
function poll() { if (!pending) load(false); }
function tab() {
  clearInterval(timer);
  timer = null;
  if (!ui.visible()) { fastPoll(false); return; }
  load(!data);
  timer = setInterval(function () { if (!document.hidden && ui.visible()) poll(); }, 10000);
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
    var more = data && data.role === 'controller' && others(data).length ? added(data.set, set) : '';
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
