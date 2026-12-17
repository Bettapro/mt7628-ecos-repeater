/* VPN tab: WireGuard.
 * Loaded by index.js the first time the tab is shown. ES5 only. */
(function (glob) {
'use strict';
(glob.lvwrMods = glob.lvwrMods || {}).vpn = {api: 1, init: function (P) {
var $ = P.$, copyText = P.copyText, msg = P.msg, saveRestart = P.saveRestart;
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

function fillVpn() {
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
}
return {fill: fillVpn, show: null};
}};
}(typeof globalThis !== 'undefined' ? globalThis : window));
