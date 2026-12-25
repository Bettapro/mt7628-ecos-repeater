/* VPN tab: WireGuard.
 * Loaded by index.js the first time the tab is shown. ES5 only. */
(function (glob) {
'use strict';
(glob.lvwrMods = glob.lvwrMods || {}).vpn = {api: 3, init: function (P) {
var $ = P.$, copyText = P.copyText, msg = P.msg, saveRestart = P.saveRestart;
var ask = P.ask;
var badField = P.badField, unbad = P.unbad;
/* the start of a device error -> the field it is about */
var DEVICE_ERR = [['address', 'wg-address'], ['peer public key ', 'wg-peer'], ['endpoint ', 'wg-endpoint'], ['port ', 'wg-port'],
  ['keepalive ', 'wg-keepalive'], ['preshared key ', 'wg-psk'], ['WATCHDOG ', 'wg-watchdog'], ['DNS ', 'wg-dns'],
  ['WSS path ', 'wg-wss-path'], ['WSS needs a path', 'wg-wss-path'], ['WSS TLS name ', 'wg-wss-name'],
  ['WSS key ', 'wg-wss-key'], ['WSS needs the server', 'wg-wss-key']];
var state = {};
P.watchState(function (s) { state = s; });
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
$('wg-psk-remove').addEventListener('change', function () { $('wg-psk').disabled = this.checked; });
$('wg-form').addEventListener('submit', function (e) {
  e.preventDefault();
  var out = $('wg-msg'), wg = state.wireguard || {};
  /* a field of the HTTPS transport cannot show its error while it is hidden */
  function bad(id, text) { return badField(out, /^wg-wss-/.test(id) && !$('wg-wss').checked ? null : $(id), text); }
  unbad(out);
  var en = $('wg-enabled').checked, addr = $('wg-address').value.trim(), peer = $('wg-peer').value.trim();
  var host = $('wg-endpoint').value.trim(), port = $('wg-port').value.trim(), ka = $('wg-keepalive').value.trim(), noPsk = $('wg-psk-remove').checked, psk = noPsk ? '' : $('wg-psk').value.trim();
  var key44 = /^[A-Za-z0-9+\/]{43}=$/;
  if (addr && !/^(\d{1,3}\.){3}\d{1,3}\/\d{1,2}$/.test(addr)) return bad('wg-address', 'Tunnel address: IPv4/prefix, for example 10.8.0.30/24.');
  if (peer && !key44.test(peer)) return bad('wg-peer', 'Server public key: 44 base64 characters ending in “=”.');
  if (host && !/^[A-Za-z0-9.-]{1,63}$/.test(host)) return bad('wg-endpoint', 'Server endpoint: a host name or IPv4 address.');
  if (!/^\d{1,5}$/.test(port) || +port < 1 || +port > 65535) return bad('wg-port', 'Server port: 1–65535.');
  if (!/^\d{1,4}$/.test(ka) || +ka > 3600) return bad('wg-keepalive', 'Keepalive: 0–3600 seconds.');
  if (psk && !key44.test(psk)) return bad('wg-psk', 'Preshared key: 44 base64 characters ending in “=”.');
  var dns = $('wg-dns').value.trim(), wd = $('wg-watchdog').value.trim() || '0';
  if (!/^\d{1,4}$/.test(wd) || (+wd !== 0 && (+wd < 5 || +wd > 1440))) return bad('wg-watchdog', 'Watchdog: 0 (off) or 5–1440 minutes.');
  if (dns && !/^(\d{1,3}\.){3}\d{1,3}$/.test(dns)) return bad('wg-dns', 'DNS: an IPv4 address, for example 1.1.1.1.');
  if (en && (!addr || !peer || !host)) return bad(!addr ? 'wg-address' : !peer ? 'wg-peer' : 'wg-endpoint', 'Enter the tunnel address, server public key and endpoint to enable WireGuard.');
  if (en && !state.admin_password_set) return msg(out, 'Set an admin password first (System → Access).', 'bad');
  var wss = $('wg-wss').checked, wpath = $('wg-wss-path').value.trim(), wname = $('wg-wss-name').value.trim(), wkey = $('wg-wss-key').value.trim().toLowerCase();
  if (wss && !/^\/[!-~]{0,94}$/.test(wpath)) return bad('wg-wss-path', 'WebSocket path: starts with “/”, no spaces.');
  if (wname && !/^[A-Za-z0-9.-]{1,63}$/.test(wname)) return bad('wg-wss-name', 'TLS name: a host name.');
  if ((wss || wkey) && !/^[0-9a-f]{64}$/.test(wkey)) return bad('wg-wss-key', 'Server TLS key: 64 hex characters.');
  var body = new URLSearchParams();
  body.set('ENABLED', en ? '1' : '0'); body.set('ADDRESS', addr); body.set('PEER_PUBLIC_KEY', peer);
  body.set('ENDPOINT', host); body.set('PORT', port); body.set('KEEPALIVE', ka);
  body.set('PRESHARED_KEY', psk || (wg.preshared_key_set && !noPsk ? 'keep' : ''));
  body.set('TRANSPORT', wss ? 'wss' : 'udp');
  if (wss || wpath) body.set('WSS_PATH', wpath);
  body.set('WSS_NAME', wname); body.set('WSS_KEY', wkey);
  body.set('DNS', dns || '1.1.1.1');
  body.set('WATCHDOG', String(+wd));
  /* networks sent through the tunnel have no Internet while it is off: saved, but said first */
  var cut = [];
  if (!en) (state.networks || []).forEach(function (x, i) {
    /* network 1 is one of them only as a NAT network of the bridged layouts */
    if (x.enabled && x.type === 'nat' && x.via === 'wg' && x.internet !== 0 && (i || /^(ap|repeater)$/.test(state.mode))) cut.push((i + 1) + (x.ssid ? ' (' + x.ssid + ')' : ''));
  });
  var warn = cut.length ? 'Warning: without WireGuard, network ' + cut.join(', network ') + ' will have no Internet: it is set to go through it. ' : '';
  return ask({title: 'Save the WireGuard settings?', text: warn + 'The device restarts to apply them.', action: 'Save and restart', from: $('wg-save')}, function () { return saveRestart(out, $('wg-save'), '/wg_apply.html', body, {text: 'Saved. Restarting…', after: function () { $('wg-psk').value = ''; }, failed: function (text) {
    DEVICE_ERR.some(function (d) {
      if (String(text).indexOf(d[0]) !== 0) return false;
      bad(d[1], text);
      return true;
    });
  }}); });
});

function fillVpn() {
  var wg = state.wireguard || {};
  $('wg-enabled').checked = !!wg.enabled;
  $('wg-address').value = wg.address || '';
  $('wg-peer').value = wg.peer_public_key || '';
  $('wg-endpoint').value = wg.endpoint || '';
  $('wg-port').value = String(wg.port || 51820);
  $('wg-keepalive').value = String(wg.keepalive != null && wg.port ? wg.keepalive : 25);
  $('wg-psk-remove-box').hidden = !wg.preshared_key_set;
  $('wg-psk-remove').checked = $('wg-psk').disabled = false;
  $('wg-wss').checked = wg.transport === 'wss';
  $('wg-wss-path').value = wg.wss_path || '/wstunnel/events';
  $('wg-wss-name').value = wg.wss_name || '';
  $('wg-wss-key').value = wg.wss_key || '';
  $('wg-wss-fields').hidden = !$('wg-wss').checked;
  $('wg-dns').value = wg.dns || '1.1.1.1';
  $('wg-watchdog').value = String(wg.watchdog || 0);
}
return {fill: fillVpn, show: null};
}};
}(typeof globalThis !== 'undefined' ? globalThis : window));
