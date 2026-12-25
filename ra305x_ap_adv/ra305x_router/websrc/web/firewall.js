/* Traffic rules: a pane of the Network tab of the main page (include/fw_rules.h), like OpenWrt
 * "Firewall - Traffic Rules". Loaded by index.js on the first opening of the pane, which
 * then calls firewallTab(ui) with its helpers ($, msg, post); the global fetch is the one of
 * index.js (X-Requested-With, sign-in banner on 401). GET /fw_rules.html gives the rules
 * and their status; every change POSTs the whole list to /fw_apply.html (RULES, one rule
 * per line). */
(function () {
'use strict';
var glob = typeof globalThis !== 'undefined' ? globalThis : window;
glob.firewallTab = function (ui) {
var $ = ui.$, msg = ui.msg, post = ui.post, badField = ui.badField, unbad = ui.unbad;
var FIELDS = ['on', 'name', 'proto', 'src', 'src_ip', 'src_port', 'dest', 'dest_ip', 'dest_port', 'action', 'time', 'days'];
var PROTO = {any: 'Any traffic', tcp: 'TCP', udp: 'UDP', tcpudp: 'TCP/UDP', icmp: 'ICMP'};
var DAYS = ['Mon', 'Tue', 'Wed', 'Thu', 'Fri', 'Sat', 'Sun'];
var BADGE = {applied: 'good', 'outside schedule': 'warn', 'time unknown': 'warn', 'destination unknown': 'warn', 'same bridge': 'bad', 'source not NAT': 'bad', invalid: 'bad'};
var data = {max: 24, networks: [], rules: []}, rules = [], editing = -1, busy = false, loaded = false;
var editButtons = [];	/* the Edit button of each rule, as listed */

function mk(tag, cls, text, id) {
  var e = document.createElement(tag);
  if (cls) e.className = cls;
  if (text) e.textContent = text;
  if (id) e.id = id;
  return e;
}
function max() { return +data.max || 24; }
function net(n) {
  var id = +String(n).slice(3);
  return (data.networks || []).filter(function (x) { return +x.id === id; })[0];
}
function netName(n) {
  var x = net(n);
  return 'network ' + String(n).slice(3) + (x && x.ssid ? ' (' + x.ssid + ')' : '');
}
function natNet(n) { var x = net(n); return !!x && +x.nat === 1; }
/* bridged into the LAN in a router mode: a rule source (what passes the device), not a destination */
function bridgedNet(n) { var x = net(n); return !!x && +x.bridged === 1; }
function hasPorts(p) { return p === 'tcp' || p === 'udp' || p === 'tcpudp'; }

/* "12345" -> "Mon–Fri", "135" -> "Mon, Wed, Fri", "67" -> "Sat, Sun" */
function daysText(d) {
  var out = [], i = 0, s = String(d || '').split('').map(Number);
  while (i < s.length) {
    var j = i;
    while (j + 1 < s.length && s[j + 1] === s[j] + 1) j++;
    if (j - i >= 2) out.push(DAYS[s[i] - 1] + '–' + DAYS[s[j] - 1]);
    else for (var k = i; k <= j; k++) out.push(DAYS[s[k] - 1]);
    i = j + 1;
  }
  return out.join(', ');
}
function summary(r) {
  var src = r.src === '*' ? 'any network' : netName(r.src);
  if (r.src_ip) src = r.src_ip + ' in ' + src;
  if (r.src_port) src += ' port ' + r.src_port;
  var dest = {any: r.dest_ip || 'anywhere', device: 'this device', wan: 'the network on the Internet side', wg: 'the WireGuard network'}[r.dest] || netName(r.dest);
  if (r.dest_port) dest += ' port ' + r.dest_port;
  var when = [r.days ? daysText(r.days) : (r.time ? 'every day' : ''), (r.time || '').replace('-', '–')].filter(Boolean).join(' ');
  return (PROTO[r.proto] || r.proto) + ' from ' + src + ' to ' + dest + ' → ' + r.action + (when ? ', ' + when : '');
}
function line(r) {
  return FIELDS.map(function (f) { return f === 'on' ? (+r.on ? '1' : '0') : String(r[f] == null ? '' : r[f]); }).join(';');
}
function ipOK(v) {
  var m = /^(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3})(?:\/(\d{1,2}))?$/.exec(v);
  return !!m && m.slice(1, 5).every(function (o) { return +o <= 255; }) && (m[5] === undefined || +m[5] <= 32);
}
function portOK(v) {
  var m = /^(\d{1,5})(?:-(\d{1,5}))?$/.exec(v);
  if (!m) return false;
  var lo = +m[1], hi = m[2] === undefined ? lo : +m[2];
  return lo >= 1 && hi <= 65535 && lo <= hi;
}

/* Checks a rule as fw_rules.h does; was = the rule before editing (its source and destination
 * may stay even if no longer available: the device keeps such a rule, not applied). */
function check(r, was) {
  was = was || {};
  if (!/^[\x20-\x7e]{1,32}$/.test(r.name) || r.name.indexOf(';') >= 0) return 'Name: 1–32 printable ASCII characters, without “;”.';
  if (!PROTO[r.proto]) return 'Choose a protocol.';
  if (r.src !== '*' && !(/^net[1-7]$/.test(r.src) && (natNet(r.src) || bridgedNet(r.src) || r.src === was.src))) return 'Source: choose a network this device filters (access point and repeater modes filter none).';
  if (r.src_ip && !ipOK(r.src_ip)) return 'Source address: a.b.c.d or a.b.c.d/n.';
  var d = r.dest, dOK = d === 'any' || d === 'device' || d === was.dest ||
    (/^net[1-7]$/.test(d) && natNet(d)) || (d === 'wan' && +data.wan === 1) || (d === 'wg' && +data.wg === 1);
  if (!dOK) return 'Destination: not available on this device.';
  if (r.dest_ip && d !== 'any') return 'Destination address: only with destination “Any”.';
  if (bridgedNet(r.src) && /^net[1-7]$/.test(d) && (!natNet(d) || d === 'net1')) return 'Destination: traffic from a bridged network to the LAN or another bridged network stays inside the bridge and is not filtered.';
  if (r.dest_ip && !ipOK(r.dest_ip)) return 'Destination address: a.b.c.d or a.b.c.d/n.';
  if ((r.src_port || r.dest_port) && !hasPorts(r.proto)) return 'Ports: only with TCP, UDP or TCP+UDP.';
  if (r.src_port && !portOK(r.src_port)) return 'Source port: p or p-q, 1–65535, p not above q.';
  if (r.dest_port && !portOK(r.dest_port)) return 'Destination port: p or p-q, 1–65535, p not above q.';
  if (['accept', 'reject', 'drop'].indexOf(r.action) < 0) return 'Choose an action.';
  if (d === 'device' && r.action !== 'accept') return 'Reject or drop towards this device is not possible with a rule: untick “This device” under “May reach” for that network (Network tab, Wi-Fi networks).';
  if (r.time) {
    var t = /^([01]\d|2[0-3]):([0-5]\d)-([01]\d|2[0-3]):([0-5]\d)$/.exec(r.time);
    if (!t) return 'Time: from and to as HH:MM, or both empty.';
    if (t[1] + t[2] === t[3] + t[4]) return 'Time: from and to must differ.';
  }
  if (r.days && !/^1?2?3?4?5?6?7?$/.test(r.days)) return 'Days: invalid.';
  return '';
}

/* the field a message of check() is about, from the words before its colon */
var ERR_FIELD = {'Name': 'name', 'Source': 'src', 'Source address': 'src-ip', 'Source port': 'src-port', 'Destination': 'dest',
  'Destination address': 'dest-ip', 'Destination port': 'dest-port', 'Ports': 'proto', 'Days': 'day1'};
function errField(err) {
  var k = err.split(':')[0];
  if (k === 'Time') return $('fwr-from').value ? 'fwr-to' : 'fwr-from';
  if (/^Reject or drop/.test(err)) return 'fwr-action';
  return ERR_FIELD[k] ? 'fwr-' + ERR_FIELD[k] : '';
}

function render() {
  var list = $('fwr-list');
  list.textContent = '';
  editButtons = [];
  $('fwr-count').textContent = loaded ? rules.length + ' of ' + max() : '';
  $('fwr-add').disabled = busy || !loaded || rules.length >= max();
  if (!rules.length) list.appendChild(mk('p', 'fwr-empty', loaded ? 'No rules: all traffic follows the networks\' “May reach” settings.' : 'Loading…'));
  rules.forEach(function (r, i) {
    var p = 'fwr-r' + i + '-', row = mk('div', 'fwr-rule' + (+r.on ? '' : ' off'), '', 'fwr-r' + i);
    row.appendChild(mk('span', 'fwr-num', '#' + (i + 1)));
    var main = row.appendChild(mk('div', 'fwr-main'));
    main.appendChild(mk('span', 'fwr-name', r.name, p + 'name'));
    if (r.status) main.appendChild(mk('span', 'fwr-badge ' + (BADGE[r.status] || ''), r.status.charAt(0).toUpperCase() + r.status.slice(1), p + 'badge'));
    main.appendChild(mk('div', 'fwr-sum', summary(r), p + 'sum'));
    var ctl = row.appendChild(mk('div', 'fwr-ctl'));
    var sw = ctl.appendChild(mk('input', 'fwr-switch', '', p + 'on'));
    sw.type = 'checkbox'; sw.checked = !!+r.on; sw.disabled = busy;
    sw.setAttribute('aria-label', 'Rule ' + (i + 1) + ' enabled');
    sw.addEventListener('change', function () {
      var next = rules.map(function (x) { return Object.assign({}, x); });
      next[i].on = sw.checked ? 1 : 0;
      return apply(next, $('fwr-msg'), 'Rule “' + r.name + '” ' + (sw.checked ? 'enabled.' : 'disabled.'));
    });
    [['up', 'Up', i - 1], ['down', 'Down', i + 1]].forEach(function (m) {
      var b = ctl.appendChild(mk('button', 'mini secondary', m[1], p + m[0]));
      b.type = 'button'; b.disabled = busy || m[2] < 0 || m[2] >= rules.length;
      b.addEventListener('click', function () {
        var next = rules.slice(), t = next[i];
        next[i] = next[m[2]]; next[m[2]] = t;
        return apply(next, $('fwr-msg'), 'Rule “' + r.name + '” moved.');
      });
    });
    var e = ctl.appendChild(mk('button', 'mini secondary', 'Edit', p + 'edit'));
    e.type = 'button'; e.disabled = busy;
    e.setAttribute('aria-controls', 'fwr-edit');
    editButtons.push(e);
    e.addEventListener('click', function () { if (!$('fwr-edit').hidden && editing === i) closeEdit(); else openEdit(i); });
    var del = ctl.appendChild(mk('button', 'mini danger', 'Delete', p + 'del'));
    del.type = 'button'; del.disabled = busy;
    del.addEventListener('click', function () {
      var next = rules.filter(function (x, k) { return k !== i; });
      return ui.ask({title: 'Delete rule “' + r.name + '”?', text: 'It stops applying as soon as it is deleted.', action: 'Delete rule', from: del, risk: true},
        function () { return apply(next, $('fwr-msg'), 'Rule “' + r.name + '” deleted.'); });
    });
    list.appendChild(row);
  });
  lit();
  var c = $('fwr-clock');
  if (!loaded) c.textContent = '';
  else if (+data.time_known) c.textContent = 'Device time: ' + (DAYS[(+data.weekday || 1) - 1] || '') + ' ' + (data.time || '') + '.';
  else c.textContent = 'The device clock is not set yet (it is set from the Internet): rules with a time or days restriction wait until it is.';
}

function option(sel, value, text, disabled) {
  var o = mk('option', '', text);
  o.value = value; o.disabled = !!disabled;
  sel.appendChild(o);
}
function fillSelects(r) {
  var src = $('fwr-src'), dest = $('fwr-dest'), bridged = [], off = [];
  src.textContent = ''; dest.textContent = '';
  option(src, '*', 'Any network');
  option(dest, 'any', 'Any');
  option(dest, 'device', 'This device');
  (data.networks || []).forEach(function (x) {
    var n = 'net' + x.id, label = 'Network ' + x.id + (x.ssid ? ' (' + x.ssid + ')' : '');
    if (+x.nat) { option(src, n, label); option(dest, n, label); }
    else if (+x.bridged) { bridged.push(x.id); option(src, n, label + ' – bridged'); }
    else { off.push(x.id); option(src, n, label + ' – bridged: not filtered', true); }
  });
  /* a stored rule may name a network that is no longer active or no longer NAT */
  if (/^net/.test(r.src) && !net(r.src)) option(src, r.src, 'Network ' + r.src.slice(3) + ' (not active)', true);
  if (/^net/.test(r.dest) && !natNet(r.dest)) option(dest, r.dest, 'Network ' + r.dest.slice(3) + ' (not a NAT network)', true);
  option(dest, 'wan', 'Network on the Internet side' + (+data.wan ? '' : ' (address unknown)'), !+data.wan);
  option(dest, 'wg', 'WireGuard network' + (+data.wg ? '' : ' (not configured)'), !+data.wg);
  var note = [];
  if (bridged.length) note.push('Bridged: network ' + bridged.join(', ') + '. Rules apply to what their clients send through this device (to it, the Internet, WireGuard, a routed network), not to traffic inside the bridge (to the LAN or another bridged network), as on OpenWrt.');
  if (off.length) note.push('Not filtered: network ' + off.join(', ') + '. In access point and repeater modes everything is bridged and does not pass this device\'s IP filter.');
  $('fwr-src-note').hidden = !note.length;
  $('fwr-src-note').textContent = note.join(' ');
}
function syncForm() {
  var ports = hasPorts($('fwr-proto').value), any = $('fwr-dest').value === 'any';
  $('fwr-src-port-box').hidden = !ports; $('fwr-src-port').disabled = !ports;
  $('fwr-dest-port-box').hidden = !ports; $('fwr-dest-port').disabled = !ports;
  $('fwr-port-hint').hidden = !ports;
  $('fwr-dest-ip-box').hidden = !any; $('fwr-dest-ip').disabled = !any;
}
function openEdit(i) {
  editing = i;
  var r = i >= 0 ? rules[i] : {on: 1, name: '', proto: 'tcpudp', src: '*', dest: 'any', action: 'reject', time: '', days: ''};
  fillSelects(r);
  $('h-fwr-edit').textContent = i >= 0 ? 'Edit rule ' + (i + 1) : 'New rule';
  ['name', 'proto', 'src', 'src_ip', 'src_port', 'dest', 'dest_ip', 'dest_port', 'action'].forEach(function (f) {
    $('fwr-' + f.replace('_', '-')).value = r[f] || '';
  });
  var t = (r.time || '').split('-');
  $('fwr-from').value = t[0] || ''; $('fwr-to').value = t[1] || '';
  for (var d = 1; d <= 7; d++) $('fwr-day' + d).checked = String(r.days || '').indexOf(String(d)) >= 0;
  syncForm();
  msg($('fwr-edit-msg'), '');
  $('fwr-edit').hidden = false;
  lit();
  if ($('fwr-edit').scrollIntoView) $('fwr-edit').scrollIntoView({behavior: 'smooth'});
  $('fwr-name').focus();
}
function closeEdit() { editing = -1; $('fwr-edit').hidden = true; lit(); }
/* the button the editor was opened with is lit while it is open */
function lit() {
  var open = !$('fwr-edit').hidden;
  $('fwr-add').setAttribute('aria-expanded', open && editing < 0 ? 'true' : 'false');
  editButtons.forEach(function (b, i) { b.setAttribute('aria-expanded', open && editing === i ? 'true' : 'false'); });
}
function fromForm() {
  var ports = hasPorts($('fwr-proto').value), any = $('fwr-dest').value === 'any', from = $('fwr-from').value, to = $('fwr-to').value, days = '';
  for (var d = 1; d <= 7; d++) if ($('fwr-day' + d).checked) days += d;
  return {
    on: editing >= 0 ? rules[editing].on : 1, name: $('fwr-name').value.trim(), proto: $('fwr-proto').value,
    src: $('fwr-src').value, src_ip: $('fwr-src-ip').value.trim(), src_port: ports ? $('fwr-src-port').value.trim() : '',
    dest: $('fwr-dest').value, dest_ip: any ? $('fwr-dest-ip').value.trim() : '', dest_port: ports ? $('fwr-dest-port').value.trim() : '',
    action: $('fwr-action').value, time: from || to ? from.slice(0, 5) + '-' + to.slice(0, 5) : '', days: days
  };
}

/* Sends the whole list; on success reads the rules back (status of each). */
function apply(next, out, done) {
  if (busy) return Promise.resolve(false);
  busy = true; render();
  var body = new URLSearchParams(), ok = false;
  body.set('RULES', next.map(line).join('\n'));
  msg(out, 'Saving…');
  return post('/fw_apply.html', body, 10000).then(function (text) {
    if (text === 'OK') { ok = true; follow(next); rules = next; msg(out, done, 'good'); }
    else msg(out, /^ERROR/.test(text) ? text : 'ERROR: ' + (text || 'no answer'), 'bad');
  }).then(null, function (e) { msg(out, 'Not saved: ' + e.message, 'bad'); }).then(function () {
    busy = false; render();
    return ok ? load() : null;
  }).then(function () { return ok; });
}
/* the editor stays on its rule when the list moves it or a rule before it is deleted */
function follow(next) {
  if (editing < 0) return;
  var at = next.indexOf(rules[editing]);
  if (at >= 0) editing = at;
  else if (next.length !== rules.length) return closeEdit();	/* that rule is gone */
  $('h-fwr-edit').textContent = 'Edit rule ' + (editing + 1);
}
function load() {
  if (busy) return Promise.resolve();
  return fetch('/fw_rules.html?_=' + Date.now(), {signal: AbortSignal.timeout(8000)}).then(function (r) { return r.json(); }).then(function (d) {
    if (busy) return;
    data = d; rules = (d.rules || []).slice(); loaded = true;
    render();
  }).then(null, function (e) { msg($('fwr-msg'), 'Could not read the rules: ' + e.message, 'bad'); });
}

$('fwr-add').addEventListener('click', function () {
  if (!$('fwr-edit').hidden && editing < 0) return closeEdit();
  if (rules.length >= max()) return msg($('fwr-msg'), 'At most ' + max() + ' rules.', 'bad');
  openEdit(-1);
});
$('fwr-cancel').addEventListener('click', closeEdit);
$('fwr-form').addEventListener('change', syncForm);
/* a button, not a form submit: index.js holds back form submits until the settings arrive */
$('fwr-save').addEventListener('click', function () {
  var r = fromForm(), out = $('fwr-edit-msg'), was = editing >= 0 ? rules[editing] : null;
  var err = !$('fwr-from').value !== !$('fwr-to').value ? 'Time: fill in both from and to, or neither.' : check(r, was);
  unbad(out);
  if (err) {
    var id = errField(err);
    return id ? badField(out, $(id), err) : msg(out, err, 'bad');
  }
  var next = rules.slice();
  if (editing >= 0) next[editing] = r;
  else if (next.length >= max()) return msg(out, 'At most ' + max() + ' rules.', 'bad');
  else next.push(r);
  return apply(next, out, 'Rule “' + r.name + '” saved.').then(function (ok) {
    if (ok) { closeEdit(); msg($('fwr-msg'), 'Rule “' + r.name + '” saved.', 'good'); }
  });
});
render();
return {
  show: load,
  /* periodic refresh: not while a rule is being edited or a question about one is open */
  refresh: function () { if (editing < 0 && $('fwr-edit').hidden && !ui.asking($('fwr-list'))) return load(); }
};
};
}());
