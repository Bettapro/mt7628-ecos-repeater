/* Maintenance tab: firmware, log, diagnostics, backup and restore, restart and factory defaults.
 * Loaded by index.js the first time the tab is shown. ES5 only. */
(function (glob) {
'use strict';
(glob.lvwrMods = glob.lvwrMods || {}).maint = {api: 3, init: function (P) {
var $ = P.$, delay = P.delay, devUptime = P.devUptime, fetchState = P.fetchState, fin = P.fin;
var msg = P.msg, netError = P.netError, post = P.post, postOK = P.postOK, restartDone = P.restartDone;
var saveRestart = P.saveRestart, ask = P.ask;
var badField = P.badField, unbad = P.unbad, replyField = P.replyField;
var state = {};
P.watchState(function (s) { state = s; });
/* New versions: the browser reads them from the "firmware" branch of the repository, filled by
 * .github/workflows/publish-update.yml (the files of a GitHub release cannot be read by a page of
 * another site). latest.json: {"version": "3.6.36", "images": {"<board>": <bytes>}}. The downloaded
 * image takes the place of a chosen file: Check, Test in RAM and Install work on it as usual. */
var GH_RAW = 'https://raw.githubusercontent.com/Bettapro/mt7628-ecos-repeater/firmware/';
var GH_TAG = 'https://github.com/Bettapro/mt7628-ecos-repeater/releases/tag/v';
var found = null, got = null;	/* version offered {name, size, version}; image downloaded {name, size, blob} */
function newer(a, b) {	/* > 0: version a is newer than b */
  var x = a.split('.'), y = String(b).split('.'), i, d;
  for (i = 0; i < 3; i++) { d = (+x[i] || 0) - (+y[i] || 0); if (d) return d; }
  return 0;
}
function ghGet(name, ms) {
  return fetch(GH_RAW + name, {cache: 'no-store', credentials: 'omit', signal: AbortSignal.timeout(ms)}).then(function (r) {
    if (!r.ok) throw new Error(r.status === 404 ? 'not published' : 'HTTP ' + r.status);
    return r;
  });
}
function ghFail(what) {
  return function (err) {
    msg($('gh-msg'), what + (netError(err) ? ': GitHub did not answer. This browser needs Internet access.' : ': ' + err.message + '.'), 'bad');
  };
}
function ghOffer(o) {
  found = o;
  $('gh-get').hidden = $('gh-notes').hidden = !o;
  if (!o) return;
  $('gh-get').textContent = 'Download ' + o.version;
  $('gh-link').href = GH_TAG + o.version;
}
function ghCheck() {
  var out = $('gh-msg'), btn = $('gh-check');
  btn.disabled = true; ghOffer(null);
  msg(out, 'Asking GitHub…');
  return fin(ghGet('latest.json', 15000).then(function (r) { return r.json(); }).then(function (l) {
    var v = l && l.version, size = l && l.images && l.images[state.board], ram = +state.ram_run === 1, d;
    if (!/^\d+\.\d+\.\d+$/.test(v)) throw new Error('unexpected answer');
    d = newer(v, state.version);
    /* a version running in RAM is not installed yet: offered again */
    if (d < 0 || (!d && !ram)) return msg(out, 'No new version: this device runs ' + state.version + ', the latest published is ' + v + '.', 'good');
    if (!(size >= 192 && size <= 1048640)) throw new Error('version ' + v + ' has no image for this device');
    ghOffer({name: 'eCos_' + state.board + '_' + v + '.img', size: size, version: v});
    msg(out, d ? 'Version ' + v + ' is available. This device runs ' + state.version + '.' : 'Version ' + v + ' is running in RAM and is not installed.', 'warn');
  }).then(null, ghFail('Not checked')), function () { btn.disabled = false; });
}
function ghDownload() {
  var out = $('gh-msg'), o = found, btns = ['gh-check', 'gh-get'];
  function lock(on) { btns.forEach(function (id) { $(id).disabled = on; }); }
  if (!o) return;
  lock(true); got = null;
  msg(out, 'Downloading ' + o.name + '…');
  return fin(ghGet(o.name, 180000).then(function (r) { return r.blob(); }).then(function (b) {
    if (b.size !== o.size) throw new Error('the file is not complete');
    got = {name: o.name, size: b.size, blob: b};
    $('fw-file').value = '';
    msg(out, o.name + ' is ready. Use Test in RAM first, then Install: nothing was sent to the device yet.', 'good');
  }).then(null, ghFail('Not downloaded')), function () { lock(false); });
}
$('gh-check').addEventListener('click', ghCheck);
$('gh-get').addEventListener('click', ghDownload);
$('fw-file').addEventListener('change', function () {
  if (!got || !($('fw-file').files && $('fw-file').files[0])) return;
  got = null; msg($('gh-msg'), '');	/* the chosen file is used */
});
function firmware(action) {
  var out = $('fw-msg'), f = ($('fw-file').files && $('fw-file').files[0]) || got;
  unbad(out);
  if (!state.admin_password_set) return msg(out, 'Set an admin password first (System → Access).', 'bad');
  if (!f) return badField(out, $('fw-file'), 'Choose a firmware image (.img) or download the new version.');
  if (f.size < 192 || f.size > 1048640) return badField(out, $('fw-file'), 'This file is not a firmware image for this device.');
  if (action === 'install') return ask({risk: true, title: 'Install ' + f.name + ' to flash and restart?', text: 'Do not unplug the device during installation.',
    action: 'Install', from: $('fw-install')}, function () { return upload(action, f, out); });
  if (action === 'test') return ask({title: 'Run ' + f.name + ' in RAM?', text: 'A restart returns to the installed firmware.', action: 'Run in RAM', from: $('fw-test')},
    function () { return upload(action, f, out); });
  return upload(action, f, out);
}
function upload(action, f, out) {
  var body = new FormData(), sent = false, base, btns = ['fw-check', 'fw-test', 'fw-install'];
  body.append('firmware', f.blob || f, f.name);
  function lock(on) { btns.forEach(function (id) { $(id).disabled = on; }); }
  lock(true);
  msg(out, 'Uploading ' + f.name + '…');
  return P.busyWith(fin(devUptime().then(function (b) {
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
  }), function () { lock(false); }));
}
$('fw-check').addEventListener('click', function () { return firmware('check'); });
$('fw-test').addEventListener('click', function () { return firmware('test'); });
$('fw-install').addEventListener('click', function () { return firmware('install'); });

function system(action, question, btn, o) {
  var body = new URLSearchParams(); body.set('ACTION', action);
  question.from = btn;
  return ask(question, function () { return saveRestart($('system-msg'), btn, '/system_apply.html', body, o); });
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
  if (this.checked) { logLoad(); logTimer = setInterval(function () { if (!document.hidden && P.tab() === 'maintenance') logLoad(); }, 5000); }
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
  unbad(out);
  if (srv && !/^(\d{1,3}\.){3}\d{1,3}(:\d{1,5})?$/.test(srv)) return badField(out, $('log-server'), 'Server: an IPv4 address with an optional :port, or empty.');
  body.set('ACTION', 'log'); body.set('SERVER', srv);
  return postOK('/system_apply.html', body).then(function () {
    msg(out, srv ? 'Saved. Console lines now go to ' + srv + '.' : 'Saved. Remote syslog is off.', 'good');
  }).then(null, function (err) {
    var el = replyField(err.message, {SERVER: 'log-server'});
    if (el) return badField(out, el, err.message);
    msg(out, err.message || 'Could not save the server.', 'bad');
  });
});
$('reboot-mode').addEventListener('change', function () { $('reboot-time-box').hidden = this.value !== 'on'; });
$('reboot-save').addEventListener('click', function () {
  var out = $('reboot-msg'), body = new URLSearchParams(), on = $('reboot-mode').value === 'on', at = $('reboot-time').value;
  unbad(out);
  if (on && !/^([01]\d|2[0-3]):[0-5]\d$/.test(at)) return badField(out, $('reboot-time'), 'Time: HH:MM, for example 04:00.');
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
var traceBusy = false, traceRun = 0;	/* the run a late answer belongs to */
$('trace-run').addEventListener('click', function () {
  var out = $('diag-out'), host = $('diag-host').value.trim(), btn = this, ttl, dst = '', silent = 0, run;
  if (traceBusy) { traceBusy = false; return; }	/* second click: stop */
  if (host && !/^[A-Za-z0-9.-]{1,63}$/.test(host)) { out.hidden = false; out.textContent = 'Use an IPv4 address or a host name.'; return; }
  traceBusy = true; run = ++traceRun; btn.textContent = 'Stop'; $('diag-run').disabled = true;
  out.hidden = false; out.textContent = 'Traceroute to ' + (host || 'the main router') + '…';
  ttl = 1;
  function hop() {
    if (!(ttl <= 30 && traceBusy && run === traceRun)) return Promise.resolve();
    var body = new URLSearchParams();
    body.set('ACTION', 'trace'); body.set('HOST', host); body.set('TTL', String(ttl));
    return post('/system_apply.html', body, 10000).then(function (text) {
      if (run !== traceRun) return;
      if (!/^OK\n/.test(text)) throw new Error(text.replace(/^ERROR:\s*/, ''));
      var lines = text.split('\n'), f = (lines[2] || '').split(' ');
      if (ttl === 1) { dst = lines[1]; out.textContent = 'Traceroute to ' + (host || 'the main router') + (host && host !== dst ? ' (' + dst + ')' : '') + ', up to 30 hops'; }
      out.textContent += '\n' + (ttl < 10 ? ' ' : '') + ttl + '  ' + (f[1] === '*' ? '*' : f[1] + '  ' + rttText(+f[2]));
      silent = f[1] === '*' ? silent + 1 : 0;
      if (f[3] === '1') { out.textContent += '\nReached in ' + ttl + (ttl === 1 ? ' hop.' : ' hops.'); return; }
      if (silent >= 5) { out.textContent += '\nNo answer from 5 routers in a row: stopped (the destination or a router may ignore these requests).'; return; }
      ttl++;
      return hop();
    }).then(null, function (err) { if (run === traceRun) out.textContent += '\n' + (err.message || 'The request did not complete.'); });
  }
  return hop().then(function () {
    if (run !== traceRun) return;
    if (ttl > 30) out.textContent += '\nNot reached within 30 hops.';
    if (!traceBusy) out.textContent += '\nStopped.';
    traceBusy = false; btn.textContent = 'Traceroute'; $('diag-run').disabled = false;
  });
});
$('logging-save').addEventListener('click', function () {
  var out = $('logging-msg'), body = new URLSearchParams(), m = $('serial-quiet').value.trim(), lv = $('drv-log').value;
  unbad(out);
  if (!/^\d{1,3}$/.test(m) || +m > 120) return badField(out, $('serial-quiet'), 'Minutes must be a whole number from 0 to 120.');
  body.set('ACTION', 'logging'); body.set('SERIAL', String(+m)); body.set('DRIVER', lv);
  if (lv !== '3') return save();
  return ask({title: 'Save the Trace log level?', text: 'At Trace level the Wi-Fi driver writes the Wi-Fi passwords in clear text to the log.', action: 'Save Trace level', from: $('logging-save'), risk: true}, save);
  function save() {
  return postOK('/system_apply.html', body).then(function () {
    state.serial_quiet = +m; state.drv_log = +lv;
    msg(out, (+m ? 'Saved. The serial console goes quiet ' + m + ' min after the last key.' : 'Saved. The serial console is always active.') + ' Wi-Fi driver level ' + $('drv-log').selectedOptions[0].textContent.split(' —')[0] + '.', 'good');
  }).then(null, function (err) { msg(out, err.message || 'Could not save.', 'bad'); });
  }
});
$('backup').addEventListener('click', function () {
  var out = $('backup-msg');
  if (!state.admin_password_set) return msg(out, 'Set an admin password first (System → Access).', 'bad');
  return fetch('/config_backup.html?t=' + Date.now(), {cache: 'no-store', signal: AbortSignal.timeout(10000)}).then(function (r) { return r.text(); }).then(function (text) {
    if (!/^#PROFILE/.test(text)) throw new Error(text.replace(/^ERROR:\s*/, '') || 'Could not read the settings.');
    /* the closing line of CFG_backup_text: a cut answer does not have it; empty lines may follow */
    if (!/\n#END \d+\n+$/.test(text)) throw new Error('The settings file is incomplete: nothing was saved. Try again.');
    var a = document.createElement('a');
    a.href = URL.createObjectURL(new Blob([text], {type: 'text/plain'}));
    a.download = (state.device_name || 'extender') + '-settings.txt';
    document.body.appendChild(a); a.click(); a.remove();
    msg(out, 'Settings downloaded. Keep the file private: it contains passwords.', 'good');
  }).then(null, function (err) { msg(out, err.message || 'Could not download the settings.', 'bad'); });
});
$('restore').addEventListener('click', function () {
  var out = $('backup-msg'), f = ($('restore-file').files || [])[0];
  unbad(out);
  if (!state.admin_password_set) return msg(out, 'Set an admin password first (System → Access).', 'bad');
  if (!f) return badField(out, $('restore-file'), 'Choose a settings file first.');
  if (f.size > 32000) return badField(out, $('restore-file'), 'That file is too large to be a settings file.');
  return ask({risk: true, title: 'Replace the settings with “' + f.name + '” and restart the device?', text: 'The current settings are overwritten.',
    action: 'Restore', from: $('restore')}, function () { return restore(f, out); });
});
function restore(f, out) {
  var body = new FormData();
  body.append('config', f, f.name);
  /* the restored settings may change the network and the address: no automatic reload */
  return saveRestart(out, $('restore'), '/config_restore.html', body, {ms: 10000, text: 'Restored. Restarting…',
    moved: 'Reconnect with the restored settings in about one minute.', bad: 'The settings were probably not restored: reload this page and check.'});
}
$('counters-reset').addEventListener('click', function () {
  var out = $('system-msg'), body = new URLSearchParams();
  body.set('ACTION', 'counters');
  return ask({title: 'Reset the traffic counters?', text: 'The interface totals restart from zero, and the traffic history saved in this browser is cleared.', action: 'Reset counters', from: $('counters-reset'), risk: true}, function () {
  return postOK('/system_apply.html', body).then(function () {
    P.resetTraffic();	/* the totals restart: no rate from the old ones */
    msg(out, 'Traffic counters reset.', 'good');
  }).then(null, function (err) { msg(out, err.message || 'Could not reset the counters.', 'bad'); });
  });
});
$('reboot').addEventListener('click', function () { return system('reboot', {title: 'Restart the device now?', text: 'It is unreachable for about a minute.', action: 'Restart'}, $('reboot'), {text: 'Restarting…'}); });
$('factory').addEventListener('click', function () { return system('factory', {title: 'Erase all settings and restore factory defaults?', text: 'The device restarts with an open network named “Extender-<MAC>” and no admin password.', action: 'Erase and restart', risk: true}, $('factory'), {text: 'Restoring defaults…', moved: 'Reconnect to the “Extender-…” network in about one minute.'}); });

function fillMaint() {
  $('log-server').value = state.log_server || '';
  $('serial-quiet').value = String(+state.serial_quiet || 0);
  $('serial-state').textContent = +state.serial_quiet ? (state.serial_sleeping ? 'Now: quiet.' : 'Now: active.') : '';
  $('drv-log').value = String(state.drv_log >= 0 && state.drv_log <= 4 ? state.drv_log : 1);
  $('reboot-mode').value = state.reboot_at ? 'on' : 'off';
  $('uplink-wd').value = state.uplink_wd === '' || state.uplink_wd == null ? '10' : String(state.uplink_wd);
  if (!$('uplink-wd').value) $('uplink-wd').value = '10';
  $('reboot-time-box').hidden = !state.reboot_at;
  if (state.reboot_at) $('reboot-time').value = state.reboot_at;
}
return {fill: fillMaint, show: null};
}};
}(typeof globalThis !== 'undefined' ? globalThis : window));
