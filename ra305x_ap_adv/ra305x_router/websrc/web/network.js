/* Network tab: uplink, Wi-Fi networks, radio, address, devices and client access, port forwarding, routes.
 * Loaded by index.js the first time the tab is shown. ES5 only. */
(function (glob) {
'use strict';
(glob.lvwrMods = glob.lvwrMods || {}).network = {api: 3, init: function (P) {
var $ = P.$, IPV4 = P.IPV4, asciiKey = P.asciiKey, dvNameOK = P.dvNameOK, dvNetOf = P.dvNetOf, dvOne = P.dvOne;
var fin = P.fin, getJSON = P.getJSON, listEmpty = P.listEmpty, listItem = P.listItem, modeText = P.modeText;
var msg = P.msg, netError = P.netError, pane = P.pane, postOK = P.postOK, renderStatus = P.renderStatus;
var ask = P.ask;
var saveRestart = P.saveRestart, securityName = P.securityName, ssidOK = P.ssidOK;
var badField = P.badField, unbad = P.unbad, replyField = P.replyField;
var state = {};
P.watchState(function (s) { state = s; });
var setupForm = $('setup-form');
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

function currentUplink() { var r = setupForm.querySelector('input[name=UPLINK]:checked'); return r ? r.value : 'cable'; }
function isRepeater() { return currentUplink() === 'wifi'; } /* has a Wi-Fi uplink */
var RSSI_STEPS = [-60, -65, -70, -75, -80, -85, -90]; /* minimum client signal menu, dBm */
var NET_MAX = 7; /* 8 beacons on the radio, one kept for a Wi-Fi uplink */
/* shown under the Internet choice of a network sent through a tunnel that cannot carry it (netNoTunnel) */
var WG_CUT = 'WireGuard is off or has no address (VPN tab): this network has no Internet until it is set up.';
/* shown when the saved settings send network 1 through WireGuard while it is the main LAN */
var WG_LAN = 'The saved settings send network 1 through WireGuard, but the main LAN cannot use the tunnel: its traffic goes to the Internet directly. Save the networks to clear this.';
/* shown when the saved settings cut network 1 off while it is the main LAN */
var LAN_LIMIT = 'The saved settings limit what network 1 may reach, but the main LAN cannot be limited: its clients have Internet access and reach this device. Save the networks to clear this.';
var net1Aside = ''; /* "No Internet" or "Through WireGuard" of network 1, set aside while it is the main LAN */
var REACH = [['device', 'This device (settings page)']].concat([1, 2, 3, 4, 5, 6, 7].map(function (n) { return ['net' + n, 'Network ' + n]; }), [['lan', 'Local network on the Internet side'], ['wg', 'WireGuard']]);
(function () {
  var list = $('net-list');
  for (var n = 1; n <= NET_MAX; n++) {
    var whole = document.createElement('div'), hdr = document.createElement('div');
    var hd = document.createElement('button'), hn = document.createElement('span'), hs = document.createElement('span'), tog = document.createElement('input');
    var body = document.createElement(n === 1 ? 'fieldset' : 'div'), fs = body, top = body, bottom = body;
    whole.id = 'net' + n + '-box'; whole.className = 'net-box'; hdr.className = 'net-hd';
    /* the header row is a button that opens and closes the box (name, then a summary when closed, chevron at the
     * right); the on/off switch sits in the row, outside the button, so it does not toggle the box */
    hd.type = 'button'; hd.id = 'net' + n + '-head'; hd.className = 'net-head';
    hd.setAttribute('aria-expanded', 'true'); hd.setAttribute('aria-controls', 'net' + n + '-body');
    hn.textContent = 'Network ' + n; hn.className = 'net-name'; hs.id = 'net' + n + '-sum'; hs.className = 'net-sum'; hs.hidden = true;
    hd.appendChild(hn); hd.appendChild(hs); hdr.appendChild(hd);
    /* beside the head button, not inside it: usable with the box closed, and outside every group lock because
     * showing the code of a shared network changes nothing; its message stays outside the body too */
    var qb = document.createElement('button'), qm = document.createElement('small');
    qb.type = 'button'; qb.id = 'net' + n + '-qr'; qb.className = 'mini secondary net-qr'; qb.textContent = 'QR code';
    qb.setAttribute('aria-label', 'QR code of network ' + n); qb.setAttribute('aria-haspopup', 'dialog');
    qm.id = 'net' + n + '-qr-msg'; qm.className = 'warn-text net-qr-msg'; qm.setAttribute('role', 'status');
    (function (n) { qb.addEventListener('click', function () { return netQr(n); }); })(n);
    hdr.appendChild(qb);
    tog.type = 'checkbox'; tog.id = 'net' + n + '-on'; tog.className = 'fwr-switch net-tog'; tog.checked = true;
    tog.setAttribute('aria-label', 'Network ' + n + ' switched on');
    hdr.appendChild(tog); whole.appendChild(hdr); whole.appendChild(qm);
    body.id = 'net' + n + '-body'; body.className = 'net-body'; whole.appendChild(body);
    (function (n, tog) {
      hd.addEventListener('click', function () { netShow(n, $('net' + n + '-body').hidden); });
      tog.addEventListener('change', function () { return netSwitch(n, tog); });
    })(n, tog);
    function add(el) { fs.appendChild(el); return el; }
    /* networks 2-7 are locked on a group member as two blocks around the address range, which stays this device's */
    function lockBox(name) {
      var el = document.createElement('fieldset'); el.id = 'net' + n + '-lock-' + name; el.className = 'lock'; return el;
    }
    if (n > 1) { top = fs = add(lockBox('top')); bottom = lockBox('bottom'); }
    /* network 1 shares only some of its fields with a group (grpLockNets): each of them gets a lock of its own,
     * the address settings stay outside; the other networks are locked as whole blocks */
    function shared(name, tag) {
      var el = document.createElement(n === 1 ? 'fieldset' : tag);
      if (n === 1) { el.id = 'net1-lock-' + name; el.className = 'lock'; }
      return el;
    }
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
      var gl = shared('guest', 'span'); gl.appendChild(gb); row.appendChild(gl);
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
      var c = document.createElement('input'); c.type = 'checkbox'; c.id = id; l.appendChild(c); l.appendChild(document.createTextNode(' ' + label)); add(l); return c;
    }
    /* Type: two radio buttons side by side; the group answers .value ('bridge' or 'nat') like a select */
    function typeButtons(n) {
      var id = 'net' + n + '-type', title = document.createElement('div'), box = document.createElement('div'), hint = document.createElement('small');
      title.className = 'fl'; title.id = id + '-label'; title.textContent = 'Type'; add(title);
      box.id = id; box.className = 'seg'; box.setAttribute('role', 'radiogroup'); box.setAttribute('aria-labelledby', title.id); box.setAttribute('aria-describedby', id + '-hint');
      var radios = [['bridge', 'Bridge'], ['nat', 'Separate network (NAT)']].map(function (o) {
        var l = document.createElement('label'), r = document.createElement('input'), t = document.createElement('span');
        r.type = 'radio'; r.name = id; r.id = id + '-' + o[0]; r.value = o[0]; r.checked = o[0] === 'nat';
        t.textContent = o[1]; l.appendChild(r); l.appendChild(t); box.appendChild(l);
        return r;
      });
      Object.defineProperty(box, 'value', {
        get: function () { return radios[0].checked ? 'bridge' : 'nat'; },
        set: function (v) { radios[0].checked = v === 'bridge'; radios[1].checked = v !== 'bridge'; }
      });
      add(box);
      hint.id = id + '-hint'; hint.textContent = 'Bridge: same network as the Internet side. NAT: own address range and DHCP.'; add(hint);
    }
    /* two columns on wide screens (SSID | Security, Password | Type); the order of the fields stays the same */
    var g1 = document.createElement('div'), g1a = shared('ssid', 'div'), g1b = shared('security', 'div');
    var g2 = document.createElement('div'), g2a = shared('password', 'div'), g2b = document.createElement('div');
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
    pb.type = 'button'; pb.id = 'net' + n + '-pw-show'; pb.className = 'secondary eye'; pb.textContent = 'Show'; pb.setAttribute('aria-label', 'Show password of network ' + n);
    var sv = document.createElement('small'); sv.id = 'net' + n + '-pw-saved'; sv.className = 'pw-saved'; sv.setAttribute('role', 'status'); sv.hidden = true;
    (function (n) {
      pb.addEventListener('click', function () { return pwEye(n); });
      /* what is typed replaces the saved one on screen */
      pi.addEventListener('input', function () { pwHideSaved(n); });
    })(n);
    pr.appendChild(pi); pr.appendChild(pb); add(pr); add(sv);
    fs = g2b;
    typeButtons(n);
    fs = top;
    var nat = document.createElement('div'); nat.id = 'net' + n + '-nat'; nat.className = 'net-nat'; add(nat);
    var keep = fs; fs = nat;
    input('net' + n + '-address', 'Address/prefix', {maxLength: 18, spellcheck: false, autocomplete: 'off', placeholder: n === 1 ? '192.168.11.1/24' : '10.0.' + n + '.1/24'});
    if (n === 1) check('net1-dhcp', 'Hand out addresses (DHCP)');
    var inetSel = select('net' + n + '-inet', 'Internet', [['none', 'No Internet'], ['wan', 'Direct'], ['wg', 'Through WireGuard']]);
    var noWg = document.createElement('small'); noWg.id = 'net' + n + '-wg-warn'; noWg.className = 'warn-text'; noWg.textContent = WG_CUT; noWg.hidden = true; add(noWg);
    /* a choice made by hand replaces the one set aside (net1Aside) */
    if (n === 1) inetSel.addEventListener('change', function () { net1Aside = ''; });
    var p = document.createElement('p'); p.className = 'hint'; p.id = 'net' + n + '-reach-hint'; p.textContent = 'Clients of this network may also reach:'; add(p);
    var box = document.createElement('div'); box.className = 'checks'; box.id = 'net' + n + '-reach'; add(box);
    REACH.forEach(function (rr) {
      if (rr[0] === 'net' + n) return;
      var l = document.createElement('label'), t = document.createElement('span'); l.className = 'check'; l.id = 'net' + n + '-reach-lab-' + rr[0];
      var c = document.createElement('input'); c.type = 'checkbox'; c.id = 'net' + n + '-reach-' + rr[0];
      t.id = 'net' + n + '-reach-txt-' + rr[0]; t.textContent = rr[1];
      l.appendChild(c); l.appendChild(document.createTextNode(' ')); l.appendChild(t); box.appendChild(l);
    });
    var dnsBox = document.createElement('div'); dnsBox.id = 'net' + n + '-dns-box'; add(dnsBox);
    fs = dnsBox;
    var dn = input('net' + n + '-dns', 'DNS server (optional)', {maxLength: 33, pattern: '\\s*(\\d{1,3}\\.){3}\\d{1,3}(\\s*,\\s*(\\d{1,3}\\.){3}\\d{1,3})?\\s*', spellcheck: false, autocomplete: 'off', placeholder: '9.9.9.9, 149.112.112.112'});
    var dnh = document.createElement('small'); dnh.id = 'net' + n + '-dns-hint'; dn.setAttribute('aria-describedby', dnh.id); dnh.textContent = 'Empty: default. Up to two, comma separated; clients get them at their next lease.'; add(dnh);
    fs = body;
    var pool = document.createElement('div'); pool.id = 'net' + n + '-pool-box'; add(pool);
    fs = pool;
    var po = input('net' + n + '-pool', 'Address range (optional)', {maxLength: 31, pattern: '\\s*(\\d{1,3}\\.){3}\\d{1,3}-(\\d{1,3}\\.){3}\\d{1,3}\\s*', spellcheck: false, autocomplete: 'off',
      placeholder: n === 1 ? '192.168.11.100-192.168.11.199' : '10.0.' + n + '.100-10.0.' + n + '.199'});
    var poh = document.createElement('small'); poh.id = 'net' + n + '-pool-hint'; po.setAttribute('aria-describedby', poh.id); poh.textContent = 'Empty: automatic. Stays on this device, also in a group.'; add(poh);
    fs = body;
    if (n > 1) add(bottom);
    fs = bottom;
    var il = shared('isolate', 'div'); add(il); fs = il;
    check('net' + n + '-isolate', 'Clients cannot see each other');
    var hi = check('net' + n + '-hidden', 'Hide the network name'), hh = document.createElement('small'); hh.id = 'net' + n + '-hidden-hint';
    hi.setAttribute('aria-describedby', hh.id); hh.textContent = 'Clients must type the name to join; this is not a protection. A device that uses this network as its uplink must have the name typed in.'; add(hh);
    fs = bottom;
    /* the group may manage the minimum signal of a network it does not share: a lock of its own */
    var rl = document.createElement('fieldset'); rl.id = 'net' + n + '-rssi-lock'; rl.className = 'lock'; add(rl); fs = rl;
    var rs = select('net' + n + '-rssi', 'Refuse clients weaker than', [['0', 'Off']].concat(RSSI_STEPS.map(function (v) { return [String(v), v + ' dBm']; })));
    var rh = document.createElement('small'); rh.id = 'net' + n + '-rssi-hint'; rs.setAttribute('aria-describedby', rh.id); rh.textContent = 'New connections below this signal are refused; a connected client is disconnected 5 dB below it, so it can move to the main router.'; add(rh);
    fs = bottom;
    if (n > 1) {
      var si = input('net' + n + '-sched', 'On only between (local time, optional)', {maxLength: 11, spellcheck: false, autocomplete: 'off', placeholder: '08:00-22:00'});
      var sh = document.createElement('small'); sh.id = 'net' + n + '-sched-hint'; si.setAttribute('aria-describedby', sh.id); add(sh);
      /* 802.1Q VLAN on the Ethernet port: bridged network, cable uplink */
      var vb = document.createElement('div'); vb.id = 'net' + n + '-vlan-box'; add(vb);
      keep = fs; fs = vb;
      var vi = input('net' + n + '-vlan', 'VLAN ID (optional)', {maxLength: 4, inputMode: 'numeric', pattern: '\\s*[1-9]\\d{0,3}\\s*', spellcheck: false, autocomplete: 'off', placeholder: '3-4094'});
      var vh = document.createElement('small'); vh.id = 'net' + n + '-vlan-hint'; vi.setAttribute('aria-describedby', vh.id); vh.textContent = 'Tagged on the Ethernet port; the main router handles this network (empty: none)'; add(vh);
      fs = keep;
    }
    list.appendChild(whole);
  }
}());

/* Network boxes: collapsible, one line of summary when closed. Closed by default with two or
 * more active networks; a box made visible by "Active networks" opens; a box with a wrong
 * field opens on save (bad() in the setup form). */
function netShow(n, open) {
  if (!open) pwShow(n, false);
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
/* the reach box of a network beyond the active count is hidden but keeps its value: it neither counts nor is saved */
function netReached(n, key, count) {
  var c = $('net' + n + '-reach-' + key), m = /^net(\d)$/.exec(key);
  return !!c && c.checked && !(m && +m[1] > count);
}
/* a network is a guest network when it is NAT, has Direct Internet, may reach nothing and isolates its clients (the
 * result of netGuest) */
function netIsGuest(n) {
  var any = false, count = +$('net-count').value;
  REACH.forEach(function (rr) { if (netReached(n, rr[0], count)) any = true; });
  return $('net' + n + '-type').value === 'nat' && $('net' + n + '-inet').value === 'wan' && !any && $('net' + n + '-isolate').checked;
}
/* NAT network 2-7 that has the Ethernet port (Wi-Fi uplink): switched off, by hand or by schedule, the cable stops too */
function netHasPort(n) {
  return n > 1 && n <= +$('net-count').value && isRepeater() && $('ethernet').value === 'net' + n && $('net' + n + '-type').value === 'nat';
}
/* the "Off" hint only while the network is switched off (or has the Ethernet port, which goes off with it); the guest
 * button only while it is not a guest network yet */
function netGuestUi() {
  for (var n = 1; n <= NET_MAX; n++) {
    var on = $('net' + n + '-on').checked, cable = netHasPort(n), hint = $('net' + n + '-on-hint');
    hint.hidden = on && !cable;
    if (n > 1) {
      var away = ((state.networks || [])[n - 1] || {}).off_by_schedule;
      hint.textContent = !cable ? 'Off: not broadcast at all.' : on ? 'Switching it off also stops the Ethernet port.' : 'Off: not broadcast at all; the Ethernet port is off too.';
      $('net' + n + '-sched-hint').textContent = (away ? 'Off now (outside its window).' : 'Empty: always on. The window may cross midnight, e.g. 22:00-06:00.') +
        (!cable ? '' : away ? ' The Ethernet port is off too.' : ' Outside the window the Ethernet port stops too.');
    }
    $('net' + n + '-guest').disabled = netIsGuest(n);
  }
  /* network 1 cannot be a guest network where it is (or would become) the main LAN: the LAN reaches this page */
  $('net1-guest').hidden = net1Alone();
}
function netSums() { netGuestUi(); for (var n = 1; n <= NET_MAX; n++) if ($('net' + n + '-body').hidden) netSum(n); }
/* A network set "Through WireGuard" while the tunnel, as saved, is off or has no address has no
 * Internet: it can be saved, with this said next to the choice and again before saving.
 * Network 1 is meant only as a NAT network next to a bridged one (else it is the LAN). */
function netNoTunnel(n, bridged) {
  var wg = state.wireguard || {};
  return (n > 1 || bridged) && n <= +$('net-count').value && $('net' + n + '-type').value === 'nat' &&
    $('net' + n + '-inet').value === 'wg' && !(wg.enabled && wg.address);
}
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
  var b = $('net' + n + '-pw-show');
  $('net' + n + '-password').type = on ? 'text' : 'password';
  b.textContent = on ? 'Hide' : 'Show';
  b.className = on ? 'secondary eye on' : 'secondary eye';
  b.setAttribute('aria-label', (on ? 'Hide' : 'Show') + ' password of network ' + n);
  if (!on) pwHideSaved(n);
}
/* The saved passwords never come with the page: one is asked (POST /wifi_key.html) when its
 * eye or QR button is pressed, shown outside the form, so it is neither a change nor sent
 * back by a save, and dropped when hidden. pwAsked: an answer that arrives late is ignored */
var pwAsked = {};
function pwHideSaved(n) {
  var el = $('net' + n + '-pw-saved');
  pwAsked[n] = (pwAsked[n] || 0) + 1;
  el.textContent = ''; el.hidden = true;
}
function netSaved(n) { return (state.networks || [])[n - 1] || {}; }
function netKey(n) {
  var body = new URLSearchParams();
  body.set('NET', String(n));
  return fetch('/wifi_key.html', {method: 'POST', body: body, cache: 'no-store', signal: AbortSignal.timeout(8000)}).then(function (r) { return r.text(); }).then(function (t) {
    var d = null;
    try { d = JSON.parse(t); } catch (e) {}
    if (d && typeof d.password === 'string') return d;
    var why = /^ERROR: (.*)/.exec(t.trim());
    throw new Error(why ? why[1] : 'Could not read the saved password.');
  }, function () { throw new Error('No answer from the device: try again.'); });
}
function pwEye(n) {
  var input = $('net' + n + '-password'), on = input.type === 'password', el = $('net' + n + '-pw-saved'), ask;
  pwShow(n, on);
  /* a typed password is shown as it is; the saved one only for a network saved with one */
  if (!on || input.value || netSaved(n).security !== 'wpa2' || $('net' + n + '-security').value === 'open') return;
  pwHideSaved(n);
  ask = pwAsked[n];
  function show(text, bad) {
    if (ask !== pwAsked[n]) return;
    el.textContent = text; el.className = 'pw-saved ' + (bad ? 'warn-text' : 'mono'); el.hidden = false;
  }
  return netKey(n).then(function (d) { show('Saved password: ' + d.password); }, function (e) { show(e.message, true); });
}
/* The QR code generator (qr.js) is loaded at the first use */
var qrScript = null;
function qrLoad() {
  if (glob.lvwrQr) return Promise.resolve(glob.lvwrQr);
  if (!qrScript) qrScript = new Promise(function (done, fail) {
    var s = document.createElement('script');
    function failed() {
      qrScript = null;
      if (s.parentNode) s.parentNode.removeChild(s);
      fail(new Error('Could not load the QR code generator: try again.'));
    }
    s.onload = function () { if (glob.lvwrQr) done(glob.lvwrQr); else failed(); };
    s.onerror = failed;
    s.src = '/qr.js';
    document.body.appendChild(s);
  });
  return qrScript;
}
var qrSeq = 0, qrShown = null; /* qrShown: {name, pass (the line, '' for none), from} of the open dialog */
/* the code is always made of the saved settings, never of what the form holds */
function netQr(n) {
  var x = netSaved(n), out = $('net' + n + '-qr-msg'), seq = ++qrSeq;
  out.textContent = '';
  if (!x.ssid) { out.textContent = 'This network is not saved yet: save it first.'; return; }
  var secret = x.security === 'wpa2' ? netKey(n) : Promise.resolve({ssid: x.ssid, hidden: x.hidden, password: null});
  return Promise.all([secret, qrLoad()]).then(function (r) {
    if (seq !== qrSeq) return;
    var d = r[0], notes = [];
    if (x.off || x.enabled === 0) notes.push('This network is off: the code works once it is on.');
    if ($('net' + n + '-ssid').value !== d.ssid || $('net' + n + '-security').value !== x.security ||
        $('net' + n + '-hidden').checked !== !!d.hidden || $('net' + n + '-password').value)
      notes.push('The form has changes that are not saved: the code is for the saved settings.');
    qrOpen(r[1].svg(r[1].encode(r[1].wifiText(d.ssid, d.password, d.hidden))), d, notes.join(' '), $('net' + n + '-qr'));
  }).then(null, function (e) { if (seq === qrSeq) out.textContent = e.message; });
}
function qrOpen(svg, d, note, from) {
  var dlg = $('qr-dlg');
  qrShown = {name: d.ssid, pass: d.password === null ? '' : 'Password: ' + d.password, from: from};
  $('qr-note').textContent = note; $('qr-note').hidden = !note;
  $('qr-code').innerHTML = svg; $('qr-sheet-code').innerHTML = svg;
  $('qr-code').setAttribute('aria-label', 'QR code to join ' + d.ssid);
  $('qr-name').textContent = 'Network: ' + d.ssid; $('qr-sheet-name').textContent = d.ssid;
  $('qr-pw-box').hidden = !qrShown.pass;
  $('qr-print-pw').checked = true;
  qrPassword();
  /* while the dialog is open a print is the sheet alone */
  document.body.className = 'print-qr';
  if (dlg.showModal) dlg.showModal(); else dlg.setAttribute('open', '');
}
function qrPassword() {
  if (!qrShown) return;
  var text = !qrShown.pass ? 'Open network: no password.' : $('qr-print-pw').checked ? qrShown.pass : '';
  $('qr-pass').textContent = text; $('qr-sheet-pass').textContent = text;
}
/* nothing of the password stays in the page */
function qrClose() {
  var dlg = $('qr-dlg'), from = qrShown && qrShown.from;
  if (!qrShown) return;
  qrShown = null;
  if (dlg.close && dlg.open) dlg.close(); else dlg.removeAttribute('open');
  ['qr-code', 'qr-sheet-code'].forEach(function (id) { $(id).innerHTML = ''; });
  ['qr-name', 'qr-pass', 'qr-sheet-name', 'qr-sheet-pass', 'qr-note'].forEach(function (id) { $(id).textContent = ''; });
  $('qr-code').removeAttribute('aria-label');
  document.body.className = '';
  if (from && from.focus) from.focus();
}
$('qr-close').addEventListener('click', qrClose);
/* Esc; the event is queued: not the one of an earlier opening */
$('qr-dlg').addEventListener('close', function () { if (!$('qr-dlg').open) qrClose(); });
$('qr-print-pw').addEventListener('change', qrPassword);
$('qr-print').addEventListener('click', function () { window.print(); });
/* what the saved settings ask of the main LAN (router and gateway modes) and nothing does: the warning for it,
 * '' if there is none. An empty saved "May reach" is the default. */
function net1Saved() {
  var x = (state.networks || [])[0] || {};
  if (state.mode !== 'router' && state.mode !== 'gateway') return '';
  if (x.internet === 0 || (x.reach && x.reach.split(',').indexOf('device') < 0)) return LAN_LIMIT;
  return x.via === 'wg' ? WG_LAN : '';
}
/* no network next to network 1 is bridged, by type or by the Ethernet port: network 1 as NAT is then the main LAN */
function net1Alone() {
  var count = +$('net-count').value, m;
  if (isRepeater() && $('ethernet').value === 'internet') return false;
  for (m = 2; m <= count; m++) if ($('net' + m + '-type').value === 'bridge') return false;
  return true;
}
/* network 1 is the main LAN (router and gateway setups): NAT, and no network bridged */
function net1Lan() { return $('net1-type').value === 'nat' && net1Alone(); }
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
    return ask({title: 'Make network 1 a guest network?', text: 'Network 1 carries this device’s address (and usually the Ethernet port). As a guest network, its clients and the cable will no longer reach this settings page.',
      action: 'Make it a guest network', from: $('net1-guest'), risk: true}, function () {
      if (!netWayBack()) { msg(out, WAY_BACK, 'bad'); return; }
      apply();
    });
  }
  if (location.hostname && location.hostname === $('net' + n + '-address').value.trim().replace(/\/.*/, '')) {
    return ask({title: 'Make network ' + n + ' a guest network?', text: 'This page is open through network ' + n + '. As a guest network, its clients will no longer reach this settings page.',
      action: 'Make it a guest network', from: $('net' + n + '-guest'), risk: true}, apply);
  }
  apply();
  function apply() {
  for (m = 1; m <= NET_MAX; m++) if (m !== n && $('net' + m + '-type').value === 'nat') used[$('net' + m + '-address').value.trim().replace(/\.\d+\/\d+$/, '')] = 1;
  for (k = 0; k < 254 && used['10.0.' + (((n - 1 + k) % 254) + 1)]; k++);
  $('net' + n + '-type').value = 'nat';
  $('net' + n + '-address').value = '10.0.' + (((n - 1 + k) % 254) + 1) + '.1/24';
  $('net' + n + '-inet').value = 'wan';
  REACH.forEach(function (rr) { var c = $('net' + n + '-reach-' + rr[0]); if (c) c.checked = false; });
  $('net' + n + '-isolate').checked = true;
  $('net' + n + '-hidden').checked = false;
  update(); netShow(n, true); netSums();
  /* the button just disabled itself: keep keyboard focus in the box instead of letting it fall to the body */
  $('net' + n + '-ssid').focus();
  }
}
/* The access point pin belongs to one uplink name: the saved pin goes with the saved name,
 * a typed one with the name it was typed for (with any name, if typed before the name). */
var typedBssid = null;	/* {ssid, value} once the user has edited the BSSID field */
function syncBssid() {
  var ssid = $('uplink').value;
  $('uplink-bssid').value = typedBssid && (!typedBssid.ssid || typedBssid.ssid === ssid) ? typedBssid.value
    : ssid === state.uplink ? state.uplink_bssid || '' : '';
}
$('uplink').addEventListener('input', syncBssid);
$('uplink-bssid').addEventListener('input', function () { typedBssid = {ssid: $('uplink').value, value: $('uplink-bssid').value}; });
var netCount = 0;	/* "Active networks" at the last update(); 0 before the first one */

function fillNetwork() {
  channelMenu();
  var up = state.uplink_type === 'wifi' ? 'wifi' : 'cable';
  setupForm.querySelector('input[name=UPLINK][value=' + up + ']').checked = true;
  $('channel').value = String(state.channel >= 1 && state.channel <= channelLast() ? state.channel : 6);
  $('uplink').value = state.uplink && state.uplink !== 'ECOSAPClient' ? state.uplink : '';
  typedBssid = null;
  $('uplink-bssid').value = state.uplink_bssid || '';
  /* a pinned access point is in sight: replacing that access point stops the uplink */
  if (state.uplink_bssid) $('uplink-bssid').closest('details.adv').open = true;
  $('uplink-security').value = securityName(state.security);
  $('ethernet').value = /^(net[1-7]|internet)$/.test(state.ethernet || '') ? state.ethernet : 'net1';
  $('uplink-mat').value = state.uplink_mat ? '1' : '0';
  $('uplink-rejoin').checked = state.uplink_rejoin !== 0;
  $('radio-mode').value = ['9', '7', '6'].indexOf(String(state.radio_mode)) >= 0 ? String(state.radio_mode) : '9';
  $('radio-prot').value = ['0', '1', '2'].indexOf(String(state.bg_protection)) >= 0 ? String(state.bg_protection) : '0';
  $('radio-gi').value = String(state.ht_gi) === '0' ? '0' : '1';
  rssiFill();
  $('cl-down').value = String(+state.rate_down || 0);
  $('cl-up').value = String(+state.rate_up || 0);
  aclRender();
  dvFill();
  var pw = +state.tx_power || 100;
  $('radio-power').value = pw >= 88 ? '100' : pw >= 63 ? '75' : pw >= 38 ? '50' : '25';
  $('radio-bw').value = state.ht_bw ? '1' : '0';
  $('addr-mode').value = state.lan_static ? 'static' : 'auto';
  $('addr-fixed').hidden = !state.lan_static;
  if (state.lan_static) {
    $('addr-ip').value = state.lan_ip || ''; $('addr-mask').value = state.lan_mask || '';
    $('addr-gw').value = state.lan_gw || ''; $('addr-dns').value = state.lan_dns && state.lan_dns !== '0.0.0.0' ? state.lan_dns : '';
  }
  $('rescue-addr').value = state.rescue_address || '';
  $('rescue-wait').value = ['30', '120', 'off'].indexOf(state.rescue_wait) >= 0 ? state.rescue_wait : 'now';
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
    $('net' + n + '-pool').value = x.pool || '';
    $('net' + n + '-dns').value = x.dns || '';
    $('net' + n + '-inet').value = netInetMode(x);
    var reach = (x.reach || (n === 1 ? 'device' : '')).split(',');
    REACH.forEach(function (rr) { var c = $('net' + n + '-reach-' + rr[0]); if (c) c.checked = reach.indexOf(rr[0]) >= 0; });
    $('net' + n + '-isolate').checked = !!x.isolate;
    $('net' + n + '-hidden').checked = !!x.hidden;
    if (n > 1) {
      $('net' + n + '-sched').value = x.schedule || '';
      $('net' + n + '-vlan').value = x.vlan || '';
    }
  }
  $('net1-dhcp').checked = state.lan ? !!state.lan.dhcp : true;
  for (n = 1; n <= NET_MAX; n++) netShow(n, n === 1 && (+$('net-count').value < 2 || !!net1Saved()));
  net1Aside = '';
  netCount = +$('net-count').value;
  update();
  listsOpen();
  setupSent = sentMap(setupBody(function () {}));
  setupRefused = null;
  setupButton();
}

function update() {
  var rep = isRepeater(), count = +$('net-count').value;
  $('uplink-fields').hidden = !rep;
  var upOpen = $('uplink-security').value === 'open';
  $('uplink-password').disabled = upOpen;
  $('uplink-password-hint').hidden = upOpen;
  $('channel').disabled = rep;
  $('channel-hint').textContent = rep ? 'With a Wi-Fi uplink the channel follows the selected network.' : '2.4 GHz channel for all networks.';
  /* with every network NAT, network 1 is the main LAN: its DHCP server has no range and no DNS setting */
  var bridged = rep && $('ethernet').value === 'internet';
  for (var m = 1; m <= count; m++) if ($('net' + m + '-type').value === 'bridge') bridged = true;
  /* network 1 as the main LAN cannot be limited: only "Direct" and no "May reach"; what was chosen comes back
   * with a bridged network */
  var lan1 = net1Lan(), inet1 = $('net1-inet');
  inet1.children[0].hidden = inet1.children[0].disabled = lan1;
  inet1.children[2].hidden = inet1.children[2].disabled = lan1;
  $('net1-reach-hint').hidden = $('net1-reach').hidden = lan1;
  if (lan1 && inet1.value !== 'wan') { net1Aside = inet1.value; inet1.value = 'wan'; }
  else if (!lan1 && net1Aside) { if (inet1.value === 'wan') inet1.value = net1Aside; net1Aside = ''; }
  for (var n = 1; n <= NET_MAX; n++) {
    var nat = $('net' + n + '-type').value === 'nat';
    var range = nat && (n > 1 || bridged);
    $('net' + n + '-pool-box').hidden = !range;
    $('net' + n + '-pool').disabled = !range;
    $('net' + n + '-dns-box').hidden = !range;
    $('net' + n + '-dns').disabled = !range;
    if (netCount && n > netCount && n <= count) netShow(n, true);
    $('net' + n + '-box').hidden = n > count;
    $('net' + n + '-nat').hidden = !nat;
    var lanSaved = n === 1 && lan1 ? net1Saved() : '';
    $('net' + n + '-wg-warn').textContent = lanSaved || WG_CUT;
    $('net' + n + '-wg-warn').hidden = !(lanSaved || netNoTunnel(n, bridged));
    $('net' + n + '-password').disabled = $('net' + n + '-security').value === 'open';
    $('net' + n + '-pw-hint').hidden = $('net' + n + '-security').value === 'open';
    /* an open network has no password to show */
    $('net' + n + '-pw-show').hidden = $('net' + n + '-security').value === 'open';
    if ($('net' + n + '-security').value === 'open') pwShow(n, false);
    if (n > 1) { $('net' + n + '-vlan-box').hidden = rep || nat; $('net' + n + '-vlan').disabled = rep || nat; }
  }
  netCount = count;
  netSums(); netReach(); setupButton();
  var types = [];
  for (n = 1; n <= count; n++) types.push($('net' + n + '-type').value);
  $('mode-line').textContent = 'Mode: ' + modeText(rep, types);
}
setupForm.addEventListener('change', update);
setupForm.addEventListener('input', function () { netSums(); netReach(); setupButton(); });
/* Site survey: fixed-width table; columns located from the header line. */
/* null: the name cannot be told from the scan. The driver prints a name that is not plain ASCII
 * as hex, 31 bytes at most (a 32-byte one is cut there). */
function decodeSSID(s) {
  var m = /^0x((?:[0-9A-Fa-f]{2})+)$/.exec(s);
  if (!m) return s;
  if (m[1].length >= 62) return null;
  var bytes = new Uint8Array(m[1].match(/../g).map(function (h) { return parseInt(h, 16); }));
  /* printable bytes only: the driver shows such a name as text, so this one really starts with "0x" */
  if (Array.prototype.every.call(bytes, function (b) { return b >= 0x20 && b <= 0x7e; })) return s;
  try { return new TextDecoder('utf-8', {fatal: true}).decode(bytes); } catch (e) { return null; }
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
    /* only the column padding goes: leading spaces are part of the name */
    var cell = l.slice(col.ssid, col.bssid).replace(/ +$/, ''), name = decodeSSID(cell), ssid = name === null ? cell : name;
    if (!ssid) continue; /* hidden network */
    var net = {ch: parseInt(l.slice(0, col.ssid), 10), ssid: ssid, sec: l.slice(col.sec, col.sig).trim(), signal: parseInt(l.slice(col.sig, col.mode), 10) || 0, unsupported: name === null};
    if (!best[ssid] || best[ssid].signal < net.signal) best[ssid] = net;
  }
  return Object.keys(best).map(function (k) { return best[k]; }).sort(function (a, b) { return b.signal - a.signal; });
}
function surveySecurity(s) {
  if (/^NONE/.test(s)) return {value: 'open', label: 'Open'};
  /* the driver always joins with WPA2 and AES: a router with only WPA1 or TKIP is out */
  if (/WPA3|SAE|8021X|EAP/i.test(s) || !/WPA2PSK/.test(s) || !/AES/.test(s)) return {value: null, label: s};
  if (/WPA1|TKIP/.test(s)) return {value: 'mixed', label: 'WPA/WPA2'};
  return {value: 'wpa2', label: 'WPA2'};
}
function choose(net) {
  var sec = surveySecurity(net.sec);
  if (net.unsupported) return msg($('scan-msg'), 'Name not supported: it cannot be filled in from the scan.', 'bad');
  $('uplink').value = net.ssid;
  syncBssid();
  if (sec.value) $('uplink-security').value = sec.value;
  /* a channel outside the menu (the region does not allow it) leaves the menu as it is */
  for (var i = 0, oc = $('channel').children; i < oc.length; i++) if (oc[i].value === String(net.ch)) $('channel').value = String(net.ch);
  $('uplink-password').value = '';
  update();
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
      cells[0].textContent = net.ssid + (net.unsupported ? ' (name not supported)' : '');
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

/* What the device applies without a restart: the keys of the setup form, without the network number */
var LIVE_FIELDS = ['RSSI', 'SCHED', 'HIDDEN', 'ISOLATE', 'INTERNET', 'REACH'];
/* setupSent: what the form would send as last filled or saved; setupRefused: changes the device
 * answered "restart needed" to */
var setupSent = {}, setupRefused = null, setupSaving = false, limitsSending = false;
var setupDirty = false;	/* the user has changes to save in the card */
P.unsaved(function () { return setupDirty; });

/* the data of the setup form as it is now; bad(field, text) is told every wrong field */
function setupBody(bad) {
  var rep = isRepeater(), count = +$('net-count').value, body = new URLSearchParams();
  var uplink = $('uplink').value, upOpen = $('uplink-security').value === 'open', upPw = $('uplink-password').value, bssid = $('uplink-bssid').value.trim();
  var cidr = /^(\d{1,3}\.){3}\d{1,3}\/\d{1,2}$/, bridged = rep && $('ethernet').value === 'internet';
  if (rep && !ssidOK(uplink)) bad('uplink', 'Uplink: network name must be 1–32 bytes without control characters.');
  if (rep && !upOpen && (upPw ? !asciiKey(upPw) : uplink !== state.uplink)) bad('uplink-password', 'Uplink: enter the uplink password (8–63 ASCII characters).');
  if (rep && bssid && !/^([0-9a-fA-F]{2}:){5}[0-9a-fA-F]{2}$/.test(bssid)) bad('uplink-bssid', 'Uplink: BSSID aa:bb:cc:dd:ee:ff, or leave empty.');
  body.set('UPLINK', rep ? 'wifi' : 'cable');
  body.set('CHANNEL', $('channel').value);
  if (rep) {
    body.set('UPLINK_SSID', uplink); body.set('UPLINK_SECURITY', $('uplink-security').value); body.set('UPLINK_PASSWORD', upOpen ? '' : upPw);
    body.set('UPLINK_BSSID', bssid); body.set('ETHERNET', $('ethernet').value); body.set('UPLINK_MAT', $('uplink-mat').value);
    body.set('UPLINK_REJOIN', $('uplink-rejoin').checked ? '1' : '0');
  }
  body.set('COUNT', String(count));
  for (var n = 1; n <= count; n++) {
    var x = (state.networks || [])[n - 1] || {}, ssid = $('net' + n + '-ssid').value, sec = $('net' + n + '-security').value, pw = $('net' + n + '-password').value;
    var nat = $('net' + n + '-type').value === 'nat', addr = $('net' + n + '-address').value.trim();
    if (!ssidOK(ssid)) bad('net' + n + '-ssid', 'Network ' + n + ': name must be 1–32 bytes.');
    if (sec === 'wpa2' && (pw ? !asciiKey(pw) : x.security !== 'wpa2')) bad('net' + n + '-password', 'Network ' + n + ': password of 8–63 ASCII characters.');
    if (nat && !cidr.test(addr)) bad('net' + n + '-address', 'Network ' + n + ': address/prefix, for example ' + (n === 1 ? '192.168.11.1/24' : '10.0.' + n + '.1/24') + '.');
    if (!nat) bridged = true;
    body.set('SSID' + n, ssid); body.set('SECURITY' + n, sec); body.set('PASSWORD' + n, sec === 'wpa2' ? pw : '');
    body.set('TYPE' + n, nat ? 'nat' : 'bridge');
    if (nat) {
      body.set('ADDRESS' + n, addr);
      /* sent when edited, or with a new address: the device then refuses a range left outside it */
      var pool = $('net' + n + '-pool').value.trim();
      if (!$('net' + n + '-pool-box').hidden && (pool !== (x.pool || '') || (pool && addr !== x.address))) {
        if (pool && !/^(\d{1,3}\.){3}\d{1,3}-(\d{1,3}\.){3}\d{1,3}$/.test(pool)) bad('net' + n + '-pool', 'Network ' + n + ': address range first-last, for example 10.0.' + n + '.100-10.0.' + n + '.199, or empty.');
        body.set('POOL' + n, pool);
      }
      /* a saved server is sent every time: the device refuses one the clients can no longer use */
      var dns = $('net' + n + '-dns').value.trim().replace(/\s*,\s*/g, ',');
      if (!$('net' + n + '-dns-box').hidden && (dns || dns !== (x.dns || ''))) {
        if (dns && !/^(\d{1,3}\.){3}\d{1,3}(,(\d{1,3}\.){3}\d{1,3})?$/.test(dns)) bad('net' + n + '-dns', 'Network ' + n + ': DNS server: an IPv4 address, two separated by a comma, or empty.');
        body.set('DNS' + n, dns);
      }
      /* network 1 as the main LAN: Internet, directly, and this device, whatever the form holds aside */
      var inet = $('net' + n + '-inet').value, lan = n === 1 && net1Lan();
      body.set('INTERNET' + n, inet === 'none' && !lan ? '0' : '1');
      body.set('VIA' + n, !lan && (inet === 'wg' || (inet === 'none' && x.via === 'wg')) ? 'wg' : 'wan');
      body.set('REACH' + n, lan ? 'device' : REACH.filter(function (rr) { return netReached(n, rr[0], count); }).map(function (rr) { return rr[0]; }).join(','));
    }
    body.set('ISOLATE' + n, $('net' + n + '-isolate').checked ? '1' : '0');
    body.set('HIDDEN' + n, $('net' + n + '-hidden').checked ? '1' : '0');
    body.set('RSSI' + n, $('net' + n + '-rssi').value);
    if (n > 1) {
      var sc = $('net' + n + '-sched').value.trim();
      if (sc && !/^([01]\d|2[0-3]):[0-5]\d-(([01]\d|2[0-3]):[0-5]\d|24:00)$/.test(sc)) bad('net' + n + '-sched', 'Network ' + n + ': schedule HH:MM-HH:MM, for example 08:00-22:00, or empty.');
      body.set('SCHED' + n, sc);
      /* VLAN ID: bridged network with the cable uplink only; 1 and 2 are the driver's */
      var vl = !rep && !nat ? $('net' + n + '-vlan').value.trim() : '';
      if (vl && (!/^[1-9]\d{0,3}$/.test(vl) || +vl < 3 || +vl > 4094)) bad('net' + n + '-vlan', 'Network ' + n + ': VLAN ID 3–4094 (1 and 2 are reserved), or empty.');
      for (var m = 2; m < n && vl; m++) if (body.get('VLAN' + m) === vl) bad('net' + n + '-vlan', 'Network ' + n + ': VLAN ID ' + vl + ' is already used by network ' + m + '.');
      body.set('VLAN' + n, vl);
    }
  }
  body.set('DHCP1', $('net1-dhcp').checked ? '1' : '0');
  /* network 1 NAT that does not reach this page: something else must */
  if (body.get('TYPE1') === 'nat' && !net1Lan() && !$('net1-reach-device').checked && !netWayBack()) bad('net1-reach-device', WAY_BACK);
  if (rep && $('ethernet').value === 'net1' && bridged) bad('ethernet', 'Ethernet “part of network 1” needs network 1 as NAT and no bridged network.');
  var en = rep ? /^net([2-7])$/.exec($('ethernet').value) : null;
  if (en && (+en[1] > count || $('net' + en[1] + '-type').value !== 'nat')) bad('ethernet', 'Ethernet “part of network ' + en[1] + '” needs network ' + en[1] + ' active and NAT.');
  return body;
}
function sentMap(body) {
  var m = {};
  body.forEach(function (v, k) { m[k] = v; });
  return m;
}
/* the keys that a save would change; the channel only tells something with the cable uplink */
function setupChanges(now) {
  var keys = Object.keys(now).concat(Object.keys(setupSent).filter(function (k) { return !(k in now); }));
  var list = keys.filter(function (k) { return now[k] !== setupSent[k] && !(k === 'CHANNEL' && isRepeater()); });
  /* saved settings the main LAN cannot have: the save clears them, with a restart */
  if (net1Lan() && net1Saved()) list.push('NET1LAN');
  return list;
}
function setupLive(list, now) {
  if (setupRefused && Object.keys(setupRefused).every(function (k) { return now[k] === setupRefused[k]; })) return false;
  return list.length > 0 && list.every(function (k) { return LIVE_FIELDS.indexOf(k.replace(/\d$/, '')) >= 0; });
}
/* the one button of the card says whether its save restarts the device */
function setupButton() {
  var now = sentMap(setupBody(function () {})), list = setupChanges(now), b = $('apply');
  b.textContent = setupLive(list, now) ? 'Save (no restart)' : 'Save & restart';
  b.disabled = setupSaving || limitsSending || !list.length;
  /* NET1LAN alone is no change of the user: nothing is lost by leaving */
  setupDirty = list.some(function (k) { return k !== 'NET1LAN'; });
}
/* a wrong field opens its box and gets the focus */
function setupBad(field, text) {
  var nb = /^net(\d)-/.exec(field);
  if (nb) netShow(+nb[1], true);
  badField($('setup-msg'), $(field), text);
}
function setupError(text) {
  var el = replyField(text, {SSID: 'net#-ssid', SECURITY: 'net#-security', PASSWORD: 'net#-password', ADDRESS: 'net#-address', POOL: 'net#-pool', DNS: 'net#-dns',
    RSSI: 'net#-rssi', SCHED: 'net#-sched', VLAN: 'net#-vlan', UPLINK_SSID: 'uplink', UPLINK_PASSWORD: 'uplink-password', UPLINK_BSSID: 'uplink-bssid',
    ETHERNET: 'ethernet'});
  if (el) setupBad(el.id, text);
}
/* the live fields just saved become the saved ones, without filling the form again */
function liveSaved(body) {
  var rssi = rssiSaved(), nets = state.networks || [], n, x;
  for (n = 1; n <= +body.get('COUNT'); n++) {
    x = nets[n - 1] || {};
    rssi[n - 1] = +body.get('RSSI' + n);
    x.isolate = +body.get('ISOLATE' + n);
    x.hidden = +body.get('HIDDEN' + n);
    if (body.has('SCHED' + n)) x.schedule = body.get('SCHED' + n);
    if (body.has('INTERNET' + n)) { x.internet = +body.get('INTERNET' + n); x.reach = body.get('REACH' + n); }
  }
  state.rssi_net = rssi;
  netSums(); renderStatus();
}
/* the network this page is open through, if the save takes this device from it or changes its schedule; else 0 */
function liveCut(now) {
  var device = function (list) { return String(list || '').split(',').indexOf('device') >= 0; };
  for (var n = 1; n <= +now.COUNT; n++) {
    var ip = String(now['ADDRESS' + n] || '').replace(/\/.*/, '');
    if (!ip || ip !== location.hostname) continue;
    if ((device(setupSent['REACH' + n]) && !device(now['REACH' + n])) || now['SCHED' + n] !== setupSent['SCHED' + n]) return n;
  }
  return 0;
}
/* only live fields changed: the same form with LIVE=1, no restart; a question only if the page may be cut off */
function saveLive(body, list) {
  var out = $('setup-msg'), b = $('apply'), focused = document.activeElement === b, now = sentMap(body);
  body.set('LIVE', '1');
  setupSaving = true; b.disabled = true; $('climits-save').disabled = true;
  msg(out, 'Saving…');
  return fin(postOK('/setup_apply.html', body, 10000).then(function () {
    setupSent = now; setupRefused = null;
    liveSaved(body);
    msg(out, 'Saved, no restart needed.', 'good');
  }, function (err) {
    if (/^restart needed/.test(err.message)) {
      setupRefused = {};
      list.forEach(function (k) { setupRefused[k] = now[k]; });
      msg(out, 'These changes need a restart. Press Save & restart.', 'bad');
    } else if (netError(err)) msg(out, 'No answer from the device: the change may not be saved. Reload this page and check.', 'bad');
    else { msg(out, err.message || 'Could not save.', 'bad'); setupError(err.message); }
  }), function () {
    setupSaving = false; $('climits-save').disabled = false;
    setupButton();
    /* disabling the button dropped the focus on the body */
    if (focused && (!document.activeElement || document.activeElement === document.body)) {
      if (b.disabled) { out.tabIndex = -1; out.focus(); } else b.focus();
    }
  });
}
setupForm.addEventListener('submit', function (e) {
  e.preventDefault();
  if (setupSaving || limitsSending) return;
  /* Uplink and Wi-Fi networks: one card and one save, its button and message at the end */
  var out = $('setup-msg'), rep = isRepeater(), count = +$('net-count').value, wrong = null, bridged = rep && $('ethernet').value === 'internet';
  unbad(out);
  var body = setupBody(function (field, text) { wrong = wrong || [field, text]; });
  if (wrong) return setupBad(wrong[0], wrong[1]);
  var now = sentMap(body), list = setupChanges(now);
  if (setupLive(list, now)) {
    var lost = liveCut(now);
    if (!lost) return saveLive(body, list);
    return ask({title: 'Save the network settings?', text: 'This page is open through network ' + lost + ' and may stop answering after this change.',
      action: 'Save', from: $('apply'), risk: true}, function () { return saveLive(body, list); });
  }
  for (var n = 1; n <= count; n++) if (body.get('TYPE' + n) === 'bridge') bridged = true;
  /* the address of the device changes with network 1 (NAT address, or NAT <-> bridged): no reload */
  var ipOf = function (a) { return String(a || '').replace(/\/.*/, ''); }, cur1 = (state.networks || [])[0] || {};
  var nat1 = body.get('TYPE1') === 'nat', moved = nat1 !== (cur1.type === 'nat') || (nat1 && ipOf(body.get('ADDRESS1')) !== ipOf(cur1.address));
  var cut = [];
  for (var w = 1; w <= count; w++) if (netNoTunnel(w, bridged)) cut.push(w + ' (' + $('net' + w + '-ssid').value + ')');
  var warn = cut.length ? 'Warning: WireGuard is off or has no address, so network ' + cut.join(', network ') + ' will have no Internet. ' : '';
  var cleared = net1Lan() ? net1Saved() : '';
  if (cleared) warn += 'Network 1 is saved as going directly to the Internet' + (cleared === WG_LAN ? ': the main LAN cannot use WireGuard. ' : ' and reaching this device: the main LAN cannot be limited. ');
  return ask({title: 'Save the uplink and network settings?', text: warn + 'The device restarts to apply them.', action: 'Save and restart', from: $('apply')}, function () { setupSaving = true; return fin(saveRestart(out, $('apply'), '/setup_apply.html', body, {
    text: 'Saved. Restarting…',
    moved: moved ? (nat1 ? 'The address changes: reconnect, then open http://' + ipOf(body.get('ADDRESS1')) + '/ in about a minute.' : 'The address changes: reconnect, find the device on the main router and open it in about a minute.') : '',
    failed: setupError,
    after: function () {
      $('uplink-password').value = '';
      for (var k = 1; k <= NET_MAX; k++) { $('net' + k + '-password').value = ''; pwShow(k, false); }
      /* saved: the page may stay open (address changed, device not back yet) */
      setupSent = sentMap(setupBody(function () {})); setupRefused = null;
    }
  }), function () { setupSaving = false; setupButton(); }); });
});

$('radio-save').addEventListener('click', function () {
  var out = $('radio-msg'), body = new URLSearchParams();
  body.set('ACTION', 'radio'); body.set('TXPOWER', $('radio-power').value); body.set('BW', $('radio-bw').value);
  body.set('MODE', $('radio-mode').value); body.set('PROT', $('radio-prot').value); body.set('GI', $('radio-gi').value);
  /* the channel is sent only if editable: with a Wi-Fi uplink the main router decides it. It is
   * the saved one: the menu is also read by the networks save and may hold a change not saved yet */
  if (!$('channel').disabled && state.channel >= 1 && state.channel <= channelLast()) body.set('CHANNEL', String(state.channel));
  return ask({title: 'Save the radio settings?', text: 'The device restarts to apply them.', action: 'Save and restart', from: $('radio-save')},
    function () { return saveRestart(out, $('radio-save'), '/system_apply.html', body, {text: 'Saved. The device is restarting…'}); });
});
$('addr-mode').addEventListener('change', function () {
  $('addr-fixed').hidden = this.value !== 'static';
  if (this.value === 'static' && !$('addr-ip').value) {
    /* suggestion: the current address received from the router */
    var devPrev = P.devLast();
    if (devPrev && devPrev.ip) $('addr-ip').value = devPrev.ip;
    if (devPrev && devPrev.netmask) $('addr-mask').value = devPrev.netmask;
    if (devPrev && devPrev.gateway) $('addr-gw').value = devPrev.gateway;
  }
});
$('addr-save').addEventListener('click', function () {
  var out = $('addr-msg'), body = new URLSearchParams(), mode = $('addr-mode').value;
  var ip4 = /^(25[0-5]|2[0-4]\d|1?\d?\d)(\.(25[0-5]|2[0-4]\d|1?\d?\d)){3}$/;
  var ip = $('addr-ip').value.trim(), mask = $('addr-mask').value.trim(), gw = $('addr-gw').value.trim(), dns = $('addr-dns').value.trim();
  unbad(out);
  body.set('ACTION', 'address'); body.set('MODE', mode);
  if (mode === 'static') {
    if (!ip4.test(ip)) return badField(out, $('addr-ip'), 'IP address: four numbers 0–255 separated by dots.');
    if (!ip4.test(mask)) return badField(out, $('addr-mask'), 'Netmask: for example 255.255.255.0.');
    if (!ip4.test(gw)) return badField(out, $('addr-gw'), 'Gateway: the address of the main router.');
    if (dns && !ip4.test(dns)) return badField(out, $('addr-dns'), 'DNS server: an IPv4 address, or empty.');
    body.set('IP', ip); body.set('MASK', mask); body.set('GW', gw); body.set('DNS', dns);
  }
  /* the address changes: no automatic reload */
  var question = {title: mode === 'static' ? 'Save the fixed address ' + ip + '?' : 'Use an automatic address?',
    text: mode === 'static' ? 'The device restarts. Open http://' + ip + '/ afterwards.' : 'The device restarts to apply it.', action: 'Save and restart', from: $('addr-save')};
  return ask(question, function () { return saveRestart(out, $('addr-save'), '/system_apply.html', body, {text: 'Saved. The device is restarting…',
    moved: mode === 'static' ? 'Open http://' + ip + '/ in about a minute.' : 'It will ask the main router for an address: find it there and open it in about a minute.',
    failed: function (text) {
      var el = replyField(text, {IP: 'addr-ip', MASK: 'addr-mask', GW: 'addr-gw', DNS: 'addr-dns'});
      if (el) badField(out, el, text);
    }}); });
});
$('rescue-save').addEventListener('click', function () {
  var out = $('rescue-msg'), body = new URLSearchParams(), addr = $('rescue-addr').value.trim();
  var cidr = /^(25[0-5]|2[0-4]\d|1?\d?\d)(\.(25[0-5]|2[0-4]\d|1?\d?\d)){3}\/([89]|[12]\d|30)$/;
  unbad(out);
  if (addr && !cidr.test(addr)) return badField(out, $('rescue-addr'), 'Rescue address: address/prefix, for example 192.168.11.1/24, or empty.');
  var ip = (addr || '192.168.11.1/24').replace(/\/.*/, '');
  body.set('ACTION', 'rescue'); body.set('ADDRESS', addr); body.set('WAIT', $('rescue-wait').value);
  return ask({title: 'Use ' + ip + ' as the rescue address?', text: 'The device restarts to apply it.', action: 'Save and restart', from: $('rescue-save')}, function () { return saveRestart(out, $('rescue-save'), '/system_apply.html', body, {text: 'Saved. The device is restarting; the rescue address will be ' + ip + '.',
    failed: function (text) {
      var el = replyField(text, {ADDRESS: 'rescue-addr'});
      if (el) badField(out, el, text);
    }}); });
});
/* Wi-Fi network on/off (ACTION=netoff with the numbers of the networks that are off) */
function netSwitch(n, c) {
  var off = [], k, on = c.checked;
  for (k = 1; k <= NET_MAX; k++) if (!$('net' + k + '-on').checked) off.push(k);
  if (on || n !== 1) return netSwitchSend(n, c, off);
  return ask({title: 'Switch off network 1?', text: 'It becomes hidden and nobody can join it; a device connected through it loses the connection. The page stays reachable through the main router\'s network, the Ethernet port and the rescue address ' + ((state.rescue_address || '192.168.11.1/24').replace(/\/.*/, '')) + '.',
    action: 'Switch off', from: c, risk: true}, function () { c.checked = false; return netSwitchSend(n, c, off); }, function () { c.checked = true; netSums(); });
}
function netSwitchSend(n, c, off) {
  var out = $('setup-msg'), body = new URLSearchParams(), focused = document.activeElement === c;
  body.set('ACTION', 'netoff'); body.set('OFF', off.join(','));
  c.disabled = true;
  return fin(postOK('/system_apply.html', body).then(function () {
    (state.networks || []).forEach(function (x, i) { x.off = off.indexOf(i + 1) >= 0 ? 1 : 0; });
    netDim(n, !c.checked);
    msg(out, 'Network ' + n + (c.checked ? ' switched on.' : ' switched off.') + ' Applied at once, kept after a restart.', 'good');
    netSums(); renderStatus();
  }).then(null, function (err) { c.checked = !c.checked; netSums(); msg(out, err.message || 'Could not change the network.', 'bad'); }), function () {
    c.disabled = false;
    /* disabling the switch dropped the focus on the body: give it back unless it is on another control */
    var at = document.activeElement;
    if (focused && (!at || at === document.body || at === c)) c.focus();
  });
}
/* The form that adds a line to a list (devices, forwarding rules, routes): closed until its button; closing it,
 * also after Add, empties it. Ids: <id>-open, -form, -add, -cancel, -msg. o.what names the new line, o.first is
 * the field that takes the focus, o.typed() tells if something is filled in, o.reset() empties the fields. */
function addForm(id, o) {
  var form = $(id + '-form'), open = $(id + '-open'), out = $(id + '-msg');
  function show(on) { form.hidden = !on; open.setAttribute('aria-expanded', on ? 'true' : 'false'); }
  function close() { o.reset(); show(false); open.focus(); }
  function cancel() {
    if (/ bad/.test(out.className)) msg(out, '');
    close();
  }
  /* something typed and not added yet: Save may not lose it */
  function pending() {
    if (!o.typed()) return false;
    msg(out, 'The new ' + o.what + ' is not in the list yet: press Add to include it or Cancel to discard it.', 'bad');
    $(id + '-add').focus();
    return true;
  }
  /* the button is lit while the form is open; pressed again it is Cancel */
  open.addEventListener('click', function () {
    if (form.hidden) { show(true); $(o.first).focus(); } else cancel();
  });
  $(id + '-cancel').addEventListener('click', cancel);
  form.addEventListener('keydown', function (e) { if (e.key === 'Escape') { e.preventDefault(); cancel(); } });
  return {close: close, pending: pending};
}
function anyTyped(ids) { return ids.some(function (id) { return $(id).value.trim(); }); }
function emptyFields(ids) { ids.forEach(function (id) { $(id).value = ''; }); }
/* Port forwarding and static routes (panes of the Network tab): read from the device when
 * the pane opens (and after a save, for the status of each line); edited as a list, saved
 * whole with one request. */
var pfRules = [], pfLoaded = false, pfDirty = false, PF_PROTO = {tcp: 'TCP', udp: 'UDP', tcpudp: 'TCP+UDP'};
function pfPorts(s) { var m = /^(\d{1,5})(?:-(\d{1,5}))?$/.exec(s); if (!m) return null; var a = +m[1], b = m[2] ? +m[2] : a; return a >= 1 && b <= 65535 && a <= b ? [a, b] : null; }
function pfText(r) {
  var e = pfPorts(r.ext) || [0, 0], i = r.int ? +r.int : e[0];
  return (r.name ? r.name + ': ' : '') + PF_PROTO[r.proto] + ' ' + r.ext + ' → ' + r.ip + ':' + (e[1] > e[0] ? i + '-' + (i + e[1] - e[0]) : i) +
    (r.from ? ' (also from ' + {wg: 'WireGuard', nets: 'the other NAT networks', 'wg,nets': 'WireGuard and the other NAT networks'}[r.from] + ')' : '');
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
    pfRules = (d.rules || []).map(function (r) { return {on: !!r.on, name: r.name || '', proto: r.proto, ext: r.ext, ip: r.ip, int: r.int || '', from: r.from || '', status: r.status}; });
    pfLoaded = true; pfDirty = false;
    $('pf-where').textContent = d.available
      ? 'Forwarded from ' + (d.address || 'the Internet-side address (not known yet)') + ' to NAT network' + ((d.networks || []).length > 1 ? 's ' : ' ') + (d.networks || []).join(', ') + '.' + (d.wg_address ? ' WireGuard address: ' + d.wg_address + '.' : '')
      : 'Not available now: forwarding needs a NAT network behind this device (a router mode, or a NAT network next to bridged ones).';
    pfRender();
  }).then(null, function () { msg($('pf-msg'), 'Could not read the forwarding rules.', 'bad'); });
}
var PF_FIELDS = ['pf-name', 'pf-ext', 'pf-ip', 'pf-int'];
var pfForm = addForm('pf', {what: 'rule', first: 'pf-name',
  typed: function () { return anyTyped(PF_FIELDS) || ($('pf-proto').value || 'tcp') !== 'tcp' || $('pf-wg').checked || $('pf-nets').checked; },
  reset: function () { emptyFields(PF_FIELDS); $('pf-proto').value = 'tcp'; $('pf-wg').checked = $('pf-nets').checked = false; }
});
$('pf-add').addEventListener('click', function () {
  var out = $('pf-msg'), r = {on: true, name: $('pf-name').value.trim(), proto: $('pf-proto').value, ext: $('pf-ext').value.trim(), ip: $('pf-ip').value.trim(), int: $('pf-int').value.trim(),
    from: [$('pf-wg').checked ? 'wg' : '', $('pf-nets').checked ? 'nets' : ''].filter(Boolean).join(',')};
  var e = pfPorts(r.ext), tcp = r.proto !== 'udp', udp = r.proto !== 'tcp';
  if (!pfLoaded) return msg(out, 'The rules are not loaded yet.', 'bad');
  if (!/^[\x20-\x3a\x3c-\x7e]{0,32}$/.test(r.name)) return badField(out, $('pf-name'), 'Name: up to 32 printable ASCII characters, without “;”.');
  if (!e) return badField(out, $('pf-ext'), 'External port: 1–65535, or a range such as 6000-6010.');
  if (!IPV4.test(r.ip)) return badField(out, $('pf-ip'), 'Device address: four numbers 0-255, for example 10.0.1.50.');
  if (r.int && (!/^\d{1,5}$/.test(r.int) || +r.int < 1 || +r.int + e[1] - e[0] > 65535)) return badField(out, $('pf-int'), 'Device port: 1–65535 (the range must fit), or empty for the external port.');
  if (+r.int === e[0]) r.int = '';
  if ((tcp && e[0] <= 80 && e[1] >= 80) || (tcp && e[0] <= 23 && e[1] >= 23) || (udp && e[0] <= 68 && e[1] >= 67)) return badField(out, $('pf-ext'), 'TCP 80 (web page), TCP 23 (Telnet) and UDP 67-68 (DHCP) stay with this device.');
  if (r.from && e[0] <= 53 && e[1] >= 53) return badField(out, $('pf-ext'), 'Port 53 stays with this device (DNS) for WireGuard and the NAT networks.');
  if (pfRules.length >= 16) return msg(out, 'At most 16 rules.', 'bad');
  if (pfRules.some(function (x) { return pfOverlap(x, r); })) return badField(out, $('pf-ext'), 'That external port is already forwarded.');
  pfRules.push(r); pfDirty = true;
  pfForm.close(); pfRender(); msg(out, 'Added to the list: press Save to apply.');
});
$('pf-save').addEventListener('click', function () {
  if (pfForm.pending()) return;
  var out = $('pf-msg'), body = new URLSearchParams();
  if (!pfLoaded) return msg(out, 'The rules are not loaded yet.', 'bad');
  body.set('RULES', pfRules.map(function (r) { return [r.on ? 1 : 0, r.name, r.proto, r.ext, r.ip, r.int].concat(r.from || []).join(';'); }).join('\n'));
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
var RT_FIELDS = ['rt-dest', 'rt-gw'];
var rtForm = addForm('rt', {what: 'route', first: 'rt-dest',
  typed: function () { return anyTyped(RT_FIELDS); }, reset: function () { emptyFields(RT_FIELDS); }
});
$('rt-add').addEventListener('click', function () {
  var out = $('rt-msg'), dest = $('rt-dest').value.trim(), gw = $('rt-gw').value.trim(), m = /^([\d.]+)\/(\d{1,2})$/.exec(dest);
  if (!rtLoaded) return msg(out, 'The routes are not loaded yet.', 'bad');
  if (!m || !IPV4.test(m[1]) || +m[2] < 1 || +m[2] > 32) return badField(out, $('rt-dest'), 'Destination: network/prefix, for example 10.9.0.0/16.');
  if (!IPV4.test(gw)) return badField(out, $('rt-gw'), 'Gateway: four numbers 0-255, for example 192.168.1.2.');
  /* the network address of the destination (as the device stores it) */
  var bits = +m[2], n = m[1].split('.').reduce(function (a, o) { return a * 256 + +o; }, 0), size = Math.pow(2, 32 - bits);
  n = n - n % size;
  dest = [n >>> 24 & 255, n >>> 16 & 255, n >>> 8 & 255, n & 255].join('.') + '/' + bits;
  if (rtRoutes.length >= 16) return msg(out, 'At most 16 routes.', 'bad');
  if (rtRoutes.some(function (r) { return r.dest === dest; })) return badField(out, $('rt-dest'), dest + ' is already in the list.');
  rtRoutes.push({on: true, dest: dest, gateway: gw}); rtDirty = true;
  rtForm.close(); rtRender(); msg(out, 'Added to the list: press Save to apply.');
});
$('rt-save').addEventListener('click', function () {
  if (rtForm.pending()) return;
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
pane('h-pfwd').addEventListener('toggle', function () { if (pane('h-pfwd').open && P.ready() && !pfDirty) pfLoad(); });
pane('h-routes').addEventListener('toggle', function () { if (pane('h-routes').open && P.ready() && !rtDirty) rtLoad(); });

/* Devices (init/wifi_acl.c): state.devices = [{mac, name, acc: access on networks 1-7 as A (allow), B (block), D,
 * ip: {network: address}, off: {network: 'nonat'|'out'} stored addresses not in use, lost: address of an old entry}],
 * state.addr_nets = [{n, subnet}] networks that take an address, state.devices_max, devices_full, devices_space,
 * state.allow_nets = networks open only to the allowed devices. dvList is the list being edited, sent whole with
 * Save (ACTION=devices); the Status tab changes one device at once (ACTION=client). In the edited list
 * ip['?'] is an address that is in none of the networks. */
var dvList = [], dvGone = {}, dvOpen = {};	/* dvGone: devices removed, not saved yet; dvOpen: rows shown per network */
var dvBase = [];	/* what dvList is compared with: the list as filled or saved */
var DV_ACCESS = [['default', 'Default'], ['allow', 'Allow'], ['block', 'Block']];
var DV_LETTER = {'default': 'D', allow: 'A', block: 'B'};
function dvActive() { var a = []; (state.networks || []).forEach(function (x, i) { if (x.enabled) a.push(i + 1); }); return a; }
/* the server sends the limit (DEV_MAX in wifi_acl.h); without it the page sets none and the server refuses with "at most N" */
function dvMax() { return +state.devices_max || 0; }
/* the access on every network, or 'mixed' */
function dvAll(acc) { return acc === 'DDDDDDD' ? 'default' : acc === 'AAAAAAA' ? 'allow' : acc === 'BBBBBBB' ? 'block' : 'mixed'; }
function dvKeys(o) { return Object.keys(o).sort(); }
/* first problem of a list: {i: row, f: field, n: network, text}, or null */
function dvCheck(list) {
  var macs = {}, ips = {}, i, k, n, d, who, ip, keys;
  for (i = 0; i < list.length; i++) {
    d = list[i]; who = (d.name ? d.name + ' ' : '') + '(' + d.mac + '): ';
    if (!/^([0-9a-f]{2}:){5}[0-9a-f]{2}$/.test(d.mac)) return {i: i, f: 'mac', text: 'MAC: six pairs of hexadecimal digits, for example aa:bb:cc:dd:ee:ff.'};
    if (parseInt(d.mac.slice(0, 2), 16) & 1) return {i: i, f: 'mac', text: d.mac + ' is a group address, not a device.'};
    if (macs[d.mac]) return {i: i, f: 'mac', text: d.mac + ' is already in the list.'};
    macs[d.mac] = 1;
    if (!dvNameOK(d.name)) return {i: i, f: 'name', text: who + 'the name may have up to 16 bytes (fewer with accented letters), without ; | =.'};
    keys = dvKeys(d.ip);
    for (k = 0; k < keys.length; k++) {
      n = keys[k]; ip = d.ip[n];
      if (!IPV4.test(ip)) return {i: i, f: 'ip', n: n, text: who + 'address: four numbers 0-255, for example 10.0.1.50.'};
      if (dvNetOf(ip) !== +n) return {i: i, f: 'ip', n: n, text: who + ip + (n === '?' ? ' is in no network where this device hands out addresses' : ' is not in network ' + n) + '.'};
      if (ips[n + ' ' + ip]) return {i: i, f: 'ip', n: n, text: ip + ' is already the fixed address of another device.'};
      ips[n + ' ' + ip] = 1;
    }
    if (!d.name && !keys.length && !dvKeys(d.off).length && !d.lost && d.acc === 'DDDDDDD') return {i: i, f: 'name', text: who + 'give it a name, a fixed address or an access.'};
  }
  return dvMax() && list.length > dvMax() ? {i: dvMax(), f: 'mac', text: 'At most ' + dvMax() + ' devices.'} : null;
}
function dvCopy(o) { var c = {}; Object.keys(o || {}).forEach(function (k) { c[k] = String(o[k]).trim(); }); return c; }
function dvNorm(d) {
  var c = {mac: String(d.mac).trim().toLowerCase().replace(/-/g, ':'), name: String(d.name || '').trim(), acc: d.acc || 'DDDDDDD', ip: dvCopy(d.ip), off: dvCopy(d.off)};
  if (d.lost) c.lost = d.lost;
  return c;
}
/* the address typed in the compact row, for the network that holds it */
function dvSetIp(d, value) {
  var v = value.trim(), n = v ? dvNetOf(v) : 0;
  d.ip = {};
  if (!v) return;
  d.ip[n || '?'] = v;
  delete d.off[n];
}
function dvSelect(id, value, label, mixed) {
  var s = document.createElement('select');
  s.id = id; s.setAttribute('aria-label', label);
  DV_ACCESS.concat(mixed ? [['mixed', 'Per network']] : []).forEach(function (o) { var op = document.createElement('option'); op.value = o[0]; op.textContent = o[1]; s.appendChild(op); });
  s.value = value; return s;
}
function dvInput(id, value, max, label) {
  var x = document.createElement('input');
  x.id = id; x.maxLength = max; x.autocomplete = 'off'; x.spellcheck = false; x.value = value; x.setAttribute('aria-label', label);
  return x;
}
function dvNote(box, text, cls) {
  var s = document.createElement('small');
  s.className = cls || 'sub'; s.textContent = text; box.appendChild(s);
}
function dvOffText(n, why) { return 'Network ' + n + ': stored address not in use (' + (why === 'out' ? 'outside the subnet' : 'no addresses of this device there') + ').'; }
/* what the compact row does not show */
function dvSummary(d) {
  var out = [];
  if (dvAll(d.acc) === 'mixed')
    ['A', 'B'].forEach(function (a) {
      var nets = [];
      d.acc.split('').forEach(function (x, i) { if (x === a) nets.push(i + 1); });
      if (nets.length) out.push((a === 'A' ? 'allow ' : 'block ') + nets.join(', '));
    });
  if (dvKeys(d.ip).length > 1) out.push(dvKeys(d.ip).map(function (n) { return d.ip[n]; }).join(', '));
  return out.join(' · ');
}
function dvNats() { var nat = {}; (state.addr_nets || []).forEach(function (x) { nat[x.n] = x.subnet; }); return nat; }
/* the settings of one network, for the row of a listed device and for the form that adds one */
function dvLine(d, n, id, nat, title, who, redraw, changed) {
  var letter = d.acc.charAt(n - 1), line = document.createElement('div'), lab = document.createElement('span');
  var ac = dvSelect(id + 'access' + n, letter === 'A' ? 'allow' : letter === 'B' ? 'block' : 'default', 'Access' + who);
  line.className = 'dv-line'; lab.textContent = title; line.appendChild(lab); line.appendChild(ac);
  ac.addEventListener('change', function () { d.acc = d.acc.slice(0, n - 1) + DV_LETTER[ac.value] + d.acc.slice(n); redraw(id + 'access' + n); });
  if (nat[n]) {
    var ip = dvInput(id + 'ip' + n, d.ip[n] || '', 15, 'Fixed address' + who);
    ip.placeholder = nat[n];
    ip.addEventListener('input', function () {
      if (ip.value.trim()) { d.ip[n] = ip.value.trim(); delete d.off[n]; } else delete d.ip[n];
    });
    ip.addEventListener('change', changed);
    line.appendChild(ip);
  } else dvNote(line, 'addresses from the main router');
  if (d.off[n]) {
    var drop = document.createElement('button');
    drop.type = 'button'; drop.id = id + 'drop' + n; drop.className = 'mini secondary'; drop.textContent = 'Forget address';
    drop.addEventListener('click', function () { delete d.off[n]; redraw(id + 'access' + n); });
    dvNote(line, dvOffText(n, d.off[n]), 'sub warn-text'); line.appendChild(drop);
  }
  return line;
}
/* the row with one line per network: the active ones and those the entry has settings for */
function dvDetail(d, i, changed) {
  var tr = document.createElement('tr'), td = document.createElement('td'), id = 'dv-r' + i + '-', nat = dvNats(), act = dvActive(), n;
  tr.id = id + 'detail'; td.colSpan = 6; td.className = 'dv-detail'; tr.appendChild(td);
  for (n = 1; n <= 7; n++) {
    if (act.indexOf(n) < 0 && !nat[n] && d.acc.charAt(n - 1) === 'D' && !d.ip[n] && !d.off[n]) continue;
    td.appendChild(dvLine(d, n, id, nat, 'Network ' + n, ' of ' + (d.name || d.mac) + ' on network ' + n, dvRender, changed));
  }
  return tr;
}
/* The form that adds a device. dvNew is what its lines per network edit. dvShown is what the fields for all networks
 * held when they last took over: only a field edited since then replaces the values per network. */
var dvNew, dvShown;
function dvNewReset() {
  dvNew = {acc: 'DDDDDDD', ip: {}, off: {}}; dvShown = {acc: 'default', ip: ''};
  $('dv-scope').value = 'all'; $('dv-mixed').textContent = '';
}
function dvToPer() {
  var acc = $('dv-access').value || 'default', ip = $('dv-ip').value.trim(), nat = dvNats();
  if (acc !== dvShown.acc) dvNew.acc = new Array(8).join(DV_LETTER[acc]);
  if (ip !== dvShown.ip) {
    dvNew.ip = {};
    /* an address belongs to one network; a wrong one goes to the first line that takes one, to be refused there */
    if (ip) dvNew.ip[dvNetOf(ip) || dvActive().filter(function (n) { return nat[n]; })[0] || '?'] = ip;
  }
  $('dv-mixed').textContent = '';
}
function dvToAll() {
  var act = dvActive(), keys = dvKeys(dvNew.ip), first = dvNew.acc.charAt((act[0] || 1) - 1);
  var same = act.every(function (n) { return dvNew.acc.charAt(n - 1) === first; });
  dvShown = {acc: !same || first === 'D' ? 'default' : first === 'A' ? 'allow' : 'block', ip: keys.length ? dvNew.ip[keys[0]] : ''};
  $('dv-access').value = dvShown.acc; $('dv-ip').value = dvShown.ip;
  $('dv-mixed').textContent = same && keys.length < 2 ? '' :
    'The networks had different settings: Add now applies the Access and Fixed address shown here to all of them. Choose Per network to get the others back.';
}
/* the choice exists with two or more active networks */
function dvScope() {
  var act = dvActive(), sel = $('dv-scope'), box = $('dv-new'), nat = dvNats(), per;
  if (act.length < 2) {
    if (sel.value === 'per') dvToAll();
    sel.value = 'all'; $('dv-mixed').textContent = '';
  }
  per = sel.value === 'per';
  $('dv-scope-box').hidden = act.length < 2; $('dv-ip-box').hidden = per; $('dv-access-box').hidden = per; box.hidden = !per;
  box.textContent = '';
  if (per) act.forEach(function (n) {
    var ssid = state.networks[n - 1].ssid;
    var line = dvLine(dvNew, n, 'dv-new-', nat, 'Network ' + n + (ssid ? ' (' + ssid + ')' : ''), ' of the new device on network ' + n, function () {}, function () {});
    box.appendChild(line);
  });
}
var dvForm = addForm('dv', {what: 'device', first: 'dv-mac',
  typed: function () { return anyTyped(['dv-mac', 'dv-name', 'dv-ip']) || ($('dv-access').value || 'default') !== 'default' || dvNew.acc !== 'DDDDDDD' || dvKeys(dvNew.ip).length > 0; },
  reset: function () { emptyFields(['dv-mac', 'dv-name', 'dv-ip']); $('dv-access').value = 'default'; dvNewReset(); dvScope(); }
});
/* the address column of the compact row */
function dvIpCell(cell, d, id) {
  var ips = dvKeys(d.ip);
  cell.textContent = '';
  if (ips.length > 1) {
    dvNote(cell, ips.length + ' addresses');
    if (d.ip['?'] !== undefined) {	/* an address of no network has no line under "Per network": its own field */
      var lost = dvInput(id + 'ip?', d.ip['?'], 15, 'Address of ' + d.mac + ' in no network');
      lost.addEventListener('change', function () {
        var v = lost.value.trim(), n = v ? dvNetOf(v) || '?' : 0;
        delete d.ip['?'];
        if (v) { d.ip[n] = v; delete d.off[n]; }
        dvRender(n === '?' ? lost.id : id + 'more');
      });
      cell.appendChild(lost);
    }
  } else {
    var ip = dvInput(id + 'ip', ips.length ? d.ip[ips[0]] : '', 15, 'Fixed address of ' + d.mac);
    ip.placeholder = 'none';
    ip.addEventListener('input', function () { dvSetIp(d, ip.value); });
    cell.appendChild(ip);
  }
  dvKeys(d.off).forEach(function (n) { dvNote(cell, dvOffText(n, d.off[n]), 'sub warn-text'); });
  if (d.lost) dvNote(cell, d.lost + ' is in no network of this device: dropped at the next save.', 'sub warn-text');
}
function dvNetsCell(cell, d, more) {
  cell.textContent = '';
  cell.appendChild(more);
  if (dvSummary(d)) dvNote(cell, dvSummary(d));
}
function dvRender(focus) {
  var body = $('dv-list');
  body.textContent = '';
  if (!dvList.length) {
    var tr0 = document.createElement('tr'), td0 = document.createElement('td');
    td0.colSpan = 6; td0.textContent = 'No devices.'; tr0.appendChild(td0); body.appendChild(tr0);
  }
  dvList.forEach(function (d, i) {
    var tr = document.createElement('tr'), id = 'dv-r' + i + '-', cells = [], k, all = dvAll(d.acc);
    for (k = 0; k < 6; k++) { cells.push(document.createElement('td')); tr.appendChild(cells[k]); }
    var nm = dvInput(id + 'name', d.name, 16, 'Name of ' + d.mac), ac = dvSelect(id + 'access', all, 'Access of ' + d.mac, all === 'mixed');
    nm.addEventListener('input', function () { d.name = nm.value; });
    ac.addEventListener('change', function () {
      if (ac.value === 'mixed') return;
      d.acc = new Array(8).join(DV_LETTER[ac.value]); dvRender(id + 'access');
    });
    cells[0].appendChild(nm);
    var mac = document.createElement('span'); mac.className = 'mono'; mac.textContent = d.mac; cells[1].appendChild(mac);
    dvIpCell(cells[2], d, id);
    cells[3].appendChild(ac);
    var more = document.createElement('button');
    more.type = 'button'; more.id = id + 'more'; more.className = 'mini secondary'; more.textContent = 'Per network';
    more.setAttribute('aria-expanded', dvOpen[d.mac] ? 'true' : 'false');
    more.setAttribute('aria-label', 'Settings per network of ' + (d.name || d.mac));
    more.addEventListener('click', function () { dvOpen[d.mac] = !dvOpen[d.mac]; dvRender(id + 'more'); });
    cells[4].className = 'dv-nets';
    dvNetsCell(cells[4], d, more);
    var rm = document.createElement('button');
    rm.type = 'button'; rm.id = id + 'rm'; rm.className = 'mini secondary'; rm.textContent = 'Remove';
    rm.addEventListener('click', function () { dvGone[d.mac] = 1; dvList.splice(i, 1); dvRender(); msg($('dv-msg'), 'Removed from the list: press Save to apply.'); });
    cells[5].className = 'right'; cells[5].appendChild(rm);
    body.appendChild(tr);
    /* the compact field replaces every address: it must show those typed per network */
    if (dvOpen[d.mac]) body.appendChild(dvDetail(d, i, function () { dvIpCell(cells[2], d, id); dvNetsCell(cells[4], d, more); }));
  });
  dvUse();
  if (focus && $(focus)) $(focus).focus();
}
/* how much of the list is used: the number of devices and, from the device, the room in the settings */
function dvUse() {
  var space = state.devices_space;
  $('dv-use').textContent = dvList.length + (dvMax() ? ' of at most ' + dvMax() : '') + ((dvMax() || dvList.length) === 1 ? ' device' : ' devices') +
    (space === undefined ? '' : ', ' + space + '% of the settings space used by the saved list') +
    (state.devices_full ? ' (' + state.devices_full + ' devices always fit).' : '.');
}
function dvFill() {
  dvList = (state.devices || []).map(dvNorm);
  dvBase = dvList.map(dvNorm);
  dvGone = {}; dvOpen = {};
  dvRender();
  if (!dvNew) dvNewReset();
  dvScope();
}
/* one device changed by the Status tab: the core has merged it in state.devices (dvMergeState); the list being edited gets the same change */
P.on('devices', function (op, mac, name, ip, net, acc) {
  dvOne(dvList, !dvGone[mac], op, mac, name, ip, net, acc);
  dvOne(dvBase, true, op, mac, name, ip, net, acc);
  dvRender();
});
$('dv-scope').addEventListener('change', function () {
  if ($('dv-scope').value === 'per') dvToPer(); else dvToAll();
  dvScope();
});
$('dv-add').addEventListener('click', function () {
  var out = $('dv-msg'), per = $('dv-scope').value === 'per';
  var item = dvNorm({mac: $('dv-mac').value, name: $('dv-name').value,
    acc: per ? dvNew.acc : new Array(8).join(DV_LETTER[$('dv-access').value || 'default']), ip: per ? dvNew.ip : {}});
  if (!per) dvSetIp(item, $('dv-ip').value);
  var err = dvCheck(dvList.concat([item]));
  if (err && err.i === dvList.length) {
    var field = $(per && err.f === 'ip' ? 'dv-new-ip' + err.n : 'dv-' + err.f);
    if (!field) {	/* an address and no line that takes one: back to the single field */
      $('dv-scope').value = 'all'; dvToAll(); dvScope(); field = $('dv-ip');
    }
    return badField(out, field, err.text);
  }
  dvList.push(item); delete dvGone[item.mac];
  if (dvAll(item.acc) === 'mixed' || dvKeys(item.ip).length > 1) dvOpen[item.mac] = true;
  dvForm.close(); dvRender(); msg(out, 'Added to the list: press Save to apply.');
});
function dvItem(d) {
  var addr = dvKeys(d.ip).map(function (n) { return n + '=' + d.ip[n]; }).concat(dvKeys(d.off).map(function (n) { return n + '=*'; }));
  return [d.mac, d.name, dvAll(d.acc) === 'mixed' ? d.acc : dvAll(d.acc), addr.join(',')].join('|');
}
/* changes of the lists kept here and not saved yet: port forwards, routes, devices */
P.unsaved(function () {
  var text = function (list) { return list.map(dvNorm).map(dvItem).join(';'); };
  return pfDirty || rtDirty || text(dvList) !== text(dvBase);
});
$('dv-save').addEventListener('click', function () {
  if (dvForm.pending()) return;
  var out = $('dv-msg'), list = dvList.map(dvNorm), body = new URLSearchParams(), err = dvCheck(list);
  if (err) {
    if (err.i < list.length) {
      var id = 'dv-r' + err.i + '-' + (err.f === 'mac' ? 'name' : err.f);
      if (err.f === 'ip' && !$(id)) {	/* more than one address: the field is in the row of its network */
        dvOpen[list[err.i].mac] = true; dvRender(); id += err.n;
      }
      return badField(out, $(id), err.text);
    }
    msg(out, err.text, 'bad');
    return;
  }
  body.set('ACTION', 'devices');
  body.set('LIST', list.map(dvItem).join(';'));
  return postOK('/system_apply.html', body).then(function () {
    list.forEach(function (d) { delete d.lost; });
    dvList = list; dvGone = {}; dvBase = list.map(dvNorm); state.devices = list.map(dvNorm); delete state.devices_space; dvRender();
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
    sel.id = 'acl-net' + n; sel.setAttribute('aria-describedby', 'acl-hint');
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
  if (nets.length && !(state.devices || []).some(function (d) { return (d.acc || '').indexOf('A') >= 0; })) { msg(out, 'Allow at least one device first: below, or Allow in the client list.', 'bad'); return; }
  body.set('ACTION', 'wifiaccess'); body.set('ALLOW_NETS', nets.join(','));
  return postOK('/system_apply.html', body).then(function () {
    state.allow_nets = nets;
    msg(out, nets.length ? 'Saved. Applied at once: network ' + nets.join(', ') + ' refuses the devices not allowed.' : 'Saved. Every network is open to everyone except the blocked devices.', 'good');
  }).then(null, function (err) { msg(out, err.message || 'Could not save.', 'bad'); });
});
/* Minimum signal per network: the menu of each network (net<n>-rssi) is saved with the networks (setup_apply, RSSI<n>);
 * the list kept here is sent back whole by the speed-limit save, so no network loses its value */
function rssiSaved() {
  var s = state.rssi_net || [], r = [], n;
  for (n = 0; n < NET_MAX; n++) r.push(+s[n] || 0);
  return r;
}
function rssiFill() {
  var saved = rssiSaved(), n, sel, i, v, opts;
  for (n = 1; n <= NET_MAX; n++) {
    sel = $('net' + n + '-rssi');
    opts = [0].concat(RSSI_STEPS);
    if (opts.indexOf(saved[n - 1]) < 0) opts.push(saved[n - 1]);
    sel.textContent = '';
    for (i = 0; i < opts.length; i++) {
      v = document.createElement('option');
      v.value = String(opts[i]);
      v.textContent = opts[i] ? opts[i] + ' dBm' : 'Off';
      sel.appendChild(v);
    }
    sel.value = String(saved[n - 1]);
  }
}
/* Client limits: the request carries the minimum signal list too (kept from the last read); only the
 * speed limits change here */
function clientLimits(rssi, dn, up, out, done) {
  var body = new URLSearchParams();
  body.set('ACTION', 'clientlimits'); body.set('RSSI', rssi.join(';')); body.set('DOWN', String(dn)); body.set('UP', String(up));
  /* it carries the signal list: not together with a save of the networks */
  limitsSending = true; $('climits-save').disabled = true; setupButton();
  return fin(postOK('/system_apply.html', body).then(function () {
    state.rssi_net = rssi.slice(); state.rate_down = +dn; state.rate_up = +up;
    msg(out, done, 'good');
  }).then(null, function (err) { msg(out, err.message || 'Could not save.', 'bad'); }), function () { limitsSending = false; $('climits-save').disabled = false; setupButton(); });
}
/* Enter saves the limit */
['cl-down', 'cl-up'].forEach(function (id) {
  $(id).addEventListener('keydown', function (e) { if (e.key === 'Enter') { e.preventDefault(); $('climits-save').click(); } });
});
$('climits-save').addEventListener('click', function () {
  var out = $('climits-msg'), dn = $('cl-down').value.trim() || '0', up = $('cl-up').value.trim() || '0';
  if (!/^\d{1,3}$/.test(dn) || +dn > 200) return badField(out, $('cl-down'), 'Speed limits: whole numbers from 0 (none) to 200 Mbps.');
  if (!/^\d{1,3}$/.test(up) || +up > 200) return badField(out, $('cl-up'), 'Speed limits: whole numbers from 0 (none) to 200 Mbps.');
  return clientLimits(rssiSaved(), +dn, +up, out, 'Saved and applied.' + (+dn || +up ? ' Limit per client: ↓ ' + (+dn ? +dn + ' Mbps' : 'none') + ', ↑ ' + (+up ? +up + ' Mbps' : 'none') + '.' : ' No speed limit.'));
});
return {fill: fillNetwork, show: null};
}};
}(typeof globalThis !== 'undefined' ? globalThis : window));
