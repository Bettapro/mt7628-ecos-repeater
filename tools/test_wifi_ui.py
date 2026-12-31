#!/usr/bin/env python3
"""Validate Wi-Fi API behavior and browser form logic without hardware.

--only NAME (repeatable, or comma separated) builds and runs only the host programs of the named groups,
for quick iterations. The assertions on the sources always run. Without --only everything runs.

The groups run in parallel, one process per group (--jobs, at most 8 and no more than the cores);
--jobs 1 runs everything in this process, one group after the other. A parallel run prints the lines
of the source assertions once, then the output of each group, and stops at the first failed group.
"""
from pathlib import Path
from html.parser import HTMLParser
from collections import Counter
from concurrent.futures import ThreadPoolExecutor, as_completed
import argparse
import json
import os
import re
import subprocess
import sys
import tempfile
import urllib.parse

# one group per host test: its gcc build and run, or its Node script (wifi_ui has both)
GROUPS = (
    'wifi_ui', 'firewall_ui', 'ui_layout', 'js_scope', 'flash_policy', 'ramboot_blank', 'ramboot_busy', 'ramboot_cal', 'ramboot_name', 'restart_area', 'dhcp', 'wg', 'mdns',
    'logbuf', 'restart_reason', 'cfg_secret', 'wpa_fail', 'sched', 'led_func', 'btn_func', 'wifi_acl', 'rssi',
    'cmd_boot', 'seed_renew', 'telnet_auth', 'telnet_write', 'net_extra', 'fw_rules', 'port_fwd', 'port_fwd_nat', 'static_rt', 'group', 'cfg_restore', 'bufsnap',
    'cfg_state', 'cfg_list', 'cfg_names', 'http_api', 'http_unescape', 'wg_time', 'sntp_budget', 'time_server', 'httpd_date', 'httpd_mime', 'httpd_pend', 'httpd_deadline', 'tcp_orphan', 'diag',
    'rt_ecos', 'pbkdf2', 'auth_host', 'http_post', 'http_request', 'dhcpc_lease', 'dhcpc_link', 'health_peak', 'health_brief', 'health_flow',
    'health_event', 'health_trial', 'mbuf_cluster', 'client_watch', 'dhcps_send', 'dhcps_dns', 'dhcpd_msg', 'dhcps_assign', 'dhcps_decline', 'dhcps_pool', 'client_totals', 'wg_loop', 'ipv4_strict', 'txd_diag', 'nat_rl', 'ps_fifo', 'ba_reorder', 'apcli_link', 'apcli_auto', 'apcli_state', 'apcli_profile', 'rept_age', 'rept_retry', 'rept_index', 'dialup',
    'smoke', 'health_diag', 'devproxy', 'dump', 'image_check',
    'cfg_save', 'reboot_guard', 'cpuload', 'lst', 'login_limit', 'group_cmd', 'group_clients', 'group_restart', 'group_wait', 'group_pull', 'wlan_profile', 'fcrecheck', 'group_member', 'minify_web', 'mcgate', 'mat_table', 'wifi_bounds', 'frame_bounds', 'uplink_group', 'ap_forward', 'dhcpd_offer', 'dhcpd_init', 'bridge_loop', 'dns_relay', 'nat_alg', 'console_list', 'phy_recover', 'site_survey', 'ws_frame', 'httpd_reconf',
    'uapsd_eosp', 'arp_hold', 'ip_reass', 'lan_rescue',
    'bcn_stall', 'psm_flag', 'dhcpc_uplink', 'ip_forward', 'net_rt_flush', 'ip_output', 'ifp_name', 'tls_close', 'page_gzip', 'net_task',
    'lan_conflict', 'nat_age', 'dhcp_lease', 'lvwr_swq', 'wpa_hs', 'uplink_key', 'assoc_dup', 'uplink_rejoin',
    'entropy', 'seed_save', 'dot1x',
)
MAX_JOBS = 8
args = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
args.add_argument('--only', action='append', metavar='NAME', help='run only these groups: ' + ', '.join(GROUPS))
args.add_argument('--jobs', '-j', type=int, default=MAX_JOBS, metavar='N',
                  help='groups run at once (at most %d and the number of cores); 1: sequential' % MAX_JOBS)
# worker of a parallel run: the source assertions alone, without any host program
args.add_argument('--no-host', action='store_true', help=argparse.SUPPRESS)
options = args.parse_args()
if options.jobs < 1:
    args.error('--jobs must be at least 1')
only = options.only
if only is not None:
    only = {name for value in only for name in value.split(',')}
    if only - set(GROUPS):
        sys.exit('unknown group: ' + ', '.join(sorted(repr(n) for n in only - set(GROUPS)))
                 + '\nvalid groups: ' + ', '.join(GROUPS))


def partial_run(names, skipped_count):
    return (f'PARTIAL RUN, not a full verification: only {", ".join(sorted(names))}; {skipped_count} of {len(GROUPS)} groups '
            'skipped (the PASS lines above do not mean that their host programs ran)')


def worker(worker_args):
    """This script run again, sequentially, with its whole output captured in order."""
    return subprocess.run([sys.executable, str(Path(__file__).resolve()), '--jobs', '1'] + worker_args,
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=dict(os.environ, PYTHONUNBUFFERED='1'))


def fail(what, result):
    sys.stdout.buffer.write(result.stdout)
    sys.stdout.flush()
    sys.exit(f'FAIL: {what} (exit code {result.returncode}), output above')


def lines_of(result):
    """The output lines of a worker, without those that only say what it was told to skip."""
    return [line for line in result.stdout.splitlines(keepends=True)
            if not line.startswith(b'PARTIAL RUN') and not (line.startswith(b'SKIP: ') and b'(group not selected)' in line)]


def run_parallel(names, jobs):
    # first, alone: a failed source assertion would otherwise be reported as the failure of some group
    base = worker(['--no-host'])
    if base.returncode:
        fail('source assertions', base)
    common = lines_of(base)
    results = {}
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        futures = {pool.submit(worker, ['--only', name]): name for name in names}
        for future in as_completed(futures):
            result = future.result()
            if result.returncode:
                pool.shutdown(cancel_futures=True)
                fail(f'group {futures[future]}', result)
            results[futures[future]] = result
    sys.stdout.buffer.write(b''.join(common))
    for name in names:
        # every worker repeats the lines of the source assertions: keep what the group added
        repeated = Counter(common)
        own = []
        for line in lines_of(results[name]):
            if repeated[line]:
                repeated[line] -= 1
            else:
                own.append(line)
        if own:
            sys.stdout.buffer.write(f'== {name}\n'.encode() + b''.join(own))
    sys.stdout.flush()


cores = len(os.sched_getaffinity(0)) if hasattr(os, 'sched_getaffinity') else os.cpu_count() or 1
jobs = min(options.jobs, cores, MAX_JOBS)
names = [group for group in GROUPS if only is None or group in only]
if options.no_host:
    only = set()
elif jobs > 1 and len(names) > 1:
    run_parallel(names, jobs)
    if only is not None:
        print(partial_run(only, len(GROUPS) - len(names)))
    sys.exit(0)
reached = set()
skipped = set()


def selected(group):
    assert group in GROUPS, f'group {group} is missing from GROUPS'
    reached.add(group)
    if only is None or group in only:
        return True
    skipped.add(group)
    return False


def run(group, command, **options):
    """subprocess.run for a command of a test group: nothing happens when the group is not selected."""
    if selected(group):
        return subprocess.run(command, **options)



repo = Path(__file__).resolve().parents[1]
web = repo / 'ra305x_ap_adv/ra305x_router/websrc/web'
# the tab modules, loaded by index.js the first time their tab is shown
modules = ('network.js', 'vpn.js', 'system.js', 'maint.js')
# every page the server sends must stay below LVWR_ZWEB_PAGE_MAX (192 KB): over it the server answers 500 and tools/build.sh stops
for page_file in sorted(p for p in web.rglob('*') if p.is_file()):
    assert page_file.stat().st_size < 196608, f'{page_file.name} is {page_file.stat().st_size} bytes: must stay below LVWR_ZWEB_PAGE_MAX (196608)'
source = (repo / 'ra305x_ap_adv/ra305x_router/websrc/cgi/cgi_v2/cgi_api.c').read_bytes().decode('latin1')
start = source.index('/* English AP/repeater UI.')
end = source.index('\nstatic int wifi_ui_restart(void)\n{', start)
implementation = source[start:end]
admin_start = source.index('/* Printable ASCII, no spaces or colons')
admin_end = source.index('/* Site survey as JSON', admin_start)
implementation += '\n' + source[admin_start:admin_end]
lines_start = source.index('/* POST bodies with one item per line')
lines_end = source.index('/* ---------------- port forwarding', lines_start)
routes_start = source.index('static int rt_apply_line(')
routes_end = source.index('/* ---------------- group of nodes', routes_start)
implementation += '\n' + source[lines_start:lines_end] + '\n' + source[routes_start:routes_end]
# the devices handlers (ACTION=devices, client, wifiaccess): their own functions, tested through the harness
dev_start = source.index('/* Devices list (init/wifi_acl.c), saved and applied at once')
dev_end = source.index('void CGI_system_apply(http_req *req)\n{', dev_start)
implementation += '\n' + source[dev_start:dev_end]
# the actions of system_apply that write several settings: pieces of its chain, in a function of their own
# (32-bit masks as on the device)
sys_name = source.index('    } else if (action && !strcmp(action,"name")) {', dev_end)
sys_log = source.index('    } else if (action && !strcmp(action,"log")) {', sys_name)
sys_logging = source.index('    } else if (action && !strcmp(action,"logging")) {', sys_log)
sys_end = source.index('    } else if (action && !strcmp(action,"uplink_wd")) {', sys_logging)
sys_rescue = source.index('    } else if (action && !strcmp(action,"rescue")) {', sys_end)
sys_client = source.index('    } else if (action && !strcmp(action,"client")) {', sys_rescue)
sys_led = source.index('    } else if (action && !strcmp(action,"led")) {', sys_client)
sys_last = source.index('    } else\n', source.index('    } else if (action && !strcmp(action,"button")) {', sys_led))
implementation += ('\n#include <time_server.h>\nstatic void sys_actions(http_req *req)\n{\n    char *action = WEB_query(req,"ACTION");\n    if (!action) {\n'
                   + source[sys_name:sys_log] + source[sys_logging:sys_end].replace('unsigned long m, inv;', 'unsigned int m, inv;')
                   + source[sys_rescue:sys_client] + source[sys_led:sys_last] + '    }\n}\n')
# the traffic and forwarding rules: only the handlers that save them
for rules_begin in ('void CGI_fw_apply(http_req *req)\n{', 'static int pf_apply_line(', 'void CGI_port_fwd_apply(http_req *req)\n{'):
    rules_at = source.index(rules_begin)
    implementation += '\n' + source[rules_at:source.index('\n}\n', rules_at) + 3]
backup_at = source.index('void CGI_config_backup(http_req *req)\n{')
implementation += '\n' + source[backup_at:source.index('\n}\n', backup_at) + 3]
state_start = source.index('static void device_state_interfaces(http_req *req)')
implementation += '\n' + source[state_start:source.index('\n}\n', state_start) + 3]
constants = sorted(set(re.findall(r'\bCFG_[A-Za-z0-9_]+', implementation)) - {'CFG_get_str', 'CFG_get_strn', 'CFG_set_str', 'CFG_commit', 'CFG_NO_EVENT', 'CFG_save_user', 'CFG_telnet_allowed', 'CFG_del', 'CFG_revision', 'CFG_backup_text'})
defines = '#define CFG_NO_EVENT 999\n' + ''.join(f'#define {name} {i+1}\n' for i, name in enumerate(constants))
harness = (repo / 'tools/wifi_ui_test.c').read_text()
pool_parse = (repo / 'ra305x_ap_adv/ra305x_router/init/net_extra.c').read_bytes().decode('latin1').replace('\r\n', '\n')
rescue_net = re.search(r'^static const int ip_ids\[.*?;\n', pool_parse, re.M).group(0) + re.search(r'^int net_extra_rescue_net_in\(.*?\n\}\n', pool_parse, re.S | re.M).group(0)
net_dns = f'#include "{repo}/ra305x_ap_adv/ra305x_router/include/net_extra.h"\n' + ''.join(re.search(rf'^{sig}\(.*?\n\}}\n', pool_parse, re.S | re.M).group(0) for sig in (
    'static int has', 'int net_extra_wg_parse', 'int net_extra_dns_parse', 'static int in_range', r'const char \*net_extra_dns_refused'))
pool_parse = re.search(r'^int net_extra_pool_parse\(.*?\n\}\n', pool_parse, re.S | re.M).group(0)
# the request structure and request_init of the web server
web_h = (repo / 'ra305x_ap_adv/ra305x_router/httpd/include/http_proc.h').read_bytes().decode('latin1').replace('\r\n', '\n')
web_c = (repo / 'ra305x_ap_adv/ra305x_router/httpd/src/httpd.c').read_bytes().decode('latin1').replace('\r\n', '\n')
web_types = web_h[web_h.index('#define METHOD_GET 1'):web_h.index('struct listen_sock{')]
web_init = re.search(r'^static void request_init\(http_req \*req\)\n\{.*?^\}\n', web_c, re.S | re.M).group(0)
harness = harness.replace('/* HTTP_REQ */', web_types + web_init)
harness = defines + harness.replace('/* IMPLEMENTATION */', implementation).replace('/* RESCUE_NET */', rescue_net).replace('/* POOL_PARSE */', '#include <ipv4_strict.h>\n' + pool_parse + net_dns)
with tempfile.TemporaryDirectory(prefix='tomada-wifi-tests-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_text(harness)
    run('wifi_ui', ['gcc', '-std=gnu99', '-Werror=implicit-function-declaration', f'-I{repo}/ra305x_ap_adv/ra305x_router/init', f'-I{repo}/ra305x_ap_adv/ra305x_router/include', str(cfile), '-o', str(binary)], check=True)
    run('wifi_ui', [str(binary)], check=True)
run('wifi_ui', ['node', str(repo / 'tools/wifi_ui_test.js'), str(web / 'index.html')], check=True)
run('wifi_ui', ['node', str(repo / 'tools/qr_test.js'), str(web)], check=True)
run('firewall_ui', ['node', str(repo / 'tools/firewall_ui_test.js'), str(web / 'index.html')], check=True)
run('minify_web', [sys.executable, str(repo / 'tools/minify_web_test.py')], check=True)
run('ui_layout', ['node', str(repo / 'tools/ui_layout_test.js'), str(web)], check=True)
# a name left behind in the other file by the split of index.js is a ReferenceError only when the code runs: find them by parsing
run('js_scope', ['node', '--expose-internals', str(repo / 'tools/js_scope_check.js'), '--self-test'], check=True)
run('js_scope', ['node', '--expose-internals', str(repo / 'tools/js_scope_check.js'), '--core', str(web / 'index.js')]
               + [str(web / n) for n in ('index.js', 'firewall.js', 'group.js', 'qr.js') + modules], check=True)

class FormParser(HTMLParser):
    def __init__(self):
        super().__init__()
        self.ids = set()
        self.modes = set()
    def handle_starttag(self, tag, attrs):
        attrs = dict(attrs)
        if 'id' in attrs:
            self.ids.add(attrs['id'])
        if tag == 'input' and attrs.get('name') == 'UPLINK':
            self.modes.add(attrs.get('value'))

page = (web / 'index.html').read_text(encoding='utf-8')
parser = FormParser()
parser.feed(page)
# the main page is split: markup (index.html), style (index.css), code (index.js, and
# firewall.js, group.js and the tab modules loaded by index.js on the first opening of the Traffic rules pane
# and of the Group tab)
parts = {name: (web / name).read_text(encoding='utf-8') for name in ('index.html', 'index.css', 'index.js', 'firewall.js', 'group.js') + modules}
js_all = ''.join(parts[n] for n in ('index.js', 'firewall.js', 'group.js') + modules)
# every question goes through the page's dialog (ask in index.js), which alone falls back to the browser's boxes
browser_ask = re.compile(r'(?<![\w$])(?:(?:window|glob)\s*\.\s*(?:confirm|prompt)\b|(?<![.\'"])(?:confirm|prompt)\s*\()')
ask_fn = re.search(r'^function ask\(o, yes, no\) \{.*?^\}', parts['index.js'], re.S | re.M).group(0)
assert len(browser_ask.findall(ask_fn)) == 2 and not browser_ask.search(js_all.replace(ask_fn, '')), 'window.confirm/prompt only as the fallback of ask()'
assert '<script' not in page.replace('<script src="/index.js"></script>', ''), 'no inline script in index.html'
assert '<style' not in page and '<link rel="stylesheet" href="/index.css">' in page
assert re.search(r'<script src="/index.js"></script>\s*</body>\s*</html>\s*$', page), 'index.js runs at the end of body, after the markup'
assert "s.src = '/firewall.js'" in parts['index.js'] and 'firewall.js' not in page, 'firewall.js is loaded only by the Traffic rules pane'
assert "s.src = '/group.js'" in parts['index.js'] and 'group.js' not in page, 'group.js is loaded only by the Group tab'
# the tab modules: one file per tab, loaded by index.js (s.src = '/' + n + '.js') the first time the tab is shown, never named in the page
assert "s.src = '/' + n + '.js'" in parts['index.js'] and not any(m in page for m in modules), 'the tab modules are loaded only by index.js'
assert page.count('<script') == 1, 'index.js is the only script tag of the page'
tab_mod = re.search(r'\bTAB_MOD = \{([^}]*)\}', parts['index.js'])
assert tab_mod and dict(re.findall(r"(\w+): '(\w+)'", tab_mod.group(1))) == {'network': 'network', 'vpn': 'vpn', 'system': 'system', 'maintenance': 'maint'}, 'TAB_MOD: one module per tab (not Status, Group)'
assert re.search(r'\bUI_API = 3\b', parts['index.js']) and 'modOpen();' in parts['index.js'], 'the core knows the module API version and opens modules'
assert re.search(r'<p id="mod-msg" class="msg"[^>]*role="status"></p>', page), '#mod-msg: Loading and load errors of a tab module'
for m in modules:
    stem = m[:-3]
    assert re.search(r"\.lvwrMods = glob\.lvwrMods \|\| \{\}\)\.%s = \{api: 3, init: function \(P\)" % stem, parts[m]), f'{m}: registers glob.lvwrMods.{stem} = {{api: 3, init(P)}}'
    assert "'use strict'" in parts[m] and 'index.js' in parts[m], f'{m}: strict mode, header names the loader'
    assert not re.search(r'\bTAB_MOD\b|\bmodOpen\b', parts[m]), f'{m}: the loader stays in the core'
assert not (web / 'firewall.html').exists(), 'the traffic rules are a pane of the Network tab of the main page'
# tabs and cards: no Security or Wireless tab; every card a collapsible pane titled by its h2;
# Access first in System; Uplink and Wi-Fi networks one card with a single submit
assert re.findall(r'data-tab="([^"]+)"', page) == ['status', 'network', 'vpn', 'group', 'maintenance', 'system']
assert page.count('<details class="pane"') == page.count('<summary><h2 id="h-')
# the page reads new versions where the workflow publishes them, and names the images as the release does
publish_yml = (repo / '.github/workflows/publish-update.yml').read_text(encoding='utf-8')
assert "/firmware/';" in parts['maint.js'] and '--force "$URL" firmware' in publish_yml, 'branch of the published images'
assert "'eCos_' + state.board + '_' + v + '.img'" in parts['maint.js'] and 'mv eCos_root.img "eCos_${{ matrix.board }}_${VER}.img"' in (repo / '.github/workflows/release.yml').read_text(encoding='utf-8'), 'image name'
assert set(re.findall(r'- board: (\S+)', (repo / '.github/workflows/release.yml').read_text(encoding='utf-8'))) == set(re.findall(r'#define BOARD_NAME\s+"([^"]+)"', (repo / 'ra305x_ap_adv/ra305x_router/include/board_profile.h').read_text())), 'boards of the release = boards of the firmware'
assert '<section' not in page and re.findall(r'<details class="pane" open aria-labelledby="([^"]+)"', page) == ['h-status', 'h-uplink', 'h-grp-peers'], 'Overview, connection and group devices: panes open in the markup'
tab_system = page[page.index('id="tab-system"'):]
assert re.findall(r'<h2 id="([^"]+)"', tab_system) == ['h-admin', 'h-token', 'h-telnet', 'h-name', 'h-led', 'h-btn', 'h-startup']
tab_group = page[page.index('id="tab-group"'):page.index('id="tab-maint"')]
assert re.findall(r'<h2 id="([^"]+)"', tab_group) == ['h-grp-peers', 'h-grp-share', 'h-group'], 'Group tab: devices, shared settings, role'
form = page[page.index('<form id="setup-form"'):]
form = form[:form.index('</form>')]
assert 'id="h-internet"' not in form and 'id="h-networks"' in form and '<h3>Uplink</h3>' in form and '<h3>Wi-Fi networks</h3>' in form and form.count('type="submit"') == 1
assert 'form="setup-form"' not in page and 'wifi-form' not in page + js_all
assert 'details.pane>summary' in parts['index.css'] and 'prefers-color-scheme:dark' in parts['index.css']
# 3.6.22 UI (websrc/web/index.css): tab ring only for the keyboard, no empty message gap on desktop, tab bar rule
css = parts['index.css']
assert 'nav.tabs button:focus:not(:focus-visible){outline:none}' in css, 'tab ring only for the keyboard'
assert '#mod-msg:empty{min-height:0;margin:0}' in css, 'empty message slot removed on desktop'
assert 'box-shadow:inset 0 -1px 0 var(--line)' in css, 'active tab keeps the line under the tab bar'
# Last-Modified of the pages is the real UTC build time (both copies of webcomp.sh)
for p in ('webpages/webcomp.sh', 'websrc/scripts/webcomp.sh'):
    assert '28800' not in (repo / 'ra305x_ap_adv/ra305x_router' / p).read_text(errors='replace'), 'Last-Modified is the real UTC build time: ' + p
# BS055: a change to the page compiler scripts must regenerate the pages; the host tool binary is not tracked
for p in ('webpages/Makefile', 'websrc/scripts/Makefile'):
    mk = (repo / 'ra305x_ap_adv/ra305x_router' / p).read_text()
    assert re.search(r'^web_c/web_c\.o:[^\n]*\bwebcomp\.sh\b[^\n]*\bwebcomp_sin\.c\b', mk, re.M), 'web_c.o depends on webcomp.sh and webcomp_sin.c: ' + p
    assert re.search(r'^webcomp_sin: webcomp_sin\.c', mk, re.M), 'webcomp_sin is rebuilt when its source changes: ' + p
for f in ('webcomp.sh', 'webcomp_sin.c', 'Makefile', 'web.cfg'):
    assert (repo / 'ra305x_ap_adv/ra305x_router/webpages' / f).read_bytes() == (repo / 'ra305x_ap_adv/ra305x_router/websrc/scripts' / f).read_bytes(), 'webpages copy equals websrc/scripts: ' + f
assert re.search(r'^ra305x_ap_adv/ra305x_router/webpages/webcomp_sin$', (repo / '.gitignore').read_text(), re.M), 'webcomp_sin binary is ignored'
assert 'else make -C ra305x_router webpages && make -C ra305x_router ;' in (repo / 'ra305x_ap_adv/Makefile').read_text(), 'an incremental build regenerates CGI, pages and scripts'
assert 'cmp -s' in (repo / 'ra305x_ap_adv/ra305x_router/config/ap_router/Makefile').read_text(), 'scripts are copied by content'
script = js_all
js_ids = {i for i in re.findall(r"\$\('([^']+)'\)", script) if not i.endswith('-') and not re.match(r'net\d-', i)}  # netN-* are built by the script
assert js_ids <= parser.ids, js_ids - parser.ids
assert parser.modes == {'cable', 'wifi'}
assert 'lang="en"' in page and not re.search('[\u3400-\u9fff]', page)
assert '<link rel="alternate" type="text/plain" href="/llms.txt"' in page.split('</head>')[0] and (web / 'llms.txt').is_file() and not (web / 'agent_api.txt').exists()
assert '<title>MT7628KN Wi-Fi Extender</title>' in page and 'Smart Plug' not in page
assert 'agent_api' not in page, 'the page announces only /llms.txt'
prof = (repo / 'ra305x_ap_adv/ra305x_router/cfg/cfg_prof.c').read_bytes().decode('latin1')
reset = prof[prof.index('void CFG_reset_default()'):]
reset = reset[:reset.index('\n}\n')]
assert '_KEY' not in reset, 'factory reset must erase the WireGuard device key, not carry it over'
llms = (web / 'llms.txt').read_text()
assert '## API reference' in llms and 'agent_api' not in llms, 'one file for agents: guide and API reference'
web_cfg = (repo / 'ra305x_ap_adv/ra305x_router/websrc/scripts/web.cfg').read_text()
cache = re.search(r'^CACHE=(.*)$', web_cfg, re.M).group(1).split()
no_auth = re.search(r'^NO_AUTH=(.*)$', web_cfg, re.M).group(1).split()
assert '*.js' in no_auth and '*.css' in no_auth, 'the page code and style load without a password (no settings in them)'
# the saved password of one network (eye and QR code buttons): behind the password, never stored, never logged,
# and only the seven network keys
key_src = (repo / 'ra305x_ap_adv/ra305x_router/websrc/cgi/cgi_v2/cgi_api.c').read_bytes().decode('latin1')
key_cgi = key_src[key_src.index('void CGI_wifi_key(http_req *req)'):]
key_cgi = key_cgi[:key_cgi.index('\n}\n')]
assert 'diag_printf' not in key_cgi and 'SysLog' not in key_cgi and re.findall(r'CFG_get_strn?\((\w+)', key_cgi) == ['CFG_SYS_ADMPASS', 'CFG_WLN_AuthMode', 'net_key_ids', 'CFG_WLN_HideSSID', 'net_ssid_ids'], 'wifi_key: what it reads and no log'
assert (web / 'wifi_key.html').read_text() == '<% CGI_WIFI_KEY(); %>' and not any(__import__('fnmatch').fnmatch('wifi_key.html', p) for p in no_auth)
assert re.search(r'if \(!strcmp\(req->file, "wifi_key\.html"\)\)\s+strcpy\(extra, "Cache-Control: no-store"\);', (repo / 'ra305x_ap_adv/ra305x_router/httpd/src/httpd.c').read_bytes().decode('latin1')), 'wifi_key: no-store'
assert 'qr.js' in cache and 'qr.js' in re.search(r'^GZIP=(.*)$', web_cfg, re.M).group(1).split()
assert not re.search(r'https?://(?!www\.w3\.org/2000/svg)|fetch\(|XMLHttpRequest', (web / 'qr.js').read_text()), 'the QR generator asks nobody'
for name, text in parts.items():
    assert '<%' not in text, f'{name} is static (cached, revalidated): the state comes from /wifi_state.html'
    assert name in cache, f'{name} in the CACHE list'
    assert len(text.encode()) < 196608, f'{name} must stay below LVWR_ZWEB_PAGE_MAX'
    assert not re.search('[\u3400-\u9fff]', text), f'{name}: English interface'
assert 'firewall.html' not in cache
for endpoint in ('wifi_state', 'wifi_apply', 'wifi_scan', 'admin_apply', 'system_apply', 'wg_apply', 'startup_apply', 'networks_apply', 'firmware_apply', 'setup_apply', 'config_backup', 'config_restore', 'log', 'port_fwd', 'port_fwd_apply', 'routes', 'routes_apply'):
    assert (web / f'{endpoint}.html').is_file(), endpoint
assert not (web / 'factorySetting.html').exists()
assert 'WG_KEY' not in source, 'the web interface must never read the WireGuard device private key'
assert not (web / 'ntun_apply.html').exists()
cfg = (repo / 'ra305x_ap_adv/ra305x_router/webpages/web.cfg').read_text()
assert 'llms.txt' in cfg and 'agent_api' not in cfg
print('PASS: HTML form wiring, English interface and local agent instructions')

# Exercise the actual installer against a NOR flash model, including failures.
flash_source = (repo / 'ra305x_ap_adv/ra305x_router/cli/ramboot.c').read_text()
start = flash_source.index('/* Explicit network installation;')
end = flash_source.index('static void rb_worker(', start)
fragment = '\n'.join(line for line in flash_source[start:end].splitlines() if not line.startswith('#include'))
policy = (repo / 'ra305x_ap_adv/ra305x_router/include/flash_policy.h').read_text()
scaffold = (repo / 'tools/flash_policy_test.c').read_text()
with tempfile.TemporaryDirectory(prefix='tomada-flash-tests-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_text(scaffold.replace('/* IMPLEMENTATION */', policy + '\nstatic volatile int rb_fw_incomplete;  /* declared before the extracted fragment in ramboot.c */\n' + fragment))
    run('flash_policy', ['gcc', '-std=gnu99', '-Werror=implicit-function-declaration', str(cfile), '-o', str(binary)], check=True)
    run('flash_policy', [str(binary)], check=True)
with tempfile.TemporaryDirectory(prefix='tomada-blank-tests-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_text((repo / 'tools/ramboot_blank_test.c').read_text().replace('/* IMPLEMENTATION */', policy + '\nstatic volatile int rb_fw_incomplete;\n' + fragment))
    run('ramboot_blank', ['gcc', '-std=gnu99', '-w', str(cfile), '-o', str(binary)], check=True)
    run('ramboot_blank', [str(binary)], check=True)

# the feed used by the install is the one of the watchdog thread
hw_wd = (repo / 'ra305x_ap_adv/ra305x_router/watchdog/watchdog_main.c').read_bytes().decode('latin1')
assert re.search(r'void wd_hw_feed\(void\)\n\{\n#ifdef CONFIG_MT7628_ASIC\n[^#]*HAL_REG32\(TMRSTAT\) = 1U << 9;', hw_wd), 'hardware watchdog strobe'
assert 'wd_hw_feed();' in hw_wd[hw_wd.index('void Watchdog_proc()'):], 'the watchdog thread feeds the hardware'

busy_start = flash_source.index('/* Takes the loader for one request')
with tempfile.TemporaryDirectory(prefix='tomada-busy-tests-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_text((repo / 'tools/ramboot_busy_test.c').read_text().replace('/* IMPLEMENTATION */', flash_source[busy_start:]))
    run('ramboot_busy', ['gcc', '-std=gnu99', '-w', str(cfile), '-o', str(binary)], check=True)
    run('ramboot_busy', [str(binary)], check=True)

# Board in the uImage name (rb_name), for both boards; the Makefile writes it.
name_code = (flash_source[flash_source.index('static unsigned int rb_be32('):flash_source.index('static int rb_fetch(')] +
             flash_source[flash_source.index('/* Same checks as rb_fetch'):flash_source.index('/* Web interface: image already')])
with tempfile.TemporaryDirectory(prefix='tomada-name-tests-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_text((repo / 'tools/ramboot_name_test.c').read_text().replace('/* IMPLEMENTATION */', name_code))
    for board in ('1', '0'):
        run('ramboot_name', ['gcc', '-std=gnu99', '-Wall', '-Werror=implicit-function-declaration', '-fsanitize=address,undefined',
                             '-fno-sanitize-recover=all', '-DBOARD_LV_WR01M=' + board,
                             '-I', str(repo / 'ra305x_ap_adv/ra305x_router/include'), str(cfile), '-o', str(binary)], check=True)
        run('ramboot_name', [str(binary)], check=True)
router_mk = (repo / 'ra305x_ap_adv/ra305x_router/Makefile').read_bytes().decode('latin1')
assert '-n "zxrouter-$$board" -d zxrouter.bin' in router_mk and '-include board_profile.h -E -P' in router_mk, 'uImage name carries BOARD_NAME'

# The restart record keeps its address while the BSS ends in the same 16 KB block.
run('restart_area', [sys.executable, str(repo / 'tools/restart_area_test.py')], check=True)

# Restore of the Wi-Fi calibration sector (ramboot cal-check / cal-restore) on a flash model.
cal_policy = (repo / 'ra305x_ap_adv/ra305x_router/include/cal_policy.h').read_text().replace('#include <flash_policy.h>', '')
cal_engine = (repo / 'ra305x_ap_adv/ra305x_router/cli/ramboot_cal.h').read_text()
cal_fetch = flash_source[flash_source.index('static unsigned int rb_be32('):flash_source.index('/* Called with interrupts disabled')]
cal_cmd = flash_source[flash_source.index('/* ramboot cal-check <ip>'):flash_source.index('int cmd_ramboot(')]
cal_flash = fragment
cal_worker = flash_source[flash_source.index('static void rb_worker('):flash_source.index('/* Takes the loader for one request')]
cal_getter = re.search(r'int ramboot_cal_incomplete\(void\) \{[^\n]*\n', flash_source).group(0)
with tempfile.TemporaryDirectory(prefix='tomada-cal-tests-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_text((repo / 'tools/ramboot_cal_test.c').read_text().replace('/* IMPLEMENTATION */', policy + cal_policy + cal_fetch + cal_flash + cal_engine + cal_worker + cal_getter + cal_cmd))
    run('ramboot_cal', ['gcc', '-std=gnu99', '-Werror=implicit-function-declaration', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('ramboot_cal', [str(binary)], check=True)
# every refusal names the remedy of the case that is active
for name in ('init/mon_task.c', 'cli/cmd_dbg.c', 'cli/cmd_cfg.c', 'drivers/swrst.c', 'init/btn_func.c', 'init/sched.c', 'watchdog/watchdog_main.c'):
    text = (repo / 'ra305x_ap_adv/ra305x_router' / name).read_bytes().decode('latin1')
    assert 'ramboot_cal_incomplete()' in text and 'ramboot cal-restore again' in text, name + ': refusal during an incomplete calibration restore'

# Reproduce the cold-boot regression with a legacy static-IP profile.
lan_source = (repo / 'ra305x_ap_adv/ra305x_router/init/lan_start.c').read_bytes().decode('latin1')
start = lan_source.index('static int lan_ip_mode(int ipmode)')
end = lan_source.index('\n}', start) + 2
fragment = lan_source[start:end]
harness = '#include <assert.h>\n#define CFG_SYS_OPMODE 1\n#define CFG_WLN_ApCliEnable 2\nstatic int test_opmode, test_apcli;\nstatic int CFG_get(int id,int *out){*out=id==CFG_SYS_OPMODE?test_opmode:test_apcli;return 0;}\n' + fragment + '\nint main(void){test_apcli=0;test_opmode=2;assert(lan_ip_mode(1)==0);test_opmode=3;assert(lan_ip_mode(1)==0);assert(lan_ip_mode(0)==0);test_opmode=1;assert(lan_ip_mode(1)==1);test_apcli=1;test_opmode=2;assert(lan_ip_mode(1)==1);assert(lan_ip_mode(0)==0);test_opmode=3;assert(lan_ip_mode(1)==0);return 0;}\n'
with tempfile.TemporaryDirectory(prefix='tomada-dhcp-tests-') as temp:
    cfile=Path(temp)/'test.c';binary=Path(temp)/'test'
    cfile.write_text(harness)
    run('dhcp', ['gcc',str(cfile),'-o',str(binary)],check=True)
    run('dhcp', [str(binary)],check=True)
print('PASS: bridged AP/repeater cold boot uses DHCP despite a legacy static-IP setting; WISP router keeps a static LAN')

# WireGuard protocol core (wg/wg_proto.c): keyed BLAKE2s KAT and TAI64N.
# Interop with a real wg0: wg_host_test <priv> <pub> <ip> <port> <tunnel-src> <ping-dst>
router = repo / 'ra305x_ap_adv/ra305x_router'

# traffic totals past 4 GB (tools/client_totals_test.c)
net_stat_src = (router / 'lib/net_stat.c').read_bytes().decode('latin1')
cgi_totals = (router / 'websrc/cgi/cgi_v2/cgi_api.c').read_bytes().decode('latin1')
totals_start = cgi_totals.index('static void wifi_ui_client_totals(')
implementation = cgi_totals[totals_start:cgi_totals.index('\n}\n', totals_start) + 3]
netif_start = net_stat_src.index('#define NETIF64_MAX')
netif_code = net_stat_src[netif_start:net_stat_src.index('/* "Reset traffic counters" on the page */', netif_start)]
# long is 32 bit on the device: the same here, for the wrap
implementation += netif_code.replace('unsigned long long', 'uint64_t').replace('unsigned long', 'uint32_t')
totals_harness = (repo / 'tools/client_totals_test.c').read_text()
with tempfile.TemporaryDirectory(prefix='tomada-totals-tests-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_text(totals_harness.replace('/* IMPLEMENTATION */', implementation))
    run('client_totals', ['gcc', '-std=gnu99', '-Werror=implicit-function-declaration', f'-I{router}/include', str(cfile), '-o', str(binary)], check=True)
    run('client_totals', [str(binary)], check=True)
driver = repo / 'ra305x_drivers/Jedi_7628/embedded'
ap_src = (driver / 'ap/ap.c').read_bytes().decode('latin1')
assert 'wifi_ui_bytes_fold((unsigned int)pEntry->TxBytes, &pEntry->TxBytesHi, &pEntry->TxBytesSeen);' in ap_src
assert 'wifi_ui_bytes_fold((unsigned int)pEntry->RxBytes, &pEntry->RxBytesHi, &pEntry->RxBytesSeen);' in ap_src
ioctl_src = (driver / 'os/ecos/ap_ioctl.c').read_bytes().decode('latin1')
assert 'wifi_ui_bytes_hi(c->tx_bytes, pEntry->TxBytesHi, pEntry->TxBytesSeen)' in ioctl_src
assert 'wifi_ui_bytes_hi(c->rx_bytes, pEntry->RxBytesHi, pEntry->RxBytesSeen)' in ioctl_src
assert 'wifi_ui_client_totals(req, &c[i]);' in cgi_totals
# "ra0 rx dropped": frames without data (Null/QoS-Null of clients in power save) are not counted
wdev_rx = (driver / 'tx_rx/wdev_rx.c').read_bytes().decode('latin1')
assert wdev_rx.count('drop_err = FALSE;') == 2 == len(re.findall(r'if \(pFmeCtrl->SubType & 0x04\)[^{};]*(?:\{[^{}]*?)?drop_err = FALSE;', wdev_rx)), 'only frames without data clear drop_err'
assert re.search(r'if \(drop_err == TRUE\)\s*\{[^{}]*RxDropCount \+\+;[^{}]*RxErrorCount \+\+;[^{}]*\}', wdev_rx[wdev_rx.index('\ndrop:\n'):]), 'RxDropCount must not count frames without data'

with tempfile.TemporaryDirectory(prefix='tomada-wg-tests-') as temp:
    binary = Path(temp) / 'wg_host_test'
    sources = [repo / 'tools/wg_host_test.c', router / 'wg/wg_proto.c'] + [router / 'crypto' / f for f in ('blake2s.c', 'c25519.c', 'aead.c', 'sha2.c')]
    run('wg', ['gcc', '-O2', '-std=gnu99', '-Wall', f'-I{router}/crypto', f'-I{router}/wg', '-o', str(binary)] + [str(f) for f in sources], check=True)
    run('wg', [str(binary), '--selftest'], check=True)

wg_ecos_src = (router / 'wg/wg_ecos.c').read_text(encoding='latin1')
assert 'wg.born = now;' in wg_ecos_src and 'wg_expire(&wg, now, REJECT_AFTER);' in wg_ecos_src, 'the previous WireGuard key expires'

# mDNS responder parsing and answers (init/mdns.c)
with tempfile.TemporaryDirectory(prefix='tomada-mdns-tests-') as temp:
    binary = Path(temp) / 'mdns_test'
    run('mdns', ['gcc', '-std=gnu99', '-Wall', '-DMDNS_HOST_TEST', f'-I{router}/init', '-o', str(binary), str(repo / 'tools/mdns_test.c')], check=True)
    run('mdns', [str(binary)], check=True)

# Console log ring and syslog server parsing (init/logbuf.c)
with tempfile.TemporaryDirectory(prefix='tomada-log-tests-') as temp:
    binary = Path(temp) / 'logbuf_test'
    run('logbuf', ['gcc', '-std=gnu99', '-Wall', '-DLOGBUF_HOST_TEST', f'-I{router}/init', f'-I{router}/include', '-o', str(binary), str(repo / 'tools/logbuf_test.c')], check=True)
    run('logbuf', [str(binary)], check=True)

# Reason for the last restart (init/restart_reason.c)
with tempfile.TemporaryDirectory(prefix='tomada-restart-tests-') as temp:
    binary = Path(temp) / 'restart_reason_test'
    run('restart_reason', ['gcc', '-std=gnu99', '-Wall', '-DRESTART_REASON_HOST_TEST', f'-I{router}/include', '-o', str(binary), str(repo / 'tools/restart_reason_test.c')], check=True)
    run('restart_reason', [str(binary)], check=True)

# Secrets masked in the CLI (cli/cmd_cfg_secret.h)
with tempfile.TemporaryDirectory(prefix='tomada-cfgsecret-tests-') as temp:
    binary = Path(temp) / 'cfg_secret_test'
    run('cfg_secret', ['gcc', '-std=gnu99', '-Wall', f'-I{router}/cli', '-o', str(binary), str(repo / 'tools/cfg_secret_test.c')], check=True)
    run('cfg_secret', [str(binary)], check=True)
assert 'cfg_mask_secret_lines(' in (router / 'cli/cmd_wireless.c').read_text(errors='replace'), 'iwpriv show masks the keys and passphrases'

# Wi-Fi driver net task mailbox (rt_ecos.h, rbus_main_end.c)
driver = repo / 'ra305x_drivers/Jedi_7628/embedded'
with tempfile.TemporaryDirectory(prefix='tomada-nettask-tests-') as temp:
    header = (driver / 'include/os/rt_ecos.h').read_text(encoding='latin-1')
    start = header.index('typedef void (*PNETFUNC)')
    declarations = header[start:header.index('#define RTMP_OS_TASKLET_SCHE', start)]
    source = (driver / 'os/ecos/rbus_main_end.c').read_text(encoding='latin-1')
    counter = re.search(r'^volatile unsigned int rt_net_task_drops = 0;\n', source, re.M).group(0)
    start = source.rindex('static void rt_ecos_deliver(')
    deliver = source[start:source.index('#endif //#endif MT7628', start)]
    cfile = Path(temp) / 'net_task_test.c'
    binary = Path(temp) / 'net_task_test'
    cfile.write_text((repo / 'tools/net_task_test.c').read_text().replace('/* IMPLEMENTATION */', declarations + counter + deliver))
    run('net_task', ['gcc', '-m32', '-std=gnu99', '-Wall', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('net_task', [str(binary)], check=True)

# Wrong Wi-Fi password reports (init/wpa_fail.c)
with tempfile.TemporaryDirectory(prefix='tomada-wpafail-tests-') as temp:
    binary = Path(temp) / 'wpa_fail_test'
    run('wpa_fail', ['gcc', '-std=gnu99', '-Wall', '-DWPA_FAIL_HOST_TEST', '-o', str(binary), str(repo / 'tools/wpa_fail_test.c')], check=True)
    run('wpa_fail', [str(binary)], check=True)

# Network schedule (init/sched.c)
with tempfile.TemporaryDirectory(prefix='tomada-sched-tests-') as temp:
    binary = Path(temp) / 'sched_test'
    run('sched', ['gcc', '-std=gnu99', '-Wall', '-DSCHED_HOST_TEST', f'-I{router}/init', '-o', str(binary), str(repo / 'tools/sched_test.c')], check=True)
    run('sched', [str(binary)], check=True)

# LED functions (init/led_func.c) and the LED night setting (init/sched.c)
with tempfile.TemporaryDirectory(prefix='tomada-led-tests-') as temp:
    binary = Path(temp) / 'led_func_test'
    run('led_func', ['gcc', '-std=gnu99', '-Wall', '-DSCHED_HOST_TEST', '-DLED_FUNC_HOST_TEST', f'-I{router}/init', f'-I{router}/include', '-o', str(binary), str(repo / 'tools/led_func_test.c')], check=True)
    run('led_func', [str(binary)], check=True)
# LED setting keys: id, settings table and factory profile agree; the card points to the console test
cfg_id = (router / 'include/cfg_id.h').read_text()
for n, idx in ((1, 192), (2, 193), (3, 194), (4, 195), (5, 196)):
    assert re.search(rf'#define CFG_SYS_LED{n}\s+CFG_SYS_\({idx},CFG_TYPE_STR\)', cfg_id), f'CFG_SYS_LED{n}'
    assert f'CFG_STR_ENTRY_( SYS_LED{n} )' in (router / 'cfg/cfg_data.c').read_text()
    assert re.search(rf'^SYS_LED{n}=$', (router / 'config/ap_router/outline/profile.txt').read_text(), re.M)
sys_ids = [int(i) for i in re.findall(r'CFG_SYS_\((\d+),', cfg_id)]
assert len(sys_ids) == len(set(sys_ids)), 'CFG_SYS ids must be unique'
led_card = page[page.index('id="h-led"'):page.index('id="h-startup"')]
assert '<code>led test</code>' in led_card and all(f'id="led{n}-{k}"' in led_card for n in (1, 2, 3, 4, 5) for k in ('row', 'pin', 'level', 'func', 'remove')) and 'id="led-add"' in led_card and 'id="led6-' not in led_card
assert re.search(r'#define LED_ENTRIES\s+5\b', (router / 'include/led_func.h').read_text()) and 'CFG_SYS_LED5' in (router / 'init/led_func.c').read_text(), 'five LED entries'
assert '"led", led_cmd' in (router / 'cli/cmd_main.c').read_text() and 'led test' in (web / 'llms.txt').read_text()
print('PASS: LED setting keys, card rows and console test documented')

# Buttons (init/btn_func.c): parsing, pins, debounce and press timing; keys, card, console test, 5 s reset
with tempfile.TemporaryDirectory(prefix='tomada-btn-tests-') as temp:
    binary = Path(temp) / 'btn_func_test'
    run('btn_func', ['gcc', '-std=gnu99', '-Wall', '-DLED_FUNC_HOST_TEST', '-DBTN_FUNC_HOST_TEST', f'-I{router}/init', f'-I{router}/include', '-o', str(binary), str(repo / 'tools/btn_func_test.c')], check=True)
    run('btn_func', [str(binary)], check=True)
for key, idx in (('BTN_RST', 197), ('BTN1', 198), ('BTN2', 199)):
    assert re.search(rf'#define CFG_SYS_{key}\s+CFG_SYS_\({idx},CFG_TYPE_STR\)', cfg_id), f'CFG_SYS_{key}'
    assert f'CFG_STR_ENTRY_( SYS_{key} )' in (router / 'cfg/cfg_data.c').read_text()
    assert re.search(rf'^SYS_{key}=$', (router / 'config/ap_router/outline/profile.txt').read_text(), re.M)
btn_card = page[page.index('id="h-btn"'):page.index('id="h-startup"')]
assert '<code>button test</code>' in btn_card and 'id="btn-rst"' in btn_card and 'id="btn-add"' in btn_card and 'id="btn-save"' in btn_card
assert all(f'id="btn{n}-{k}"' in btn_card for n in (1, 2) for k in ('row', 'pin', 'level', 'short', 'long', 'remove')) and 'id="btn3-' not in btn_card
assert all(f'<option value="{a}">' in btn_card for a in ('none', 'reboot', 'leds', 'uplink'))
assert '"button", btn_cmd' in (router / 'cli/cmd_main.c').read_text() and 'btn_func.o' in (router / 'init/Makefile').read_text()
swrst = (router / 'drivers/swrst.c').read_text(errors='replace')
assert swrst.count('btn_start();') == 2 and 'timeout(&swrst_chk, 0, button_check_time)' not in swrst and 'untimeout(&swrst_chk' not in swrst, 'the reset button is read by the button thread only'
assert '5 seconds or more' in page and 'about 3 seconds' not in page
llms_txt = (web / 'llms.txt').read_text()
assert '### Buttons' in llms_txt and 'button test' in llms_txt and 'ACTION=button' in llms_txt and 'more than 4 seconds' not in llms_txt
cgi_src = (router / 'websrc/cgi/cgi_v2/cgi_api.c').read_text(errors='replace')
assert '!strcmp(action,"button")' in cgi_src and '\\"btn_pins\\"' in cgi_src and 'btn_reload();' in cgi_src
print('PASS: buttons (parsing, pins, timing, 5 s factory reset, keys, card, console test, docs)')

# Devices list (init/wifi_acl.c): parsing, keys, per-network ACLs, lockout checks; keys, CGI, apply, DHCP servers, group
with tempfile.TemporaryDirectory(prefix='tomada-acl-tests-') as temp:
    binary = Path(temp) / 'wifi_acl_test'
    run('wifi_acl', ['gcc', '-std=gnu99', '-Wall', '-DWIFI_ACL_HOST_TEST', f'-I{router}/include', '-o', str(binary), str(repo / 'tools/wifi_acl_test.c')], check=True)
    run('wifi_acl', [str(binary)], check=True)
cfg_data_txt = (router / 'cfg/cfg_data.c').read_text()
profile_txt = (router / 'config/ap_router/outline/profile.txt').read_text()
acl_h = (router / 'include/wifi_acl.h').read_text()
dev_max = int(re.search(r'#define DEV_MAX\s+(\d+)', acl_h).group(1))
dev_keys = int(re.search(r'#define DEV_KEYS\s+(\d+)', acl_h).group(1))
assert len(re.findall(r'#define CFG_SYS_DEV\d+\s', cfg_id)) == dev_keys
assert dev_keys == 16 and dev_max == 96 and 'dev_keys_enough' in acl_h
for idx, key in [((217 if i < 12 else 226) + i, f'DEV{i + 1}') for i in range(dev_keys)] + [(209, 'WIFI_ALLOWNET')]:
    assert re.search(rf'#define CFG_SYS_{key}\s+CFG_SYS_\({idx},CFG_TYPE_STR\)', cfg_id), f'CFG_SYS_{key}'
    assert len(re.findall(rf'CFG_SYS_\({idx},', cfg_id)) == 1, f'index {idx} used once'
    assert f'CFG_STR_ENTRY_( SYS_{key} )' in cfg_data_txt
    assert re.search(rf'^SYS_{key}=$', profile_txt, re.M)
# the older keys keep their ids (never reused) and are no longer read or written by any code
old_keys = {'WIFI_BLOCK': 136, 'WIFI_BLOCK2': 200, 'WIFI_BLOCK3': 201, 'WIFI_BLOCK4': 202, 'WIFI_BLOCK5': 203, 'WIFI_ALLOW1': 204, 'WIFI_ALLOW2': 205, 'WIFI_ALLOW3': 206, 'WIFI_ALLOW4': 207, 'WIFI_ALLOW5': 208, 'DHCP_RES1': 142, 'DHCP_RES2': 143}
for key, idx in old_keys.items():
    assert re.search(rf'#define CFG_SYS_{key}\s+CFG_SYS_\({idx},CFG_TYPE_STR\)', cfg_id), f'CFG_SYS_{key} keeps its id'
for rel in ('init/wifi_acl.c', 'init/lan_start.c', 'init/group.c', 'dhcpd/src/dhcps_net.c', 'dhcpd/src/dhcpd.c', 'websrc/cgi/cgi_v2/cgi_api.c', 'include/wifi_acl.h'):
    text = (router / rel).read_text(errors='replace')
    assert not re.search(r'CFG_SYS_(WIFI_BLOCK|WIFI_ALLOW[1-5]|DHCP_RES)', text) and not re.search(r'"SYS_(WIFI_BLOCK|WIFI_ALLOW[1-5]|DHCP_RES)', text), f'{rel} does not use the old list keys'
assert 'wifi_acl.o' in (router / 'init/Makefile').read_text()
lan = (router / 'init/lan_start.c').read_text(errors='replace')
apply_acl = lan[lan.index('void wlan_apply_runtime(void)'):lan.index('extern void sched_net_reset(void);')]
assert apply_acl.index('"AccessPolicy=0"') < apply_acl.index('"ACLClearAll=1"') < apply_acl.index('"ACLAddEntry=%s"') < apply_acl.index('"AccessPolicy=%d"'), 'policy off while the list is rebuilt'
assert 'acl_allow_nets()' in apply_acl and 'dev_load(dev)' in apply_acl and 'if ((dev && macs) || (n == 0 && wlan_net_off(1))) {' in apply_acl and 'dev_acl_build(dev, ndev, n + 1, nets, macs, &policy)' in apply_acl
assert apply_acl.index('wlan_net_off(1)') < apply_acl.index('dev_acl_build('), 'network 1 off: hidden with an empty allow list, before the devices'
assert apply_acl.index('"AccessPolicy=1"') < apply_acl.index('continue;') < apply_acl.index('dev_acl_build('), 'network 1 off: allow policy with no entry'
assert 'Wi-Fi clients: %d devices listed, networks only for the allowed devices: %s' in apply_acl
assert '!strcmp(action,"wifiaccess")' in cgi_src and 'acl_lockout(' in cgi_src and 'wifi_ui_requester(req, me)' in cgi_src
sys_apply = cgi_src[cgi_src.index('void CGI_system_apply(http_req *req)'):]
assert 'devices_ui_client(req);' in sys_apply and 'devices_ui_list(req);' in sys_apply and 'devices_ui_nets(req);' in sys_apply
assert '!strcmp(action,"devices")' in sys_apply and '!strcmp(action,"client")' in sys_apply and '"dhcpres"' not in cgi_src, 'ACTION=devices added, ACTION=dhcpres removed'
# one device name (B66): the name action sets both keys, refuses invalid names, restarts; the JSON exposes it
name_act = sys_apply[sys_apply.index('!strcmp(action,"name")'):sys_apply.index('!strcmp(action,"time")')]
assert 'device_name_valid(name)' in name_act and 'cfg_undo_set(&undo, CFG_SYS_NAME, name)' in name_act and 'cfg_undo_set(&undo, CFG_SYS_MDNS_NAME, name)' in name_act, 'one name sets SYS_NAME and SYS_MDNS_NAME'
assert name_act.index('device_name_valid') < name_act.index('cfg_undo_set'), 'invalid names are refused before any key is written'
assert 'MON_CMD_REBOOT' in name_act, 'the DHCP host name applies after a restart'
assert '\\"device_name\\":' in cgi_src and 'id="device-name"' in page and 'id="mdns-name"' not in page and 'id="hdr-name"' in page
save_dev = cgi_src[cgi_src.index('static int devices_ui_save('):cgi_src.index('static void devices_ui_list(')]
assert save_dev.index('acl_lockout(') < save_dev.index('dev_save(') < save_dev.index('cfg_commit_save()') < save_dev.index('wlan_apply_runtime();') < save_dev.index('DHCPD_reservations_reload();'), 'one validation, one save, then the Wi-Fi apply and the DHCP reload'
# the DHCP servers read the fixed addresses of the devices list
dhcps_src = (router / 'dhcpd/src/dhcps_net.c').read_bytes().decode('latin1').replace('\r\n', '\n')
assert 'dev_fix_load(t->f, DEV_MAX, net, a, m)' in dhcps_src and 'static struct res_tab res;' in dhcps_src and 'static struct res_tab t;' in dhcps_src and 'dev_fix_find(t->f, t->n, mac, n, m, a)' in dhcps_src and 'dev_fix_other(t->f, t->n, a, mac)' in dhcps_src
assert 'dhcp_res_get(k, server_config.server.s_addr, server_config.mask.s_addr, rmac, &rip)' in (router / 'dhcpd/src/dhcpd.c').read_bytes().decode('latin1')
assert '#define RES_MAX' not in dhcps_src and 'struct res_tab { int n; struct dev_fix f[DEV_MAX]; };' in dhcps_src
assert re.search(r'#define LEASES\s+64\b', dhcps_src), 'leases of each NAT network'
assert '64 per network' in dhcps_src
# group: "clients" carries the devices list; no "dhcp" category
grp_c = (router / 'init/group.c').read_text()
# BG112: the stored role and key are checked under the settings lock, before the package is applied
grp_pull_c = grp_c[grp_c.index('static void grp_pull('):]
assert -1 < grp_pull_c.find('group_cfg_lock();') < grp_pull_c.find('if (!grp_still_member())') < grp_pull_c.find('group_apply('), \
    'a member must check role and key again under the lock before applying a package'
# BG110: a failed save is retried, its actions run only once saved, and it is never "in sync"
assert 'group_save_failed(&g_retry' in grp_pull_c and 'grp_after_save(r.changed)' in grp_pull_c, \
    'a failed save of a pulled configuration must be scheduled for a retry'
assert 'if (grp_save_retry(now))' in grp_c, 'the group thread must run the save retry'
assert -1 < grp_c.find('if (g_retry.pending)') < grp_c.find('"in sync"', grp_c.find('if (g_retry.pending)')), \
    'a member with unsaved settings must not say in sync'
grp_h = (router / 'include/group.h').read_text()
assert '"dhcp"' not in grp_c and 'GROUP_C_DHCP' not in grp_c + grp_h and 'grp_dhcp' not in grp_c
assert all(f'"SYS_DEV{i}"' in grp_c for i in range(1, dev_keys + 1)) and re.search(r'"SYS_WIFI_ALLOWNET",\s+"SYS_RSSI_MIN", "SYS_RSSI_NET", "SYS_RATE_DOWN", "SYS_RATE_UP", NULL \};', grp_c) and 'grp_clients_keys' in grp_c and 'grp_devices_margin' in grp_c
with tempfile.TemporaryDirectory(prefix='tomada-rssi-') as temp:
    binary = Path(temp) / 'rssi_net_test'
    run('rssi', ['gcc', '-std=gnu99', '-Wall', '-DWIFI_ACL_HOST_TEST', f'-I{router}/include', '-o', str(binary), str(repo / 'tools/rssi_net_test.c')], check=True)
    run('rssi', [str(binary)], check=True)
# the access lists when there is no memory for the devices list
apply_src = (router / 'init/lan_start.c').read_bytes().decode('latin1').replace('\r\n', '\n')
apply_at = apply_src.index('static void wlan_apply_runtime_locked(void)\n{')
apply_fn = apply_src[apply_at:apply_src.index('\n}\n', apply_at) + 3]
with tempfile.TemporaryDirectory(prefix='tomada-apply-') as temp:
    (Path(temp) / 'wlan_apply_fn.c').write_bytes(apply_fn.encode('latin1'))
    binary = Path(temp) / 'wlan_apply_test'
    run('rssi', ['gcc', '-std=gnu99', '-Wall', '-Wno-format-truncation', f'-I{router}/include', f'-I{temp}', '-o', str(binary), str(repo / 'tools/wlan_apply_test.c')], check=True)
    run('rssi', [str(binary)], check=True)
# the page's largest list (96 nameless devices, an address of 15 characters on every network) is accepted
httpd_body = (router / 'httpd/src/httpd.c').read_bytes().decode('latin1')
body_limit = int(re.search(r'#define HTTPD_BODY_SYSTEM_MAX\s+\((\d+)\*1024\)', httpd_body).group(1)) * 1024
assert re.search(r'else if \(!strcmp\(file, "system_apply\.html"\)\)\s+limit = HTTPD_BODY_SYSTEM_MAX;', httpd_body)
largest = ';'.join('aa:bb:cc:dd:ee:%02x||ADBDADB|' % i + ','.join(f'{n}=192.168.100.{100 + i}' for n in range(1, 8)) for i in range(96))
assert 16 * 1024 < len('ACTION=devices&LIST=' + urllib.parse.quote_plus(largest)) <= body_limit
lan_c = (router / 'init/lan_start.c').read_text()
assert 'rssi_net_get(rnet, v, n + 1)' in lan_c and 'CFG_SYS_RSSI_NET' in lan_c and 'AssocReqRssiThres=%d' in lan_c
assert 'CFG_SYS_(229,CFG_TYPE_STR)' in cfg_id and 'CFG_STR_ENTRY_( SYS_RSSI_NET )' in (router / 'cfg/cfg_data.c').read_text() and re.search(r'^SYS_RSSI_NET=$', (router / 'config/ap_router/outline/profile.txt').read_text(), re.M)
cgi_c = (router / 'websrc/cgi/cgi_v2/cgi_api.c').read_text(errors='replace')
assert 'rssi_net_parse(rs, rb, sizeof(rb))' in cgi_c and '\\"rssi_net\\":[' in cgi_c and 'rssi_min' not in cgi_c
assert 'rssi_net_set(rlist, rglob, n + 1, atoi(rssi[n])' in cgi_c and 'RSSI%d must be 0 (off) or -90 to -60 dBm' in cgi_c and 'SET(CFG_SYS_RSSI_NET, rlist)' in cgi_c, 'setup_apply merges RSSI<n> into the list'
assert 'cl-rssi' not in (web / 'index.html').read_text() and "'-rssi'" in (web / 'network.js').read_text() and "body.set('RSSI' + n" in (web / 'network.js').read_text(), 'minimum signal menu per network'
print('PASS: minimum signal per network (list parsing, older global value, range, apply per raN, keys, CGI)')
assert re.search(r'if \(changed & GROUP_C_CLIENTS\) \{\s+wlan_apply_runtime\(\);\s+DHCPD_reservations_reload\(\);', grp_c), 'a member applies the Wi-Fi access and reloads the fixed addresses'
assert '#define GROUP_C_ALL\t\t0x5f' in grp_h, 'bit 0x20 (old DHCP category) unused'
assert re.search(r'if \(r\.changed & GROUP_C_CLIENTS\) \{\s+/\*.*?acl_lockout\(acl_allow_nets\(\), de, dev_load\(de\), 0, NULL', grp_c, re.S), 'a pull checks the devices list with acl_lockout'
assert grp_c.index('acl_lockout(acl_allow_nets(), de') < grp_c.index('grp_undo_end(0);'), 'lockout check before the pull is committed'
acl_c = (router / 'init/wifi_acl.c').read_text()
assert 'dev_ids_full' in acl_c
for name, path in (('network.js', 'websrc/web/network.js'), ('wifi_acl.c', 'init/wifi_acl.c')):
    assert not re.search(rf'\b{dev_max}\b', (router / path).read_text()), f'{name}: the devices limit is not repeated as a literal'
assert f'DEV_MAX in include/wifi_acl.h: {dev_max}' in llms_txt and f'up to {dev_max}' not in llms_txt
assert '!wlan_net_off(net) && !dev_acl_build(' in acl_c, 'a switched-off network is not checked by acl_lockout'
print('PASS: devices list (parsing, keys, per-network ACL, lockout checks, CGI, apply order, DHCP servers, group category)')

# ping reply: show_icmp gets the destination sockaddr, not the IP address as a pointer (crash on any reply)
ping_src = (router / 'lib/ping.c').read_text(errors='replace')
assert 'show_icmp(packet, cc, &from, to);' in ping_src and 'show_icmp(packet, packetlen, &from, dst)' not in ping_src
# the probe buffer aligned (an odd offset meant unaligned accesses: exception at every ping and traceroute)
assert 'char outpack[256] __attribute__((aligned(8)));' in ping_src and 'pinger_outpack_aligned' in ping_src
print('PASS: ping and traceroute probes (aligned packet buffer, reply handled without reading memory at the IP address)')

# this repository (patches, tools, .gitignore): the source tree itself, next to it, or /router in the build container
repo_dirs = [repo] + [d for d in (repo.parent, Path('/router')) if (d / 'patches').is_dir() and d != repo]

# Startup script executor (cli/cmd_boot.c) with a fake command tree
with tempfile.TemporaryDirectory(prefix='tomada-boot-tests-') as temp:
    binary = Path(temp) / 'cli_boot_test'
    run('cmd_boot', ['gcc', '-std=gnu99', '-Wall', '-DCLI_BOOT_HOST_TEST', f'-I{router}/cli', '-o', str(binary), str(repo / 'tools/cli_boot_test.c')], check=True)
    run('cmd_boot', [str(binary)], check=True, stdout=subprocess.PIPE)
    print('PASS: startup script command-tree walk, results and isolation from the config')

# Telnet output: connection change under a sender, per command limit, no key dumps in the driver
cp101 = (router / 'cli/cmd_proc.c').read_bytes().decode('latin1')
part101 = cp101[cp101.index('/* set when a write to the client cannot complete'):cp101.index('#else\nvoid telnet_printf')]
close101 = cp101[cp101.index('/* descriptor of a closed client'):cp101.index('/* fd_set based callbacks')]
with tempfile.TemporaryDirectory(prefix='tomada-telnet-write-') as temp:
    cfile = Path(temp) / 'telnet_write_test.c'
    binary = Path(temp) / 'telnet_write_test'
    cfile.write_text((repo / 'tools/telnet_write_test.c').read_text().replace('/* IMPLEMENTATION */', part101).replace('/* CLOSE_CLIENT */', close101))
    run('telnet_write', ['gcc', '-std=gnu99', '-Wall', '-Wno-unused', '-pthread', f'-I{router}/cli', str(cfile), '-o', str(binary)], check=True)
    run('telnet_write', [str(binary)], check=True)
assert 'telnet_cmd_waits = TELNET_SEND_CMD_WAITS;' in cp101[cp101.index('static void get_cmd('):], 'each command gets the whole send limit again'
for name101, dumps101 in (('ap/ap_wds.c', ['hex_dump("Wds Key"']), ('ap/ap_cfg.c', ['hex_dump("Key.ik_keydata']),
                          ('common/cmm_wpa.c', ['hex_dump("PTK"', 'hex_dump("GTK"'])):
    src101 = (router.parent.parent / 'ra305x_drivers/Jedi_7628/embedded' / name101).read_bytes().decode('latin1')
    for dump101 in dumps101:
        assert dump101 not in src101, 'driver: no key dump at Debug=3: ' + dump101
get101 = cp101[cp101.index('static void get_cmd('):]
assert get101.index('telnet_close_held();') < get101.index('struct timeval wait_timeout'), 'a held descriptor is closed by the console'
assert 'if (fd_telnet < 0 || telnet_held_fd >= 0) {' in get101, 'the console wakes up to close a held descriptor'
print('PASS: source assertions, no Wi-Fi key hex dumps at Debug=3')

subprocess.run([sys.executable, str(repo / 'tools/log_secrets_test.py')], check=True)

# Telnet login: attempt limit and discard of queued input (cli/telnet_auth.h)
with tempfile.TemporaryDirectory(prefix='tomada-telnet-auth-') as temp:
    binary = Path(temp) / 'telnet_auth_test'
    run('telnet_auth', ['gcc', '-std=gnu99', '-Wall', '-DCMD_PROC_AUTH_HOST_TEST', f'-I{router}/cli', '-o', str(binary), str(repo / 'tools/telnet_auth_test.c')], check=True)
    run('telnet_auth', [str(binary)], check=True, stdout=subprocess.PIPE)
    print('PASS: telnet login attempt limit and discard of queued input (limit, closed peer, flood)')
    cp = (router / 'cli/cmd_proc.c').read_text()
    ta = (router / 'cli/telnet_auth.h').read_text()
    assert re.search(r'#define\s+TELNET_AUTH_MAX_FAILS\s+3\b', ta), 'telnet closes the connection after 3 wrong passwords'
    assert 'telnet_auth_register_fail(&telnet_conn_fails, &telnet_fails, &delay_ticks)' in cp and 'telnet_drain_input' in cp, 'cmd_proc.c uses the attempt limit and the input discard'
    close_fn = cp[cp.index('static void telnet_close_client(void)'):]
    close_fn = close_fn[:close_fn.index('\n}\n')]
    for part in ('close(fd_client);', 'telnet_conn_fails = 0;', 'tn_cr = 0;', 'FD_CLR(fd_client, &fd_rd);', 'FD_SET(fd_telnet, &fd_rd);'):
        assert part in close_fn, 'closing the telnet client: ' + part
    fail_branch = cp[cp.index('int action = telnet_auth_register_fail'):cp.index('telnet_write(passwordError')]
    assert fail_branch.count('telnet_close_client();') == 2 and 'if (action == TELNET_AUTH_CLOSE)' in fail_branch, 'both the closed-peer and the limit branches close the client'
    accept = cp[cp.index('fd_client = accept('):cp.index('FD_SET(fd_client, &fd_rd);')]
    assert 'telnet_conn_fails = 0;' in accept and 'tn_cr = 0;' in accept and 'telnet_fails = 0;' not in accept, 'per-connection counter reset on accept, the delay counter is kept'
    gate = cp[cp.index('/* input before login is only login text'):]
    gate = gate[:gate.index('switch (c) {')]
    assert 'if (haveAuth != TELNET_PASS_AUTH)' in gate and 'telnet_login_input(c, telnet_login' in gate and 'continue;' in gate, 'no telnet byte reaches the command switch before login'
    assert 'int may_wait = console && cyg_scheduler_read_lock() == 0;' in cp and 'waits = may_wait && ' in cp and 'TELNET_SEND_FULL && may_wait' in cp, 'telnet output never sleeps with the scheduler locked'
    off = cp[cp.index('/* telnet switched off with a session open'):cp.index('struct timeval wait_timeout = select_timeout;')]
    assert re.search(r'haveAuth == TELNET_PASS_AUTH\s*&& telnet_allowed_check_due\(cyg_current_time\(\), &telnet_last_check\)\s*&& !CFG_telnet_allowed\(\)', off), 'an open session is closed when telnet is switched off'
    assert off.index('telnet_write(telnetSwitchedOff') < off.index('size = 0;') < off.index('telnet_close_client();'), 'message, half typed command dropped, client closed'
    assert 'telnet_iac_feed(&telnet_iac, c)' in cp and cp.count('read(fd_client,') == 1, 'one telnet read per select round'
    # one bounded output path: a client that does not read cannot stop the console
    assert not re.search(r'(?<![\w])(write|send)\(fd_client,', cp) and cp.count('send(*(int *)ctx, msg, len, MSG_DONTWAIT)') == 1, 'a single function writes to the telnet client'
    assert 'telnet_send_all(' in cp and 'ioctl(fd_client, FIONBIO, &nonblock)' in cp, 'the client socket never blocks'
    printf_fn = cp[cp.index('void telnet_printf(char *message, int messagelen)\n{'):]
    printf_fn = printf_fn[:printf_fn.index('\n}\n')]
    assert 'telnet_write(message, messagelen);' in printf_fn and 'FD_' not in printf_fn and 'close(' not in printf_fn, 'telnet_printf leaves the close to get_cmd'
    assert 'telnet_lost || telnet_login_expired(' in cp, 'get_cmd closes lost and idle clients'
    assert 'ResponseOption[1] = telnet_option_reply(&telnet_iac, c);' in cp and 'if (ResponseOption[1])' in cp, 'telnet options answered by telnet_option_reply'
    ser_first = cp[cp.index('/* a serial byte is in c'):cp.index('fd_client = accept(')]
    assert 'if (FD_ISSET( ser0, &rd_res ))' in ser_first and 'FD_ZERO(&rd_res);' in ser_first and 'FD_SET(ser0, &rd_res);' in ser_first, 'a serial byte is not overwritten by the telnet client'
    assert cp.index('esc = console_esc_feed(&esc_state, c);') < cp.index('switch (c) {\n        	case 0x8:') and 'esc_f1' not in cp, 'the escape state is fed every console byte'
    assert re.search(r'telnet_iac_reset\(&telnet_iac\);\s*\{[^}]*telnet_write\(offer, telnet_option_offer\(&telnet_iac, offer\)\);\s*\}\s*telnet_write\(userName', cp), 'the echo is offered at connection, before the first prompt'
    assert 'if (telnet_echo_on(&telnet_iac))' in cp and 'telnet_echo_bytes(' in cp and 'isEACOMode' not in cp, 'echo only when the client accepted it'
    drv = (repo / 'ra305x_drivers/Jedi_7628/embedded/os/ecos/ap_ioctl.c').read_bytes().decode('latin1')
    assert 'r->rx_drops = pAd->ApCfg.MBSSID[0].RxDropCount;' in drv and 'r->entries = pAd->MacTab.Size;' in drv, 'ra0 drops and radio entries for the hourly line'
    assert 'r->rx_fifo_full = pAd->Counters8023.RxNoBuffer;' in drv, 'radio rx fifo full count for the hourly line'
    print('PASS: source assertions, telnet closes after 3 wrong passwords')

# Routed networks and isolation rules (init/net_extra.c)
with tempfile.TemporaryDirectory(prefix='tomada-net-tests-') as temp:
    binary = Path(temp) / 'net_extra_test'
    run('net_extra', ['gcc', '-std=gnu99', '-DNET_EXTRA_HOST_TEST', f'-I{router}/init', f'-I{router}/include', '-o', str(binary), str(repo / 'tools/net_extra_test.c')], check=True)
    run('net_extra', [str(binary)], check=True, stdout=subprocess.PIPE)
    print('PASS: Ethernet port isolation with all 7 networks in NAT')
    print('PASS: routed networks, address parsing and isolation rules (reach list, Internet, device access, via WireGuard, network 1 in bridge setups)')
    print('PASS: tunnel address /32 and /31 (wg0 as written, /24 for rules and forwarded packets)')

# Traffic rules (init/fw_rules.c): parsing, checks and the IPFilter lines
with tempfile.TemporaryDirectory(prefix='tomada-fw-rules-') as temp:
    binary = Path(temp) / 'fw_rules_test'
    run('fw_rules', ['gcc', '-std=gnu99', '-Wall', '-DFW_RULES_HOST_TEST', f'-I{router}/init', f'-I{router}/include', '-o', str(binary), str(repo / 'tools/fw_rules_test.c')], check=True)
    run('fw_rules', [str(binary)], check=True)

# Port forwarding (init/port_fwd.c): parsing, checks and the rdr and filter lines
with tempfile.TemporaryDirectory(prefix='tomada-port-fwd-') as temp:
    binary = Path(temp) / 'port_fwd_test'
    run('port_fwd', ['gcc', '-std=gnu99', '-Wall', '-DPORT_FWD_HOST_TEST', f'-I{router}/init', f'-I{router}/include', '-o', str(binary), str(repo / 'tools/port_fwd_test.c')], check=True)
    run('port_fwd', [str(binary)], check=True)

# Static routes (init/static_rt.c): parsing, checks and the RT_ENTRY values
with tempfile.TemporaryDirectory(prefix='tomada-static-rt-') as temp:
    binary = Path(temp) / 'static_rt_test'
    run('static_rt', ['gcc', '-std=gnu99', '-Wall', '-DSTATIC_RT_HOST_TEST', f'-I{router}/init', f'-I{router}/include', '-o', str(binary), str(repo / 'tools/static_rt_test.c')], check=True)
    run('static_rt', [str(binary)], check=True)

# Group of nodes (init/group.c): what is shared, how a member applies it, sealed messages
with tempfile.TemporaryDirectory(prefix='tomada-group-') as temp:
    binary = Path(temp) / 'group_test'
    run('group', ['gcc', '-std=gnu99', '-Wall', '-DGROUP_HOST_TEST', f'-I{router}/init', f'-I{router}/include', f'-I{router}/crypto', '-o', str(binary),
                    str(repo / 'tools/group_test.c'), str(router / 'crypto/aead.c'), str(router / 'crypto/blake2s.c'), str(router / 'crypto/sha2.c')], check=True)
    run('group', [str(binary)], check=True, stdout=subprocess.PIPE)
    print('PASS: group of nodes (shared settings and networks, what a member accepts, uplink following the shared network, member writes only the manifest, networks without gaps, LVG3: salted PBKDF2 key and id with fixed vectors, sealed announcements with the salt in the associated data, LVG2 recognised and refused, table of groups heard, truncation of packages and JSON, UTF-8 round trip, transfer, replay, when to fetch, commands, LAN check)')
    # the PC tool (_misc/tools/group_peer.py in this repository) and the
    # firmware make the same bytes from the same values and open each other's messages
    peer = next((d / '_misc/tools/group_peer.py' for d in repo_dirs if (d / '_misc/tools/group_peer.py').is_file()), None)
    if not selected('group'):
        print('SKIP: group interop with _misc/tools/group_peer.py (group not selected)')
    elif peer is None:
        print('SKIP: group interop with _misc/tools/group_peer.py (the repository is not next to the source tree)')
    else:
        import importlib.util
        spec = importlib.util.spec_from_file_location('group_peer', peer)
        gp = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(gp)
        sealed = run('group', [str(binary), 'seal'], check=True, stdout=subprocess.PIPE, text=True).stdout
        out = dict(line.split(' ', 1) for line in sealed.splitlines() if line)
        salt = bytes(range(0xa0, 0xb0))
        key = gp.derive_key('interop test passphrase', salt)
        gid = gp.group_id(key)
        assert key.hex() == out['key'] and gid.hex() == out['gid'], 'same key and group id from the same passphrase and salt (PBKDF2-HMAC-SHA256 in C and in Python)'
        run('group', ['python3', str(peer), 'selftest'], check=True, stdout=subprocess.PIPE, timeout=120)
        blob = b'#GROUP_SET=fw;time\nSYS_TZ_OFFSET=60\n'
        mac, nm = bytes.fromhex('021122334455'), b'\x22' * 16
        fields = dict(fw='3.6.7', uplink=2, uptime=3600, accept=(0x09, 0x05), flags=8, rssi=-61, rate=144, clients=3, channel=6, cpu=12, mem_kb=1234)
        assert gp.announce(key, gid, salt, 2, 7, b'\xab' * 16, mac, 'node-b', nonce=b'\x11' * 12, **fields).hex() == out['ann'], 'same announcement (the salt in the header and in the associated data)'
        assert gp.reply(key, gid, nm, 42, blob, 3, nonce=b'\x33' * 12).hex() == out['reply'], 'same reply'
        assert gp.request(gid, nm, mac).hex() == out['req'], 'same request'
        d = gp.parse_announce(key, gid, salt, bytes.fromhex(out['ann']))
        assert gp.parse_head(bytes.fromhex(out['ann'])) == (gid, salt) and gp.parse_announce(key, gid, salt[:-1] + b'\x00', bytes.fromhex(out['ann'])) is None
        assert d['role'] == 'member' and d['accept'] == 'wifi:1,3;time' and d['rssi'] == -61 and d['mem_kb'] == 1234 and d['fw'] == '3.6.7'
        assert gp.open_reply(key, gid, nm, bytes.fromhex(out['reply'])) == (42, 3, blob)
        ann = gp.announce(key, gid, salt, 2, 7, b'\xab' * 16, mac, 'node-b', **fields)
        run('group', [str(binary), 'open', ann.hex(), gp.reply(key, gid, nm, 42, blob, 3).hex()], check=True, stdout=subprocess.PIPE)
        print('PASS: group interop with _misc/tools/group_peer.py (same PBKDF2 key and id, same announcement, request and reply bytes; each side opens the other; the PC tool selftest)')

# 3.6.14: CFG_restore_text starts from the defaults (a key missing from the file is not kept)
cfgp_text = (router / 'cfg/cfg_prof.c').read_bytes().decode('latin1')
rs_start = cfgp_text.index('static int cfg_private_line(const char *l)')
rs_end = cfgp_text.index('void CFG_reset_default()')
with tempfile.TemporaryDirectory(prefix='tomada-cfg-restore-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_text((repo / 'tools/cfg_restore_test.c').read_text().replace('/* IMPLEMENTATION */', cfgp_text[rs_start:rs_end]))
    run('cfg_restore', ['gcc', '-std=gnu99', '-Wall', '-Werror=implicit-function-declaration', str(cfile), '-o', str(binary)], check=True)
    run('cfg_restore', [str(binary)], check=True)

# B12: at a restart only the internal state reaches the flash
cfgp_text = (router / 'cfg/cfg_prof.c').read_bytes().decode('latin1')
st_a = cfgp_text.index('/* Internal state: values the firmware')
st_b = cfgp_text.index('//----', st_a)
fd_a = cfgp_text.index('cfgobj * cfg_find( char * from')
fd_b = cfgp_text.index('\n}\n', fd_a) + 3
kp_a = cfgp_text.index('/* Before a restart only the internal state')
kp_b = cfgp_text.index('int CFG_commit(int id)')
with tempfile.TemporaryDirectory(prefix='tomada-cfg-state-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_text((repo / 'tools/cfg_state_test.c').read_text().replace('/* IMPLEMENTATION */', cfgp_text[st_a:st_b] + cfgp_text[fd_a:fd_b] + cfgp_text[kp_a:kp_b]))
    run('cfg_state', ['gcc', '-m32', '-std=gnu99', '-Wall', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('cfg_state', [str(binary)], check=True)
print('PASS: B12 restart saves only the internal state (user changes dropped, state kept, no write when nothing changed)')

# Request query table (httpd/src/http_api.c): no write past NUM_QUERYVAR entries, with 300 or 10000 '&'
api = (router / 'httpd/src/http_api.c').read_bytes().decode('latin1').replace('\r\n', '\n')
api_start = api.index('void query_init(http_req *req)')
api_end = api.index('\n}\n', api.index('void query_set(')) + 3
with tempfile.TemporaryDirectory(prefix='tomada-http-api-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_text((repo / 'tools/http_api_test.c').read_text().replace('/* IMPLEMENTATION */', api[api_start:api_end]))
    run('http_api', ['gcc', '-std=gnu99', '-Wall', str(cfile), '-o', str(binary)], check=True)
    run('http_api', [str(binary)], check=True)

# 3.6.9: URL decoding and the boundary search of http_api.c, built with AddressSanitizer
un_start = api.index('static int unescape_hex(int ch)')
un_end = api.index('\n}\n', api.index('static void unescape(char *si)')) + 3
cp_start = api.index('char *check_pattern(char *sp, int len, char *pattern)')
cp_end = api.index('\n}\n', cp_start) + 3
with tempfile.TemporaryDirectory(prefix='tomada-http-unescape-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_text((repo / 'tools/http_unescape_test.c').read_text().replace('/* IMPLEMENTATION */', api[un_start:un_end] + '\n' + api[cp_start:cp_end]))
    sanitize = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all']
    run('http_unescape', ['gcc', '-std=gnu99', '-Wall', *sanitize, str(cfile), '-o', str(binary)], check=True)
    run('http_unescape', [str(binary)], check=True)

# Stability fixes of 3.5.17: assertions on the sources that no host test can build
def c_function(text, signature):
    begin = text.index(signature)
    return text[begin:text.index('\n}\n', begin) + 3]

# a fragment of a function for a host test: a changed shape must say which cut to update
def cut_between(text, begin, end, what):
    assert text.count(begin) == 1, f'{what}: {begin.strip()!r} found {text.count(begin)} times, update the cut in tools/test_wifi_ui.py'
    start = text.index(begin)
    stop = text.find(end, start)
    assert stop >= 0, f'{what}: {end.strip()!r} not found after {begin.strip()!r}, update the cut in tools/test_wifi_ui.py'
    return text[start:stop]

# from a line to the brace that closes the block holding it, whatever follows
def cut_to_block_end(text, begin, what):
    assert text.count(begin) == 1, f'{what}: {begin.strip()!r} found {text.count(begin)} times, update the cut in tools/test_wifi_ui.py'
    start, depth = text.index(begin), 0
    for pos in range(start, len(text)):
        depth += {'{': 1, '}': -1}.get(text[pos], 0)
        if depth < 0:
            return text[start:text.rindex('\n', 0, pos) + 1]
    raise AssertionError(f'{what}: the block holding {begin.strip()!r} does not close, update the cut in tools/test_wifi_ui.py')

def source_of(rel):
    return (router / rel).read_bytes().decode('latin1').replace('\r\n', '\n')

# Read-only tokens: the page, its headers, the key in its three places
assert (router / 'websrc/web/token_apply.html').read_text() == '<% CGI_TOKEN_APPLY(); %>'
assert re.search(r'if \(!strcmp\(req->file, "token_apply\.html"\)\)\s+strcpy\(extra, "Cache-Control: no-store"\);', source_of('httpd/src/httpd.c')), 'token_apply: no-store'
assert re.search(r'CFG_SYS_API_TOKEN\s+CFG_SYS_\(249,CFG_TYPE_STR\)', source_of('include/cfg_id.h'))
assert 'CFG_STR_ENTRY_( SYS_API_TOKEN ),' in source_of('cfg/cfg_data.c') and '\nSYS_API_TOKEN=\n' in source_of('config/ap_router/outline/profile.txt')
token_cgi_src = c_function(source_of('websrc/cgi/cgi_v2/cgi_api.c'), 'void CGI_token_apply(http_req *req)')
assert 'diag_printf("token: %s\\n", generate ? "created" : "revoked");' in token_cgi_src and token_cgi_src.count('diag_printf') == 1, 'a token is never logged'
print('PASS: read-only tokens: page, no-store, configuration key')

# Recent events: the day is shown for the events of other days
assert 'sched_stamp(ewhen, unow, tz, t, sizeof(t));' in source_of('websrc/cgi/cgi_v2/cgi_api.c'), 'event time with its date'
assert re.search(r'\.events time\{[^}]*white-space:nowrap', source_of('websrc/web/index.css')), 'event date and time on one line'

# ES063: the settings save against a flash that fails or loses power at every erase and program
def cfg_cut(text, begin, end):
    start = text.index(begin)
    return text[start:text.index(end, start)]

def cfg_define(rel, name):
    return re.search(r'^#define[ \t]+%s(?=[\s(]).*$' % re.escape(name), (router / rel).read_bytes().decode('latin1'), re.M).group(0).rstrip()

drv_text = (router / 'drivers/flshdrv.c').read_bytes().decode('latin1')
constants_c = '\n'.join([cfg_define('include/cfg_id.h', n) for n in (
    'CFG_ID_', 'CFG_TYPE_INT', 'CFG_ID_STS', 'CFG_ID_HEADER', 'CFG_ID_CHKSUM', 'CFG_HEADER_MAGIC', 'CFG_MAX_OBJ_SZ', 'CFG_ETYPE')]
    + [cfg_define('cfg/cfg_prof.c', 'CFG_ID_END'), '#define CFG_EIDSTR -3', 'typedef unsigned int cfgid;'])
window_c = cfg_cut(drv_text, 'static volatile int flsh_config_window_open;', 'int flsh_config_is_open(void)')
window_c += cfg_cut(drv_text, 'int flsh_config_is_open(void)', '\n') + '\n'
driver_c = window_c + cfg_cut(drv_text, 'static int flsh_blank(', 'int flsh_block_start(')
list_c = cfg_cut(cfgp_text, 'static unsigned int chk_sum(', 'static unsigned int unalign_chk_sum(')
list_c += c_function(cfgp_text, 'cfgobj * cfg_find( char * from')
list_c += cfg_cut(cfgp_text, 'static cyg_mutex_t cfg_save_mx;', '/* Before a restart only the internal state')
load_c = c_function(cfgp_text, 'static int cfg_parse(char *from, int len, struct cfgobj_list_t *cfg_lp)\n{')
load_c += c_function(cfgp_text, 'int CFG_load(int id)\n{')
# what CFG_start does right after CFG_load, up to the factory defaults
assert re.search(r'err=CFG_load\(0\);\s*if \(!err && cfg_from_backup == 1\) \{', cfgp_text), 'the window is repaired right after the load'
repair_c = cfg_cut(cfgp_text, 'if (!err && cfg_from_backup == 1) {', 'if (err)')
FAKE_HEADERS = {
    'cyg/kernel/kapi.h': '',
    'cyg/infra/diag.h': 'int diag_printf(const char *format, ...);\n',
    'cyg/io/flash.h': '''typedef unsigned int cyg_flashaddr_t;
#define CYG_FLASH_ERR_OK 0
#define CYG_FLASH_ERR_PROGRAM 3
int cyg_flash_erase(cyg_flashaddr_t addr, unsigned int len, cyg_flashaddr_t *error);
int cyg_flash_program(cyg_flashaddr_t addr, const void *source, unsigned int len, cyg_flashaddr_t *error);
int cyg_flash_read(cyg_flashaddr_t addr, void *dest, unsigned int len, cyg_flashaddr_t *error);
''',
}
with tempfile.TemporaryDirectory(prefix='tomada-cfg-save-') as temp:
    for name, content in FAKE_HEADERS.items():
        (Path(temp) / name).parent.mkdir(parents=True, exist_ok=True)
        (Path(temp) / name).write_text(content)
    (Path(temp) / 'flash_policy.h').write_text((router / 'include/flash_policy.h').read_text())
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    harness_c = (repo / 'tools/cfg_save_test.c').read_text()
    for mark, part in (('CONSTANTS', constants_c), ('TYPES', cfg_cut(cfgp_text, 'typedef struct cfgobj_t', 'extern char _binary_profile_txt_start')),
                       ('FLASH_DRIVER', driver_c), ('LIST_AND_SAVE', list_c), ('LOAD', load_c),
                       ('REPAIR', repair_c)):
        assert harness_c.count('/* %s */\n' % mark) == 1, mark
        harness_c = harness_c.replace('/* %s */\n' % mark, part.replace('\r\n', '\n') + '\n')
    cfile.write_bytes(harness_c.encode('latin1'))
    # no -Wall: the extracted SDK code casts between pointers and unsigned int
    run('cfg_save', ['gcc', '-m32', '-std=gnu99', '-O1', '-w', '-Werror=implicit-function-declaration', '-fsanitize=address,undefined',
                     '-fno-sanitize-recover=all', '-I', temp, str(cfile), str(router / 'cfg/cfg_backup.c'), '-o', str(binary)], check=True)
    run('cfg_save', [str(binary)], check=True)

# the settings list in RAM never passes the end of cfg_data
list_limit_c = '\n'.join([cfg_define('include/cfg_id.h', n) for n in (
    'CFG_ID_TYPE', 'CFG_ID_MOD', 'CFG_ID_', 'CFG_TYPE_INT', 'CFG_TYPE_STR', 'CFG_TYPE_MAC', 'CFG_ID_STS', 'CFG_ID_HW',
    'CFG_ID_CHKSUM', 'CFG_MAX_OBJ_SZ', 'CFG_OBJ_SIZE', 'CFG_OK', 'CFG_ERANGE', 'CFG_INSERT', 'CFG_CHANGE', 'CFG_NFOUND', 'CFG_ID_IDX',
    'CFG_SYS_FMW_IDSTR', 'CFG_SYS_', 'CFG_SOC_', 'CFG_ID_SOC', 'CFG_ID_SYS')
    ] + [cfg_define('cfg/cfg_prof.c', 'CFG_ID_END'), 'typedef unsigned int cfgid;'])
cfgl_text = source_of('cfg/cfg_prof.c')
with tempfile.TemporaryDirectory(prefix='tomada-cfg-list-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    harness_c = (repo / 'tools/cfg_list_test.c').read_text()
    for mark, part in (('CONSTANTS', list_limit_c),
                       ('TYPES', cfg_cut(cfgl_text, 'typedef struct cfgobj_t', 'extern char _binary_profile_txt_start')),
                       ('LIST', c_function(cfgl_text, 'cfgobj * cfg_find( char * from, int len, int cid)')
                                + c_function(cfgl_text, 'int cfg_del(int id, int adj)\n{')
                                + c_function(cfgl_text, 'static int cfg_set(int id, void *val, int event)\n{')
                                + c_function(cfgl_text, 'static int cfg_parse(char *from, int len, struct cfgobj_list_t *cfg_lp)\n{'))):
        assert harness_c.count('/* %s */\n' % mark) == 1, mark
        harness_c = harness_c.replace('/* %s */\n' % mark, part + '\n')
    cfile.write_bytes(harness_c.encode('latin1'))
    # no -Wall: the extracted SDK code casts between pointers and unsigned int
    run('cfg_list', ['gcc', '-m32', '-std=gnu99', '-O1', '-w', '-Werror=implicit-function-declaration',
                     '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('cfg_list', [str(binary)], check=True)

# BS137: every setting a backup can hold has a name that reads back, static routes included
names_c = c_function(cfgl_text, 'static int cfg_name_id(const char *var, int len)\n{')
names_c += c_function(cfgl_text, 'int CFG_str2id(char * var)\n{') + c_function(cfgl_text, 'char * CFG_id2str(int id)\n{')
table_c = source_of('cfg/cfg_data.c')
table_c = table_c[table_c.index('struct cfgid_str_t cfgid_str_table[]='):]
with tempfile.TemporaryDirectory(prefix='tomada-cfg-names-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    for header in ('cfg_id.h', 'static_rt.h', 'ipv4_strict.h'):
        (Path(temp) / header).write_bytes((router / 'include' / header).read_bytes())
    harness_c = (repo / 'tools/cfg_names_test.c').read_text()
    for mark, part in (('TABLE', table_c),
                       ('CONSTANTS', '\n'.join([cfg_define('include/cfg_def.h', 'CFG_PROFILE_HEADER_LEN'), cfg_define('cfg/cfg_prof.c', 'CFG_ID_END')])),
                       ('TYPES', cfg_cut(cfgl_text, 'typedef struct cfgobj_t', 'extern char _binary_profile_txt_start')),
                       ('CODE', c_function(cfgl_text, 'cfgobj * cfg_find( char * from, int len, int cid)')
                                + c_function(cfgl_text, 'int cfg_del(int id, int adj)\n{')
                                + 'int CFG_del(int id) { return cfg_del(id, 1); }\n'
                                + c_function(cfgl_text, 'static int cfg_set(int id, void *val, int event)\n{')
                                + 'int CFG_set(int id, void *val);\n'
                                + c_function(cfgl_text, 'static int cid_ok(int id)\n{')
                                + names_c
                                + c_function(cfgl_text, 'static int cfg_is_state_key(unsigned int cid)\n{')
                                + c_function(cfgl_text, 'unsigned int CFG_revision(void)\n{')
                                + c_function(cfgl_text, 'int CFG_write_prof(char * file, int max)\n{')
                                + c_function(cfgl_text, 'int CFG_read_prof(char * file, int size)\n{'))):
        assert harness_c.count('/* %s */\n' % mark) == 1, mark
        harness_c = harness_c.replace('/* %s */\n' % mark, part + '\n')
    cfile.write_bytes(harness_c.encode('latin1'))
    # no -Wall: the extracted SDK code casts between pointers and unsigned int
    run('cfg_names', ['gcc', '-m32', '-std=gnu99', '-O1', '-w', '-Werror=implicit-function-declaration', '-fsanitize=address,undefined',
                      '-fno-sanitize-recover=all', '-DSTATIC_RT_HOST_TEST', '-I', temp, f'-I{router}/init', str(cfile),
                      str(router / 'init/static_rt.c'), '-o', str(binary)], check=True)
    run('cfg_names', [str(binary)], check=True)

# BU139: every handler that saves checks the revision of the page first, and httpd reads it
for name in re.findall(r'^void (CGI_[a-z_]+_apply)\(http_req \*req\)', source, re.M):
    if name != 'CGI_firmware_apply':
        body = c_function(source.replace('\r\n', '\n'), 'void %s(http_req *req)\n{' % name)
        assert re.search(r'POST required[^\n]*\n\s*if \(cfg_page_stale\(req\)\) return;', body), name + ': stale page not refused'
assert 'strncasecmp(line, "X-Settings-Rev:", 15) == 0' in source_of('httpd/src/httpd.c') and 'req->settings_rev = cp;' in source_of('httpd/src/httpd.c')

# BS129/BS106: the factory block has a size limit, a refused CFG_set is reported by CFG_read_prof,
# and the backup is formatted from a copy of the list
CFG_EXTRA_C = r'''
#include <assert.h>
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <arpa/inet.h>
#include <netinet/ether.h>
typedef unsigned int cfgid;
typedef struct cfgobj_t { unsigned int cid, len; } cfgobj;
typedef struct cfgobj_list_t { cfgobj *head; int len, num; } cfgobj_list;
enum { CFG_TYPE_INT = 1, CFG_TYPE_STR, CFG_TYPE_IP, CFG_TYPE_MAC };
#define CFG_ID_TYPE(id) (((id) >> 8) & 0xff)
#define CFG_ERANGE (-3)
#define CFG_OK 0
#define CFG_INSERT 1
#define CFG_CHANGE 2
#define CFG_DNS_SVR 0x100
#define CFG_ID_HEADER 0
#define CFG_ID_CHKSUM 0x7000000
#define CFG_PROFILE_HEADER "#PROFILE"
#define CFG_PROFILE_VER "#VER_2_1"
#define CFG_LOCK() (locked++)
#define CFG_UNLOCK() (locked--)
#define cfg_log(...) do {} while (0)
#define diag_printf(...) do {} while (0)
static int locked, erases, set_rc;
static unsigned char cfg_factory_blk[64];
static cfgobj_list cfg_list, cfg_list_boot;
static unsigned int flsh_cfg_boot_off;
static int cid_ok(int id) { return id != 0; }
static void flsh_erase(unsigned int off, int len) { (void)off; (void)len; erases++; }
static void flsh_write(unsigned int off, unsigned int buf, int len) { (void)off; (void)buf; assert(len <= (int)sizeof(cfg_factory_blk)); }
static int CFG_set(int id, void *v) { (void)id; (void)v; return set_rc; }
static int CFG_str2id(char *v) { return !strcmp(v, "S") ? 0x201 : !strcmp(v, "N") ? 0x101 : !strcmp(v, "A") ? 0x301 : !strcmp(v, "M") ? 0x401 : 0; }
static char *CFG_id2str(int id) { (void)id; return (char *)"S"; }
#define RT_ROUTES_MAX 16
#define CFG_RT_ENTRY 0x501
struct rt_route { int on; };
static int rt_entry_parse(const char *e, struct rt_route *r) { (void)e; (void)r; return -1; }
/* IMPLEMENTATION */
int main(void)
{
	static unsigned int store[32];
	char text[1024], prof[64];
	const char *line[] = { "S=x", "N=1", "A=10.0.0.1", "M=0:1:2:3:4:5" };
	int i, n, len;

	cfg_list_boot.head = (cfgobj *)cfg_factory_blk;
	/* 8 + 40 bytes fit in the 64 of the block */
	memset(text, 0, sizeof text);
	memset(text, 'a', 39);
	assert(CFG_set2(0x201, text) == CFG_INSERT && cfg_list_boot.len == 48 && erases == 1);
	assert(CFG_set2(0x202, text) == CFG_ERANGE && "no room for a second item");
	memset(text, 'b', 60);
	assert(CFG_set2(0x201, text) == CFG_ERANGE && "no room for a longer value");
	assert(cfg_list_boot.len == 48 && cfg_list_boot.num == 1 && erases == 1);
	assert(cfg_factory_blk[8] == 'a');

	for (set_rc = -3, i = 0; i < 4; i++) {
		n = sprintf(prof, "#PROFILE\n%s\n", line[i]);
		assert(CFG_read_prof(prof, n) == -1);
	}
	set_rc = 0;
	n = sprintf(prof, "#PROFILE\nS=x\nN=1\n");
	assert(CFG_read_prof(prof, n) == 0);

	store[0] = 0x201; store[1] = 4; memcpy(&store[2], "one", 4);
	cfg_list.head = (cfgobj *)store; cfg_list.len = 12; cfg_list.num = 1;
	len = CFG_write_prof(text, 500);
	assert(len > 0 && !strcmp(text, "#PROFILE\n#VER_2_1\nS=one\n\n") && locked == 0);
	return 0;
}
'''
extra = (c_function(cfgl_text, 'int CFG_set2(int cid, void *val)\n{')
         + c_function(cfgl_text, 'int CFG_read_prof(char * file, int size)\n{')
         + c_function(cfgl_text, 'int CFG_write_prof(char * file, int max)\n{'))
with tempfile.TemporaryDirectory(prefix='tomada-cfg-extra-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_bytes(CFG_EXTRA_C.replace('/* IMPLEMENTATION */', extra).encode('latin1'))
    run('cfg_list', ['gcc', '-m32', '-std=gnu99', '-O1', '-w', '-Werror=implicit-function-declaration',
                      '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('cfg_list', [str(binary)], check=True)
assert 'CFG_LOCK();' in c_function(cfgl_text, 'int CFG_write_prof(char * file, int max)\n{'), 'backup snapshot under the lock'

with tempfile.TemporaryDirectory(prefix='tomada-reboot-guard-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    guard_c = (router / 'init/mon_task.c').read_bytes().decode('latin1').replace('\r\n', '\n')
    start = guard_c.index('static int mon_reboot_allowed(void)\n{')
    guard_c = guard_c[start:guard_c.index('\n}\n', start) + 3]
    cfile.write_bytes((repo / 'tools/reboot_guard_test.c').read_text().replace('/* IMPLEMENTATION */', guard_c).encode('latin1'))
    run('reboot_guard', ['gcc', '-std=gnu99', '-Wall', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('reboot_guard', [str(binary)], check=True)

# Pending connections of the web server (httpd/src/httpd.c): silent ones never reach the worker
with tempfile.TemporaryDirectory(prefix='tomada-httpd-pend-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    pend_c = (router / 'httpd/src/httpd.c').read_bytes().decode('latin1').replace('\r\n', '\n')
    pend_c = pend_c[pend_c.index('#define HTTPD_PEND_MAX'):pend_c.index('void HTTPD_daemon(cyg_addrword_t data)\n{')]
    cfile.write_bytes((repo / 'tools/httpd_pend_test.c').read_text().replace('/* IMPLEMENTATION */', pend_c).encode('latin1'))
    run('httpd_pend', ['gcc', '-std=gnu99', '-Wall', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('httpd_pend', [str(binary)], check=True)

# Output of the web server: a slow reader is reset, the server's own time does not count
with tempfile.TemporaryDirectory(prefix='tomada-httpd-deadline-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    out_c = (router / 'httpd/src/httpd.c').read_bytes().decode('latin1').replace('\r\n', '\n')
    out_c = out_c[out_c.index('#define HTTPD_OUT_BUF'):out_c.index('/* 1 if the form body names')]
    cfile.write_bytes((repo / 'tools/httpd_deadline_test.c').read_text().replace('/* IMPLEMENTATION */', out_c).encode('latin1'))
    run('httpd_deadline', ['gcc', '-std=gnu99', '-Wall', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('httpd_deadline', [str(binary)], check=True)

# TCP timers: connections closed by the application give their socket back quickly
with tempfile.TemporaryDirectory(prefix='tomada-tcp-orphan-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    timer_c = (router / 'tcpip/sys/netinet/tcp_timer.c').read_bytes().decode('latin1').replace('\r\n', '\n')
    orphan_c = timer_c[timer_c.index('static int\ttcp_keepcnt'):timer_c.index('int\ttcp_syn_backoff')]
    msl_c = timer_c[timer_c.index('void\ntcp_timer_2msl('):timer_c.index('void\ntcp_timer_keep(')]
    cfile.write_bytes((repo / 'tools/tcp_orphan_test.c').read_text().replace('/* IMPLEMENTATION */', orphan_c + msl_c).encode('latin1'))
    run('tcp_orphan', ['gcc', '-std=gnu99', '-Wall', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('tcp_orphan', [str(binary)], check=True)

# SNTP clock helpers (wg/wg_time.h): NTP to UNIX around 2036, 2038 and 2106, reply validation
with tempfile.TemporaryDirectory(prefix='tomada-wg-time-tests-') as temp:
    binary = Path(temp) / 'wg_time_test'
    run('wg_time', ['gcc', '-std=gnu99', '-Wall', '-o', str(binary), str(repo / 'tools/wg_time_test.c')], check=True)
    run('wg_time', [str(binary)], check=True)

# WireGuard: the time from the WSS server's Date where NTP is blocked (wg/wg_ecos.c, tools/wg_server_time_test.c)
wg_srv_src = source_of('wg/wg_ecos.c')
wg_srv_parts = '\n'.join([re.search(r'^#define WSS_SNTP_TRIES.*$', wg_srv_src, re.M).group(0),
    c_function(wg_srv_src, 'static int sntp_ask('), c_function(wg_srv_src, 'static int sntp_sync(int feed_wd)'),
    c_function(wg_srv_src, 'unsigned long wg_ecos_unix_time(int sync)'), c_function(wg_srv_src, 'static void timestamp('),
    c_function(wg_srv_src, 'static void server_time('), c_function(wg_srv_src, 'static int wss_connect(void)\n{'),
    'static void boot_wait(void)\n{\nconst char *host = "peer.example";\nuint8_t ip[4];\nint tries;\n'
    + cfg_cut(wg_srv_src, 'set_status(WG_CLOCK, "Waiting', 'memset(&peer_addr, 0, sizeof peer_addr);\n\tpeer_addr.sin_len = sizeof peer_addr;\n\tpeer_addr.sin_family') + '}\n'])
with tempfile.TemporaryDirectory(prefix='tomada-wg-server-time-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_text((repo / 'tools/wg_server_time_test.c').read_text().replace('/* IMPLEMENTATION */', wg_srv_parts))
    run('wg_time', ['gcc', '-std=gnu99', '-Wall', '-Wno-unused', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', f'-I{router}/wg', str(cfile), '-o', str(binary)], check=True)
    run('wg_time', [str(binary)], check=True)

# time budget of one SNTP attempt (wg/wg_sntp_budget.h)
with tempfile.TemporaryDirectory(prefix='tomada-sntp-budget-tests-') as temp:
    binary = Path(temp) / 'sntp_budget_test'
    run('sntp_budget', ['gcc', '-std=gnu99', '-Wall', '-o', str(binary), str(repo / 'tools/sntp_budget_test.c')], check=True)
    run('sntp_budget', [str(binary)], check=True)
wg_ecos_src = source_of('wg/wg_ecos.c')
with tempfile.TemporaryDirectory(prefix='tomada-time-server-tests-') as temp:
    cfile = Path(temp) / 'time_server_test.c'
    binary = Path(temp) / 'time_server_test'
    cfile.write_text((repo / 'tools/time_server_test.c').read_text().replace('/* IMPLEMENTATION */', c_function(wg_ecos_src, 'static int sntp_sync(int feed_wd)')))
    run('time_server', ['gcc', '-std=gnu99', '-Wall', f'-I{router}/include', '-o', str(binary), str(cfile)], check=True)
    run('time_server', [str(binary)], check=True)
assert 'time_server_ok(ntp)' in source_of('websrc/cgi/cgi_v2/cgi_api.c') and '\nSYS_NTPSRV=\n' in source_of('config/ap_router/outline/profile.txt'), 'time server: checked at save, none by default'
assert '#include "wg_sntp_budget.h"' in wg_ecos_src and 'wg_sntp_left(' in c_function(wg_ecos_src, 'static int sntp_sync(int feed_wd)'), 'sntp_sync uses the attempt budget'
assert 'if (feed_wd)' in c_function(wg_ecos_src, 'static int sntp_sync(int feed_wd)') and 'wd_alive(WD_SCHED)' in c_function(wg_ecos_src, 'static int sntp_sync(int feed_wd)'), 'sntp_sync feeds the watchdog after each server only when asked'
assert 'sntp_sync(1)' in wg_ecos_src and 'sntp_sync(0)' in wg_ecos_src, 'only the sched path (wg_ecos_unix_time) feeds WD_SCHED, the WireGuard thread does not'
assert 'wg_sntp_rcv_timeout(' in c_function(wg_ecos_src, 'static int sntp_ask('), 'sntp_ask bounds the receive wait'

# wg0 attached once, address retried without restarting the device (wg/wg_ecos.c)
wg_boot_if = cfg_cut(wg_ecos_src, '/* interface first', 'set_status(WG_CLOCK')
assert 'watchdog_tick' not in wg_boot_if and 'mon_snd_cmd' not in wg_boot_if, 'no restart while the address setup fails'
wg_if_setup = '\n'.join(['static int if_attached;', 'static int if_ready;',
                         c_function(wg_ecos_src, 'static int if_setup('),
                         c_function(wg_ecos_src, 'static void early_interface(void)'),
                         'static void boot_interface(struct ip_set addr)\n{\nint tries;\n' + cfg_cut(wg_ecos_src, '/* interface first', 'set_status(WG_CLOCK') + '}\n',
                         '#define RESET (if_ready = if_attached = 0)'])
with tempfile.TemporaryDirectory(prefix='tomada-wg-if-tests-') as temp:
    cfile = Path(temp) / 'wg_if_setup_test.c'
    binary = Path(temp) / 'wg_if_setup_test'
    cfile.write_text((repo / 'tools/wg_if_setup_test.c').read_text().replace('/* IMPLEMENTATION */', wg_if_setup))
    run('wg', ['gcc', '-std=gnu99', '-Wall', '-o', str(binary), str(cfile)], check=True)
    run('wg', [str(binary)], check=True)

# PPPoE dial-on-demand trigger (ipfilter/fil.c): built with the dial-up modules only, and no settings lookup for packets that cannot use it
assert '#include <sys_status.h>' in source_of('ipfilter/fil.c') and '#include <config.h>' in source_of('include/sys_status.h') and '#include <autoconf.h>' in source_of('include/config.h'), 'the CONFIG_ macros reach fil.c'
dialup = cfg_cut(source_of('ipfilter/fil.c'), '// 2009-08-28: fix connect-on-demand', '/* 19/02/04 Roger')
with tempfile.TemporaryDirectory(prefix='tomada-dialup-tests-') as temp:
    cfile = Path(temp) / 'dialup_test.c'
    binary = Path(temp) / 'dialup_test'
    cfile.write_text((repo / 'tools/dialup_test.c').read_text().replace('/* IMPLEMENTATION */', dialup))
    for flags in ([], ['-DCONFIG_PPPOE'], ['-DCONFIG_L2TP'], ['-DCONFIG_PPTP'], ['-DCONFIG_PPTP', '-DCONFIG_PPTP_PPPOE']):
        run('dialup', ['gcc', '-std=gnu99', '-Wall', '-o', str(binary), str(cfile)] + flags, check=True)
        run('dialup', [str(binary)], check=True)

# HTTP Date format (httpd/include/http_date.h): 1970, 2038, 2100 and 2106 with an unsigned time
with tempfile.TemporaryDirectory(prefix='tomada-httpd-date-tests-') as temp:
    binary = Path(temp) / 'httpd_date_test'
    run('httpd_date', ['gcc', '-std=gnu99', '-Wall', '-DHTTPD_DATE_HOST_TEST', f'-I{router}/httpd/include', '-o', str(binary), str(repo / 'tools/httpd_date_test.c')], check=True)
    run('httpd_date', [str(binary)], check=True)

# Content-Type code of the web server (httpd/include/http_mime.h): table, charset, JSON pages
with tempfile.TemporaryDirectory(prefix='tomada-httpd-mime-tests-') as temp:
    binary = Path(temp) / 'httpd_mime_test'
    run('httpd_mime', ['gcc', '-std=gnu99', '-Wall', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', f'-I{router}/httpd/include', '-o', str(binary), str(repo / 'tools/httpd_mime_test.c')], check=True)
    run('httpd_mime', [str(binary)], check=True)

diag15 = (router.parent.parent / 'packages/infra/v3_0/src/diag.cxx').read_bytes().decode('latin1').replace('\r\n', '\n')
diag15_start = diag15.index('static cyg_bool diag_check_string(')
diag15_end = diag15.index('void\ndiag_vdump_buf_with_offset(')
with tempfile.TemporaryDirectory(prefix='tomada-diag-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_text((repo / 'tools/diag_test.c').read_text().replace('/* IMPLEMENTATION */', diag15[diag15_start:diag15_end]))
    sanitize = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all']
    run('diag', ['gcc', '-std=gnu99', '-Wall', '-Wno-pointer-to-int-cast', '-Wno-unused-but-set-variable', '-Wno-shift-count-overflow', *sanitize, str(cfile), '-o', str(binary)], check=True)
    run('diag', [str(binary)], check=True)
vprintf15 = diag15[diag15.index('_vprintf(void (*putc)'):diag15.index('struct _sputc_info')]
assert 'int console = (putc != _sputc);' in vprintf15 and 'if (console && !diag_check_string(fmt, -1))' in vprintf15 and 'else if (console && !diag_check_string(cp, right_prec))' in vprintf15, 'diag: the printable checks apply to the console only, not to buffers'
assert "if (c == '*')" in vprintf15 and vprintf15.count('va_arg(ap, int)') >= 3 and '(right_prec < 0 || length < right_prec) && cp[length]' in vprintf15, 'diag: * width and precision; %s reads at most the precision'
sp15 = diag15[diag15.index('struct _sputc_info'):diag15.index('int\ndiag_printf(')]
nul15 = "buf[0] = '\\0';"
assert sp15.count(nul15) == 3 and 'info.len == 0 && len > 0' in sp15, 'diag: NUL for an empty output'
assert sp15.index(nul15) > sp15.index('_vprintf(_sputc'), 'diag: the NUL of an empty output is written after _vprintf'
assert 'info.max = 1023;' in sp15 and sp15.count('return (info.len);') == 3, 'diag: 1023 + NUL limit (1024 bytes) and return value unchanged'
assert "(unsigned char)c < ' ' || c == 0x7f" in diag15, 'diag: bytes >= 0x80 (UTF-8) pass the printable check'

# diag_check_string of the Wi-Fi driver console printer accepts UTF-8 (SSIDs), both driver trees
for drv_rt in ('ra305x_drivers/Jedi_7628/embedded/os/ecos/rt_ecos.c', 'ra305x_drivers/wireless_ra305x/os/ecos/rt_ecos.c'):
    rt_src = (router.parent.parent / drv_rt).read_bytes().decode('latin1').replace('\r\n', '\n')
    rt_part = rt_src[rt_src.index('static cyg_bool diag_check_string('):rt_src.index('static int _vprintf(')]
    with tempfile.TemporaryDirectory(prefix='tomada-rtecos-') as temp:
        cfile = Path(temp) / 'test.c'
        binary = Path(temp) / 'test'
        cfile.write_text((repo / 'tools/rt_ecos_check_test.c').read_text().replace('/* IMPLEMENTATION */', rt_part))
        run('rt_ecos', ['gcc', '-std=gnu99', '-Wall', '-o', str(binary), str(cfile)], check=True)
        run('rt_ecos', [str(binary)], check=True)

# B58 / B6: sources
cmm_info = (router.parent.parent / 'ra305x_drivers/Jedi_7628/embedded/common/cmm_info.c').read_text(errors='replace')
assert 'if (arg && strlen(arg)) {\n\t\tidx = simple_strtoul(arg, NULL, 10);\n\t\tstart = end = idx;' in cmm_info, 'show wtbl without =N must not call strlen(NULL)'
assert 'if (arg == NULL)\n\t\treturn FALSE;\n\n\tMTWF_LOG(DBG_CAT_ALL, DBG_SUBCAT_ALL, DBG_LVL_OFF, ("%s(): Input string' in cmm_info, 'show stainfo needs an argument'
assert 'void web_%s(http_req *req, void *datap)' in (router / 'webpages/webcomp_sin.c').read_text(errors='replace'), 'generated web functions match the fileFunc type'
print('PASS: 3.6.15 diag_printf family: any byte in %s into a buffer, * width and precision, %.Ns, NUL for an empty output')

# PBKDF2-HMAC-SHA256 (crypto/sha2.c): RFC 7914 vectors, known vectors, parameter errors
with tempfile.TemporaryDirectory(prefix='tomada-pbkdf2-') as temp:
    binary = Path(temp) / 'pbkdf2_test'
    run('pbkdf2', ['gcc', '-O2', '-std=gnu99', '-Wall', f'-I{router}/crypto', '-o', str(binary),
                    str(repo / 'tools/pbkdf2_test.c'), str(router / 'crypto/sha2.c'), str(router / 'crypto/aead.c')], check=True)
    run('pbkdf2', [str(binary)], check=True)
    print('PASS: PBKDF2-HMAC-SHA256 (RFC 7914 vectors, c=1/2/4096/20000, long keys and salts, several output lengths, parameter errors)')

ping_src = source_of('lib/ping.c')
assert 'snprintf(SavePingResult, sizeof(SavePingResult),' in ping_src and 'sprintf(SavePingResult' not in ping_src, 'the ping result is bounded'
assert 'from.sin_addr.s_addr == to->sin_addr.s_addr' in c_function(ping_src, 'int icmp_ping ('), 'only the queried host answers a ping'
sched_src = source_of('init/sched.c')
assert 'memset(off_now, 0, sizeof off_now);' in c_function(sched_src, 'void sched_net_reset(void)'+chr(10)+'{'), 'the reset forgets every network'
wstart = c_function(source_of('init/lan_start.c'), 'int Wireless_start()')
assert wstart.index('net_extra_apply();') < wstart.index('sched_net_reset();') < wstart.index('return 0;'), 'Wireless_start forgets the schedule state at its end'
policy = c_function(source_of('init/net_extra.c'), 'static void policy_setup(')
assert 'net_extra_wg_net(&env->wg_ip, &env->wg_mask);' in source_of('init/fw_rules.c') and 'net_extra_wg_parse(v, &env->wg_ip, &wg_mask) >= 0' in source_of('init/port_fwd.c'), 'traffic rules and port forwarding know a /31 or /32 tunnel address'
assert 'memset(src, 0, sizeof src)' in policy and 'memcpy(wg_src_ifp, src, sizeof wg_src_ifp)' in policy and 'wg_src_eth = eth_ifp;' in policy
assert 'ip_policy_nexthop = any ? policy_nexthop : NULL;' in policy and 'ip_policy_nexthop = NULL;' not in policy, 'policy routing off only when no network goes via WireGuard'
assert 'net_extra_upstream_check();\n\t\tnet_extra_dns_refresh();' in source_of('init/wan_start.c'), 'a new WAN address: DNS of the NAT networks chosen again'
lan_changed = c_function(source_of('init/net_extra.c'), 'void net_extra_lan_changed(void)')
assert lan_changed.count('splimp()') == 2 and lan_changed.count('flush_fcache();') == 2 and lan_changed.count('splx(s);') == 2 and 'CFG_get(CFG_FW_EN, &val);' in lan_changed, 'firewall reload as in fw_rules_reload'
assert 'static unsigned char btn_stack[8192];' in source_of('init/btn_func.c')
httpd_src = source_of('httpd/src/httpd.c')
assert 'HTTPD_SEND_TIMEOUT_S * 100' in httpd_src and 'httpd_out_start(req->conn_fd);' in httpd_src and 'fdopen(' not in httpd_src, 'non-blocking output with a limit on a send without progress'
assert 'httpd_read_by(req, buf, MIN(sizeof(buf), total_len - c), body_deadline)' in httpd_src and 'body_deadline = cyg_current_time() + HTTPD_BODY_TICKS_BASE' in httpd_src, 'overall deadline for the POST body'
print('PASS: 3.5.17 stability fixes (ping bounds, schedule reset, policy routing reset, firewall reload, button stack, HTTP timeouts)')
diag = source_of('websrc/cgi/cgi_v2/cgi_api.c')
assert r'WEB_printf(req, "ping %d: <10 ms\n", i + 1);' in diag and 'if (rtt == 0)' in diag, 'a reply within one 10 ms tick is shown as <10 ms'
print('PASS: 3.5.18 ping times below the 10 ms timer step (<10 ms)')
# 3.6.4: group of nodes wired into the firmware
cfg_ids = source_of('include/cfg_id.h')
for i, k in enumerate(['ROLE', 'KEY', 'SET', 'GEN', 'MANAGED']):
    assert re.search(r'#define CFG_SYS_GROUP_%s\s+CFG_SYS_\(%d,CFG_TYPE_STR\)' % (k, 210 + i), cfg_ids), k
    assert f'CFG_STR_ENTRY_( SYS_GROUP_{k} )' in source_of('cfg/cfg_data.c') and f'\nSYS_GROUP_{k}=\n' in source_of('config/ap_router/outline/profile.txt'), k
assert len(re.findall(r'CFG_SYS_\(21[0-4],', cfg_ids)) == 5, 'indexes 210-214 used once'
assert 'group_start();' in source_of('init/main.c') and ' group.o' in source_of('init/Makefile') and 'CFLAGS_group.o' in source_of('init/Makefile')
group_src = source_of('init/group.c')
keys = c_function(group_src, 'static int grp_keys(')
lists = group_src[group_src.index('static const char *const grp_clients[]'):group_src.index('static int grp_list_keys(')]
assert all(w not in keys + lists for w in ('ApCli', 'SYS_NAME', 'SYS_GROUP', 'PFWD', 'WG_', 'Channel', 'SYS_RESTART', 'SYS_NTP')), 'never shared'
assert 'if (n >= 2)' in keys, 'network 1 address settings are not shared'
assert c_function(group_src, 'static void grp_serve(').count('grp_on_lan(from.sin_addr.s_addr)') == 1 and 'n > 0 && grp_on_lan(from.sin_addr.s_addr)' in group_src, 'only the LAN talks to the group'
start = c_function(group_src, 'void group_start(void)')
assert start.index('return;\t\t/* no role') < start.index('cyg_thread_create'), 'no thread without a role'
assert (router / 'websrc/web/group_state.html').read_text() == '<% CGI_GROUP_STATE(); %>' and (router / 'websrc/web/group_apply.html').read_text() == '<% CGI_GROUP_APPLY(); %>'
apply_cgi = c_function(diag, 'void CGI_group_apply(http_req *req)')
assert apply_cgi.index('CFG_SYS_ADMPASS') < apply_cgi.index('group_set_pass'), 'a role needs an admin password (the passphrase is handed over only after that check)'
assert '\\"group_managed\\"' in diag and 'CGI_group_state' in source_of('include/cgi_api.h')
print('PASS: 3.6.4 group of nodes in the firmware (keys 210-214, start, never-shared settings, endpoints, admin password)')
print('PASS: 3.6.5 Overview and connection panes')
# 3.6.7: protocol LVG2, what a member accepts (key 215), commands, save lock
assert re.search(r'#define CFG_SYS_GROUP_ACCEPT\s+CFG_SYS_\(215,CFG_TYPE_STR\)', cfg_ids) and len(re.findall(r'CFG_SYS_\(215,', cfg_ids)) == 1
assert 'CFG_STR_ENTRY_( SYS_GROUP_ACCEPT )' in source_of('cfg/cfg_data.c') and '\nSYS_GROUP_ACCEPT=\n' in source_of('config/ap_router/outline/profile.txt')
assert "{ 'L', 'V', 'G', '3' }" in group_src, 'protocol v3 magic (3.6.15; v2 only to recognise an old device)'
commit = c_function(diag, 'static int cfg_commit_save(void)')
assert commit.index('group_cfg_lock();') < commit.index('CFG_commit') and 'group_cfg_unlock();' in commit, 'page saves and group saves do not overlap'
assert 'group_reboot_minutes()' in sched_src, 'members restart some minutes after the shared time'
for d in repo_dirs:
    gi = (d / '.gitignore').read_text().splitlines()
    assert '*.grp' in gi, 'group packages (passwords) stay out of git'
    assert '_misc/build/' in gi and '_misc/release/' in gi, 'local build and release folders stay out of git'
    break
else:
    print('SKIP: .gitignore check (the repository is not next to the source tree)')
print('PASS: 3.6.7 group: accept key 215, commands, save lock, restart offset, package files outside git (protocol now LVG3, see 3.6.15)')
css = parts['index.css']
assert 'a.mini-link{' in css, 'group actions: small buttons, as in the clients table (one row since 3.6.12)'
print('PASS: 3.6.8 group device actions styled as the Wi-Fi client buttons')
# 3.6.9: stability and efficiency fixes that no host test can build
auth = source_of('websrc/auth/auth_v2/auth_check.c')
uc = c_function(auth, 'void user_config(int lan_updated, int wan_updated)')
assert 'char username[sizeof(userinfo[0].username)], passwd[sizeof(userinfo[0].passwd)];' in uc and 'CFG_get(' not in uc, 'admin credentials read into buffers of their size'
cfgp = source_of('cfg/cfg_prof.c')
save = c_function(cfgp, 'int CFG_save(int id)')
assert 'cfg_save_owner != cyg_thread_self()' in save and 'memcpy(snap, cfg_list.head' in save and '(unsigned int)snap , len)' in save, 'one save at a time, from a snapshot'
assert 'CFG_LOCK();\n        writing_started=1;\n        rc=flsh_erase' not in save, 'the scheduler stays unlocked during the erase'
user = c_function(cfgp, 'int CFG_save_user(void)\n{')
assert user.index('cfg_save_lock();') < user.index('flsh_config_window(1);') and user.index('flsh_config_window(0);') < user.index('cfg_save_unlock();')
assert 'flsh_blank(pBuffer, addr - baddr)' in source_of('drivers/flshdrv.c'), 'blank parts of the sector are not programmed back'
assert "body.set('COMMAND', cmd);" in parts['group.js'] and "body.set('CMD'" not in parts['group.js']
assert 'WEB_query(req,"COMMAND")' in c_function(diag, 'void CGI_group_apply(http_req *req)') and 'WEB_query(req,"CMD")' not in c_function(diag, 'void CGI_group_apply(http_req *req)'), 'group commands never go through CGI_do_cmd'
httpd_src = source_of('httpd/src/httpd.c')
assert 'group_cfg_lock();\n\t\tdo_file(req);\n\t\tgroup_cfg_unlock();' in httpd_src, 'a POST and the group do not change settings at the same time'
assert '"[http]: file \\"%.64s\\" not found\\n"' in httpd_src and 'last_nf' in httpd_src, 'not-found lines cut and rate limited'
httpd_src = source_of('httpd/src/httpd.c')
hdrs = c_function(httpd_src, 'void add_headers( http_req *req, int s, char *title, char *extra_header,')
assert 'wg_ecos_unix_time(0)' in hdrs and 'http_date_format(' in hdrs and not any(w in re.sub(r'/\*.*?\*/', '', httpd_src, flags=re.S) for w in ('ntp_time', 'gmtime', 'strftime')), 'Date from the real clock, no 32-bit signed gmtime (comments ignored)'
assert hdrs.index('now != 0') < hdrs.index('"Date: %s'), 'no Date header while the time is unknown'
assert 'mime_fix(fixed_type, sizeof(fixed_type), type, CHARSET, req->file);' in httpd_src, 'Content-Type without an empty charset'
for json_page in ('device_state', 'wifi_state', 'group_state', 'clients', 'fw_rules', 'port_fwd', 'routes', 'wifi_scan', 'token_apply', 'group_clients'):
    assert '"' + json_page + '.html"' in c_function(source_of('httpd/include/http_mime.h'), 'static int is_json_page('), json_page + ' is JSON'
assert 'application/json' in c_function(source_of('httpd/include/http_mime.h'), 'static void mime_fix( char *out,') and '"application/x-javascript"' not in source_of('httpd/include/http_mime.h')
print('PASS: 3.6.15 HTTP Date from the real clock (none while unknown), JSON pages as application/json, no empty charset')
group_src_new = source_of('init/group.c')
glock = c_function(group_src_new, 'void group_cfg_lock(void)')
assert 'g_cfg_depth++' in glock, 'the group lock is recursive'
assert 'boundary = req->content_type ? strstr(req->content_type, "boundary=") : NULL;' in source_of('init/httpd_config.c')
scan = c_function(diag, 'void CGI_wifi_scan(http_req *req)')
assert 'req->method != METHOD_POST' in scan and "fetch('/wifi_scan.html', {method: 'POST'" in js_all, 'the scan is POST only'
assert 'CGI_get_scan_result' not in diag and 'WEB_long_printf' not in api, 'the unused 10 KB stack printf is gone'
assert 'strcpy(out, first)' not in diag and 'wifi_ui_cat(out, NET_LIST_SZ, val)' in diag, 'list helpers bounded'
wg = source_of('wg/wg_ecos.c')
assert 'seed_renew_pending = 1;' in wg and 'uptime() >= SEED_RENEW_AFTER' in wg and wg.count('CFG_save_user()') == 1, 'the seed is not written at every boot'
assert 'mon_reboot_lost = 1;' in source_of('init/mon_task.c'), 'a restart is never lost on a full mailbox'
assert 'sched_reboot_due(last_min, now, at)' in sched_src and 'at == now) {' not in sched_src, 'a skipped minute does not skip the restart'
assert 'if (v[0] && sched_reboot_uptime_ok(cyg_current_time()))' in sched_src, 'no second scheduled restart in the repeated hour'
# 2038 (UNIX time unsigned, valid to 2106): types and the restart retry, as source assertions
assert 'unsigned long wg_ecos_unix_time(int sync)' in source_of('wg/wg_ecos.c') and 'static unsigned long clock_base_unix;' in source_of('wg/wg_ecos.c')
assert 'unsigned long wg_ecos_unix_time(int sync);' in source_of('wg/wg_ecos.h')
for f in ('init/sched.c', 'init/fw_rules.c', 'init/health.c', 'websrc/cgi/cgi_v2/cgi_api.c'):
    assert 'extern long wg_ecos_unix_time' not in source_of(f), f + ': the time is unsigned'
assert 'if (t < 0)' not in c_function(source_of('init/fw_rules.c'), 'void fw_local_time(')
refused = sched_src.index('sched: scheduled restart refused')
assert sched_src.index('ramboot_fw_incomplete()') < refused < sched_src.index('sched_reboot_mark_sent();'), 'a refused scheduled restart is logged and not marked as sent (tried again the next day)'
print('PASS: 3.6.15 UNIX time unsigned (2038), SNTP reply validation, refused scheduled restart tried again')
assert 'grp_read_all(s, req, sizeof req, cyg_current_time() + 150)' in group_src_new and 'grp_undo_end(1);' in group_src_new
assert 'group_peer_heard(g_peers, &a, ip, now, &joined);' in group_src_new, 'every address of a device is kept apart: none shuts out another'
assert 'is_block_ifp(ip_fwd_ifp(dst))' in source_of('ipfilter/ip_state.c'), 'no light state entry for traffic to the Internet side'
fnat = source_of('ipfilter/ip_fastnat.c')
assert '(m->m_len < 40)' in fnat and 'in_cksum(m, hlen)' not in fnat, 'fast NAT: header in the first mbuf, inline header checksum'
assert 'fw_bridged_check(ifp, &m)' in source_of('tcpip/sys/net/if_ethersubr.c').split('bif == BDG_BCAST || bif == BDG_MCAST) && ether_type_ip(eh)')[1][:400], 'broadcasts of a bridged network meet its rules'
assert 'if (tag > DHCPC_LEASE_MAX_S)' in source_of('dhcpc/src/dhcpc.c')
print('PASS: 3.6.9 admin credential buffers, one config save at a time, POST and group lock, group COMMAND, scan by POST, bounded lists, seed after an hour, restart minute, group deadlines/undo/backoff/replay, light state, fast NAT, bridged broadcasts, DHCP lease')

# 3.6.10: restart after flash writes, no raw flash commands, DNS rebinding, bridged filter lock, NAT fast path after a reload
auth_src = source_of('websrc/auth/auth_v2/auth_check.c')
with tempfile.TemporaryDirectory(prefix='tomada-auth-host-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_text((repo / 'tools/auth_host_test.c').read_text().replace('/* IMPLEMENTATION */', c_function(auth_src, 'int auth_host_is_local(const char *host)')))
    run('auth_host', ['gcc', '-std=gnu99', '-Wall', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('auth_host', [str(binary)], check=True)

limit_src = source_of('websrc/auth/auth_v2/auth_check.c')
limit_impl = limit_src[limit_src.index('#define AUTH_FAIL_SLOTS'):limit_src.index('int auth_check( http_req *req)')]
with tempfile.TemporaryDirectory(prefix='tomada-login-limit-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    code = c_function(limit_src, 'int auth_host_is_local(const char *host)') + limit_impl + c_function(limit_src, 'int auth_check( http_req *req)')
    b64 = source_of('lib/base64.c')
    b64_at = b64.index('base64_decode (char *src, char *target, size_t targsize)')
    b64_code = (b64[b64.index('static const char Base64[]'):b64.index("Pad64 = '=';") + len("Pad64 = '=';")] + '\nstatic int\n'
                + b64[b64_at:b64.index('\n}\n', b64_at) + 3])
    api_h = source_of('include/cgi_api.h')
    token_api = api_h[api_h.index('#define API_TOKEN_MAX'):api_h.index('extern void api_token_hash(')]
    token_cgi = c_function(source_of('websrc/cgi/cgi_v2/cgi_api.c'), 'void CGI_token_apply(http_req *req)')
    cfile.write_bytes((repo / 'tools/login_limit_test.c').read_text().replace('/* BASE64 */', b64_code).replace('/* IMPLEMENTATION */', code)
                      .replace('/* TOKEN_API */', token_api).replace('/* TOKEN_CGI */', token_cgi).encode('latin1'))
    sha_args = [f'-I{router}/crypto', str(router / 'crypto/sha2.c')]
    run('login_limit', ['gcc', '-std=gnu99', '-w', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), *sha_args, '-o', str(binary)], check=True)
    run('login_limit', [str(binary)], check=True)
    # again as plain code: the sanitizers lay the stack out differently, and test_bad_header reads what a login left on it
    run('login_limit', ['gcc', '-std=gnu99', '-w', '-O0', str(cfile), *sha_args, '-o', str(binary)], check=True)
    run('login_limit', [str(binary)], check=True, stdout=subprocess.DEVNULL)

# The life of a group command, the two ends possibly on different firmware
cmd_src = source_of('init/group.c')
cmd_serve = cut_to_block_end(c_function(cmd_src, 'static void grp_serve(int ls, char *buf)'),
                             '\t\tcmd = grp_cmd_find(mac, from.sin_addr.s_addr);', 'group_cmd, reply part of grp_serve')
for call in ('group_reply_seal(', 'grp_write_by(', 'g_cmds['):
    assert call in cmd_serve, f'group_cmd: {call} is no longer in the cut of grp_serve, update the cut in tools/test_wifi_ui.py'
cmd_serve = cmd_serve.replace('from.sin_addr.s_addr', 'ip')
assert 'from.' not in cmd_serve, 'group_cmd: the cut of grp_serve reads more of the peer address, update serve_reply in tools/test_wifi_ui.py'
cmd_code = ''.join(c_function(cmd_src, sig) for sig in (
    'static const char *grp_cmd_name(int cmd)', 'static const char *grp_peer_name(const unsigned char mac[6])',
    'static void grp_who(const unsigned char mac[6], char *out, int size)', 'int group_command(const unsigned char mac[6], int cmd)',
    'static int grp_cmd_find(const unsigned char mac[6], unsigned long ip)', 'static void grp_run_cmd(int cmd)'))
cmd_code += ('static void serve_reply(char *buf, int n, const unsigned char *mac, unsigned long ip, const unsigned char *nonce_m)\n'
             '{\n\tunsigned char nonce[12] = { 0 };\n\tchar who[33], who_log[33];\n\tint i, cmd, s = 0;\n\n' + cmd_serve + '}\n')
with tempfile.TemporaryDirectory(prefix='tomada-group-cmd-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_bytes((repo / 'tools/group_cmd_test.c').read_text().replace('/* IMPLEMENTATION */', cmd_code).encode('latin1'))
    run('group_cmd', ['gcc', '-std=gnu99', '-w', '-DGROUP_HOST_TEST', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', f'-I{router}/init', f'-I{router}/include',
                      f'-I{router}/crypto', '-o', str(binary), str(cfile), str(router / 'crypto/aead.c'), str(router / 'crypto/blake2s.c'), str(router / 'crypto/sha2.c')], check=True)
    run('group_cmd', [str(binary)], check=True)

# A command seen by its member: from the announcement to the fetch of the group thread
member_code = ''.join(c_function(cmd_src, sig) for sig in (
    'static void grp_heard(const unsigned char *in, int n, unsigned long ip)',
    'static struct grp_peer *grp_controller(int *count)'))
member_loop = cut_between(cmd_src, '\t\t\tint c, local;\n\t\t\tunsigned char mac[6];', '\t\t}\n\t}\n}\n\nvoid group_start(void)',
                          'group_member, member part of the group thread')
with tempfile.TemporaryDirectory(prefix='tomada-group-member-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    code = (repo / 'tools/group_member_test.c').read_text().replace('/* HEARD */', member_code).replace('/* MEMBER_LOOP */', member_loop)
    cfile.write_bytes(code.encode('latin1'))
    run('group_member', ['gcc', '-std=gnu99', '-w', '-DGROUP_HOST_TEST', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', f'-I{router}/init', f'-I{router}/include',
                         f'-I{router}/crypto', '-o', str(binary), str(cfile), str(router / 'crypto/aead.c'), str(router / 'crypto/blake2s.c'), str(router / 'crypto/sha2.c')], check=True)
    run('group_member', [str(binary)], check=True)

# the applied generation is stored before the save whatever changed (live, at boot, nothing)
assert 'CFG_set_str(CFG_SYS_GROUP_GEN, g);\n\tif (grp_save())' in cmd_src, 'group: the generation is no longer saved with every package'

# SYS_GROUP_RESTART: when a member restarts for Wi-Fi changes from the group (key 237, the member's own)
restart_code = ''.join(c_function(cmd_src, sig) for sig in (
    'static int grp_restart_when(void)', 'static void grp_restart_soon(void)',
    'static void grp_wifi_restart(unsigned changed)', 'void group_restart_if_pending(void)',
    'static void grp_restart_option(void)', 'static void grp_after_save(unsigned changed)'))
with tempfile.TemporaryDirectory(prefix='tomada-group-restart-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_bytes((repo / 'tools/group_restart_test.c').read_text().replace('/* IMPLEMENTATION */', restart_code).encode('latin1'))
    run('group_restart', ['gcc', '-std=gnu99', '-w', '-DGROUP_HOST_TEST', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', f'-I{router}/init', f'-I{router}/include',
                          f'-I{router}/crypto', '-o', str(binary), str(cfile), str(router / 'crypto/aead.c'), str(router / 'crypto/blake2s.c'), str(router / 'crypto/sha2.c')], check=True)
    run('group_restart', [str(binary)], check=True)
# a controller's restart waits for the members that reach it over Wi-Fi
wait_code = ''.join(c_function(cmd_src, sig) for sig in (
    'static void grp_wifi_digest(unsigned char out[16])', 'static void grp_wait_track(int save)', 'int group_wait_left(void)',
    'void group_reboot(void)', 'static void grp_wait_tick(long now)', 'static int grp_busy(void)'))
with tempfile.TemporaryDirectory(prefix='tomada-group-wait-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_bytes((repo / 'tools/group_wait_test.c').read_text().replace('/* IMPLEMENTATION */', wait_code).encode('latin1'))
    run('group_wait', ['gcc', '-std=gnu99', '-w', '-DGROUP_HOST_TEST', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', f'-I{router}/init', f'-I{router}/include',
                       f'-I{router}/crypto', '-o', str(binary), str(cfile), str(router / 'crypto/aead.c'), str(router / 'crypto/blake2s.c'), str(router / 'crypto/sha2.c')], check=True)
    run('group_wait', [str(binary)], check=True)
# a member's fetch, and the shared set saved by a controller with its generation
pull_code = ''.join(c_function(cmd_src, sig) for sig in (
    'static void grp_load_set(void)\n{', 'static void grp_load_accept(void)\n{', 'static int grp_package(char *buf)',
    'static void grp_wifi_digest(unsigned char out[16])', 'static void grp_wait_track(int save)',
    'static int grp_refresh2(char *buf, int save)', 'void group_cfg_precommit(void)\n{',
    'static int grp_still_member(void)', 'static void grp_pull(struct grp_peer *ctl, char *buf)'))
with tempfile.TemporaryDirectory(prefix='tomada-group-pull-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_bytes((repo / 'tools/group_pull_test.c').read_text().replace('/* IMPLEMENTATION */', pull_code).encode('latin1'))
    run('group_pull', ['gcc', '-std=gnu99', '-w', '-DGROUP_HOST_TEST', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', f'-I{router}/init', f'-I{router}/include',
                       f'-I{router}/crypto', '-o', str(binary), str(cfile), str(router / 'crypto/aead.c'), str(router / 'crypto/blake2s.c'), str(router / 'crypto/sha2.c')], check=True)
    run('group_pull', [str(binary)], check=True)

assert 'grp_page_hashes(self.hash, ctl_hash, ctl != NULL, g_have_set, g_retry.pending);' in c_function(cmd_src, 'int group_state_json(char *buf, int size)'), 'the card of a member uses the hashes of grp_page_hashes'
announce_src = c_function(cmd_src, 'static void grp_announce(int s)')
assert 'g_retry.pending' in announce_src and 'memset(a.hash, 0, 16);' in announce_src, 'a member does not announce a package it has not saved'
for sig in ('static void grp_pull(struct grp_peer *ctl, char *buf)', 'static int grp_save_retry(long now)'):
    assert 'g_ann_now = 1;' in c_function(cmd_src, sig), sig
assert 'grp_wait_tick(now);' in c_function(cmd_src, 'static void group_thread(cyg_addrword_t arg)')
cgi_src = source_of('websrc/cgi/cgi_v2/cgi_api.c')
for sig in ('void CGI_setup_apply(http_req *req)', 'void CGI_networks_apply(http_req *req)'):
    body = c_function(cgi_src, sig)
    assert 'group_reboot(); }' in body and 'mon_snd_cmd(MON_CMD_REBOOT)' not in body, sig
worker_src = c_function(cgi_src, 'static void wifi_ui_worker(cyg_addrword_t arg)')
assert worker_src.index('wifi_ui_save();') < worker_src.index('while (!wifi_ui_error && group_wait_left())') < worker_src.index('wifi_ui_restart()')

# the Wi-Fi profile: long settings, no memory
prof_src = source_of('cfg/cfg_prof.c')
prof_code = prof_src[prof_src.index('static char wlan_prof_fallback[]'):prof_src.index('int CFG_parse_wlan(struct cfgobj_list_t *cfg_lp)\n{')]
prof_code += c_function(prof_src, 'int CFG_parse_wlan(struct cfgobj_list_t *cfg_lp)\n{')
with tempfile.TemporaryDirectory(prefix='tomada-wlan-profile-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_bytes((repo / 'tools/wlan_profile_test.c').read_text().replace('/* IMPLEMENTATION */', prof_code).encode('latin1'))
    run('wlan_profile', ['gcc', '-std=gnu99', '-w', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('wlan_profile', [str(binary)], check=True)

assert re.search(r'#define CFG_SYS_GROUP_RESTART\s+CFG_SYS_\(237,CFG_TYPE_STR\)', source_of('include/cfg_id.h')) and len(re.findall(r'CFG_SYS_\(237,', source_of('include/cfg_id.h'))) == 1
assert 'CFG_STR_ENTRY_( SYS_GROUP_RESTART )' in source_of('cfg/cfg_data.c') and '\nSYS_GROUP_RESTART=\n' in source_of('config/ap_router/outline/profile.txt')
assert 'GROUP_RESTART' not in cmd_src[cmd_src.index('static const char *const grp_clients[]'):cmd_src.index('static int grp_list_keys(')] + c_function(cmd_src, 'static int grp_keys('), 'never shared'
assert 'grp_wifi_restart(changed);' in c_function(cmd_src, 'static void grp_after_save(unsigned changed)') and 'g_reboot_at' not in c_function(cmd_src, 'static void grp_after_save(unsigned changed)')
assert 'if (strcmp(was, out)) group_restart_if_pending();' in diag, 'a network switched on the page while changes wait restarts'
assert 'Do not defer on a device that others use as their uplink' in source_of('websrc/web/index.html') and 'others use as their uplink' in source_of('websrc/web/llms.txt')
assert 'grp_load_cfg();\n\t\t\tgrp_restart_option();' in cmd_src, 'the option is checked when the settings are read again'
assert '\\"restart_when\\":%d,\\"restart_pending\\":%s' in c_function(cmd_src, 'int group_state_json(char *buf, int size)')
assert 'group_undo_set(undo, &nundo, CFG_SYS_GROUP_RESTART, when)' in c_function(diag, 'void CGI_group_apply(http_req *req)') and '\\"group_restart_pending\\":%d' in diag

assert "return auth_host_is_local(req->host) ? 0 : HTTP_FORBIDDEN;" in c_function(auth_src, 'int auth_check( http_req *req)'), 'without a password only an address or a .local name opens the page'
mon_src = source_of('init/mon_task.c')
reboot = mon_src[mon_src.index('if (cmd & MON_CMD_REBOOT)\n'):]
reboot = reboot[:reboot.index('sys_reboot();')]
assert 'CFG_commit(CFG_COM_SAVE)' not in reboot and reboot.index('mon_reboot_allowed()') < reboot.index('CFG_save_before_reboot();') < reboot.index('0xb0000034'), 'a restart waits for the firmware install and the config save'
cfg_src = source_of('cfg/cfg_prof.c')
before = c_function(cfg_src, 'void CFG_save_before_reboot(void)')
assert before.index('cfg_save_lock();') < before.index('CFG_save(0)') and 'cfg_save_unlock' not in before, 'the save lock stays taken until the reset'
# ... and is given back only when the restart is refused after that save
cancel = c_function(cfg_src, 'void CFG_save_reboot_cancel(void)')
assert 'if (cfg_save_owner == cyg_thread_self())\n        cfg_save_unlock();' in cancel, 'only the holder releases the save lock'
cancel_c = r'''#include <assert.h>
#include <stdio.h>
typedef int cyg_mutex_t;
typedef unsigned long cyg_handle_t;
static int taken;
static void cyg_scheduler_lock(void) {}
static void cyg_scheduler_unlock(void) {}
static void cyg_mutex_init(cyg_mutex_t *m) { *m = 0; }
/* a second lock of a taken mutex would block the saving thread for ever */
static void cyg_mutex_lock(cyg_mutex_t *m) { (void)m; assert(!taken); taken = 1; }
static void cyg_mutex_unlock(cyg_mutex_t *m) { (void)m; assert(taken); taken = 0; }
static cyg_handle_t cyg_thread_self(void) { return 7; }
static int cfg_keep_state_only(void) { return 0; }
static int CFG_save(int i) { (void)i; return 0; }
static int diag_printf(const char *f, ...) { (void)f; return 0; }
static int incomplete;
int ramboot_fw_incomplete(void) { return incomplete; }
void flsh_config_window(int open) { (void)open; }
/* IMPLEMENTATION */
int main(void)
{
	CFG_save_reboot_cancel();	/* not held: nothing to release */
	for (incomplete = 0; incomplete < 2; incomplete++) {
		CFG_save_before_reboot();
		assert(taken);
		CFG_save_reboot_cancel();
		assert(!taken);
	}
	cfg_save_lock();
	cfg_save_unlock();
	puts("PASS: settings save lock released after a refused restart");
	return 0;
}
'''
locks = cut_between(cfg_src, 'static cyg_mutex_t cfg_save_mx;', '/* The last whole record', 'save lock') + before
with tempfile.TemporaryDirectory(prefix='tomada-cfg-cancel-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_bytes(cancel_c.replace('/* IMPLEMENTATION */', locks).encode('latin1'))
    run('cfg_save', ['gcc', '-std=gnu99', '-w', '-Werror=implicit-function-declaration', str(cfile), '-o', str(binary)], check=True)
    run('cfg_save', [str(binary)], check=True)
assert mon_src.count('CFG_save_reboot_cancel();') == 1 and reboot.index('CFG_save_before_reboot();') < reboot.index('CFG_save_reboot_cancel();') < reboot.rindex('mon_reboot_refused(cmd);'), 'save lock released by the late refusal only'
rb_src = source_of('cli/ramboot.c')
assert 'rb_flashing = rb_install;' in rb_src and rb_src.index('rb_flashing = rb_install;') < rb_src.index('rb_flash_install(image,size)') < rb_src.index('rb_flashing = 0;'), 'the install is marked while it writes'
os_src = source_of('cli/cmd_os.c')
spi = c_function(os_src, 'static int os_spi_cmd(int argc , char* argv[])')
assert 'cyg_flash_program' not in spi and 'cyg_flash_erase' not in spi, 'no raw flash write or erase from the console'
eth_src = source_of('tcpip/sys/net/if_ethersubr.c')
bcheck = c_function(eth_src, 'fw_bridged_check(struct ifnet *ifp, struct mbuf **mp)\n{')
assert bcheck.index('s = splnet();') < bcheck.index('(*fr_checkp)(ip, hl, ifp, 0, &m)') < bcheck.index('splx(s);'), 'the bridged filter runs under the network lock'
fnat_src = source_of('ipfilter/ip_fastnat.c')
nat_src = source_of('ipfilter/ip_nat.c')

# NAT fast path across a rule change: the translations of ip_nat.c and the block of fil.c that calls the outgoing one
fc_nat = ''.join(c_function(nat_src, sig) for sig in ('int ip_natout_change(ip, fin)', 'int ip_natin(ip, fin)'))
fc_fast = ''.join(c_function(fnat_src, sig) for sig in ('void flush_fcache(void)', 'static int fcache_routes(nat_t *nat)',
                  'static int fcache_noif(nat_t *nat)', 'void nat_check_fcache(nat_t *nat, tcphdr_t *tcp)'))
fc_pass = cut_between(source_of('ipfilter/fil.c'), '\tif (out && (pass & FR_PASS)) {\n#ifdef\tUSE_INET6', '\t// 080409', 'fcrecheck, outgoing translation in fil.c')
with tempfile.TemporaryDirectory(prefix='tomada-fcrecheck-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    fc_defs = '\n'.join([cfg_define('ipfilter/include/ip_nat.h', 'IPN_FASTCACHE'), cfg_define('ipfilter/include/ip_nat.h', 'IPN_FCRECHECK'),
                         cfg_define('ipfilter/ip_fastnat.c', 'FASTPATH_NOIF_MAX')])
    code = (repo / 'tools/fcrecheck_test.c').read_text().replace('/* FASTPATH_DEFINES */', fc_defs)
    code = code.replace('/* FASTPATH */', fc_fast).replace('/* NAT */', fc_nat).replace('/* PASS_OUT */', fc_pass)
    cfile.write_bytes(code.encode('latin1'))
    run('fcrecheck', ['gcc', '-std=gnu99', '-w', f'-I{router}/ipfilter', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('fcrecheck', [str(binary)], check=True)
print('PASS: 3.6.10 restart waits for flash writes, console spi wr/er refused, Host check without a password (DNS rebinding), bridged filter under splnet')

# ---- 3.6.11 ----
# 3.6.11 packet path (fork A): paste into tools/test_wifi_ui.py (uses source_of, c_function, re)
lst_src = source_of('ipfilter/ip_state.c')
lst_impl = source_of('ipfilter/ip_state.c')
lst_impl = lst_impl[lst_impl.index('#define\tLST_HSIZE'):]
fnat_impl = source_of('ipfilter/ip_fastnat.c')
with tempfile.TemporaryDirectory(prefix='tomada-lst-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    fast_defs = '\n'.join([cfg_define('ipfilter/include/ip_nat.h', 'IPN_FASTCACHE'), cfg_define('ipfilter/include/ip_nat.h', 'IPN_FCRECHECK'),
                           cfg_define('ipfilter/ip_fastnat.c', 'FASTPATH_NOIF_MAX')])
    fast_code = ''.join(c_function(fnat_impl, sig) for sig in ('void flush_fcache(void)', 'static int fcache_routes(nat_t *nat)',
                        'static int fcache_noif(nat_t *nat)', 'void nat_check_fcache(nat_t *nat, tcphdr_t *tcp)'))
    code = (repo / 'tools/lst_test.c').read_text().replace('/* STATE */', lst_impl).replace('/* FASTPATH_DEFINES */', fast_defs).replace('/* FASTPATH */', fast_code)
    cfile.write_bytes(code.encode('latin1'))
    run('lst', ['gcc', '-std=gnu99', '-w', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('lst', [str(binary)], check=True)
mon_fw = source_of('init/mon_task.c')
mon_down = mon_fw[mon_fw.index('/******* Modules down *******/'):mon_fw.index('/******* Modules up *******/')]
assert mon_down.index('FW_flush();') < mon_down.index('net_extra_fw_rules(FW_setrule);') < mon_down.index('fw_reload_unlock();'), 'isolation and traffic rules back right after a WAN stop flush'
assert 'else if (hi == 65535)\n\t\tsnprintf(port, sizeof port, "port >= %d", lo);' in source_of('init/port_fwd.c'), 'a forwarded range up to 65535 gives a valid rule'
fc_clear = c_function(source_of('lib/net_rt.c'), 'static void ip_forward_cache_clear(void)\n{')
assert fc_clear.index('splnet()') < fc_clear.index('RTFREE(ipforward_rt.ro_rt);') < fc_clear.index('splx(s);'), 'route cache cleared under the network lock'
print('PASS: 3.6.11 packet path: light state re-checked in both directions, bounded reclaim, fast NAT route change, rules back after a WAN stop, port forward to 65535, route cache lock')

# 3.6.11 (fork B): group default accept, admin reload, failed saves, reply deadline, commands, login limiter, POST lock, legacy CMD, multipart, traceroute DNS
httpd_b = source_of('httpd/src/httpd.c')
api_b = source_of('httpd/src/http_api.c')
hcfg_b = source_of('init/httpd_config.c')
with tempfile.TemporaryDirectory(prefix='tomada-http-post-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    impl = (c_function(httpd_b, 'static int http_form_has(const char *q, int len, const char *field)')
            + c_function(httpd_b, 'static int http_post_unlocked(http_req *req)')
            + c_function(api_b, 'char *check_pattern(char *sp, int len, char *pattern)')
            + c_function(hcfg_b, 'void process_multipart(http_req *req)'))
    cfile.write_text((repo / 'tools/http_post_test.c').read_text().replace('/* IMPLEMENTATION */', impl))
    run('http_post', ['gcc', '-std=gnu99', '-w', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('http_post', [str(binary)], check=True)

# 3.6.27: the whole request path (request_init, headers, body, cfg_page_stale) over a request filled with 0xdeadbeef
def c_definition(text, name):
    found = re.search(rf'^(?:static )?[A-Za-z_][\w \*]*?\b{name}\s*\([^;{{]*\)[ \t]*\n\{{.*?^\}}\n', text, re.S | re.M)
    assert found, f'http_request: {name} not found, update the cut in tools/test_wifi_ui.py'
    return found.group(0)

web_c = source_of('httpd/src/httpd.c')
web_types = cut_between(source_of('httpd/include/http_proc.h'), '#define METHOD_GET 1', 'struct listen_sock{', 'http_request types')
web_code = ''.join(re.search(rf'^#define\s+{name}\s+(?:\([^)\n]*\)|\S+)', web_c, re.M).group(0) + '\n' for name in (
    'HTTPD_HEADER_MAX', 'HTTPD_HEADER_TICKS', 'HTTPD_BODY_TICKS_BASE', 'HTTPD_BODY_BYTES_PER_TICK', 'HTTPD_DRAIN_TICKS'))
web_code += c_definition(source_of('websrc/cgi/cgi_v2/cgi_api.c'), 'cfg_page_stale')
web_code += ''.join(c_definition(source_of('init/httpd_config.c'), name) for name in ('content_alloc', 'add_to_content', 'free_request'))
web_code += ''.join(c_definition(web_c, name) for name in (
    'request_init', 'get_request_line', 'add_to_buf', 'get_method_str', 'hexit', 'strdecode', 'de_dotdot',
    'http_url_host_is', 'http_same_origin'))
# the pages of the GZIP list are stored once, as gzip: made by the real page compiler, served by do_file
gzip_pages = re.search(r'^GZIP=(.*)$', web_cfg, re.M).group(1).split()
if selected('page_gzip'):  # the output of one step is the input of the next
    with tempfile.TemporaryDirectory(prefix='tomada-page-gzip-') as temp:
        top = Path(temp)
        comp = top / 'webpages'
        for d in (comp / 'web_c', top / 'out'):
            d.mkdir(parents=True)
        (top / 'autoconf.h').write_text('')
        (top / 'webdata.bin').write_bytes(b'LZMA-1\0')
        run('page_gzip', ['gcc', '-std=gnu89', '-w', '-o', str(comp / 'webcomp_sin'), str(router / 'webpages/webcomp_sin.c')], check=True)
        table = comp / 'table.c'
        table.write_text('')
        for name in gzip_pages:
            flags = 'WEBP_COMPRESS' + ('' if name.endswith('.html') else '|NO_AUTH') + '|CACHE|GZIP'
            run('page_gzip', ['./webcomp_sin', str(web / name), str(web), './web_c', 'table.c', flags, '../autoconf.h'], check=True, cwd=comp, stdout=subprocess.DEVNULL)
        rows = table.read_text()
        assert [re.search(r'"([^"]+)"', r).group(1).lstrip('/') for r in rows.strip().splitlines()] == gzip_pages and rows.count('WEBP_GZIP|') == len(gzip_pages) and 'WEBP_COMPRESS' not in rows, 'one entry per page, gzip only: ' + rows
        data = top / 'webdata.bin'
        data.write_bytes(data.read_bytes() + b'LZMA-2\0')
        rows = '{ "/first.html", page, 7, WEBP_COMPRESS, 0, 0, 0 },\n' + re.sub(r'", web_\w+,', '", page,', rows) + '{ "/last.txt", page, 7, WEBP_COMPRESS|NO_AUTH, 0, 0, 0 },\n{ 0 }\n'
        page_types = web_types + cut_between(source_of('httpd/include/http_proc.h'), 'typedef struct{\n\tchar *path;', 'typedef struct{\n\tunsigned int magic;', 'webpage_entry')
        page_code = ('static webpage_entry *file_lookup(char *filename, int quiet);\n'
                     + ''.join(c_definition(web_c, name) for name in ('httpd_target', 'close_file')) + c_definition(web_c, 'read_file').replace('(int)entry', '1')
                     + c_definition(web_c, 'get_file_handle').replace('int get_file_handle', 'static webpage_entry *get_file_handle').replace('(int)file_lookup', 'file_lookup')
                     + c_definition(web_c, 'file_lookup') + c_definition(web_c, 'do_file'))
        cfile = top / 'test.c'
        binary = top / 'test'
        cfile.write_bytes((repo / 'tools/page_gzip_test.c').read_text().replace('/* TYPES */', page_types)
                          .replace('/* TABLE */', 'static webpage_entry webpage_table[] = {\n' + rows + '};\n').replace('/* IMPLEMENTATION */', page_code).encode('latin1'))
        run('page_gzip', ['gcc', '-std=gnu99', '-w', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', f'-I{router}/httpd/include', str(cfile), '-o', str(binary)], check=True)
        run('page_gzip', [str(binary), str(data), str(top / 'out')] + gzip_pages, check=True)
        for name in gzip_pages:
            assert __import__('gzip').decompress((top / 'out' / name).read_bytes()) == (web / name).read_bytes(), 'the page arrives whole: ' + name
web_handle = c_definition(web_c, 'handle_request')
assert web_handle.count('req = &request;\n') == 1, 'http_request: the fill goes before anything touches the request'
web_code += web_handle.replace('req = &request;\n', 'req = &request;\n\tfill(req, sizeof *req);\n')
with tempfile.TemporaryDirectory(prefix='tomada-http-request-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    test_code = (repo / 'tools/httpd_request_test.c').read_text().replace('/* HTTP_TYPES */', web_types)
    test_code = test_code.replace('/* IMPLEMENTATION */', 'static time_t tdate_parse(char *s) { (void)s; return (time_t)-1; }\n' + web_code)
    cfile.write_bytes(test_code.encode('latin1'))
    run('http_request', ['gcc', '-std=gnu99', '-w', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('http_request', [str(binary)], check=True)
assert 'if (req->method == METHOD_POST && !http_post_unlocked(req)) {\n\t\tgroup_cfg_lock();\n\t\tdo_file(req);\n\t\tgroup_cfg_unlock();' in httpd_b, 'slow read-only POSTs only run without the lock'
assert 'CMD_PAGE) && req->method' not in httpd_b and 'CGI_do_cmd(req);' not in c_function(diag, 'int\tcgiFileMiss(http_req *req)'), 'the legacy CMD page is gone'
cgifunc = c_function(diag, 'char *cgiFunc(webpage_entry* fileptr, http_req *req)')
assert 'CGI_do_cmd(req)' not in cgifunc and 'legacy CMD request ignored' in cgifunc, 'CMD= is ignored on every page'
worker = c_function(diag, 'static void wifi_ui_save(void)')
assert worker.index('group_cfg_lock();') < worker.index('CFG_save_user()') < worker.index('group_cfg_unlock();'), 'the Wi-Fi worker saves under the settings lock'
assert 'static char trace_host[64];' in diag and 'now_t - trace_at < 6000' in diag, 'traceroute resolves the name once per run'
assert 'if (startp + 2 > req->content->buf + req->content->len)' in c_function(hcfg_b, 'void process_multipart(http_req *req)')
auth_b = source_of('websrc/auth/auth_v2/auth_check.c')
ac = c_function(auth_b, 'int auth_check( http_req *req)')
uc_b = c_function(auth_b, 'void user_config(int lan_updated, int wan_updated)')
assert 'bzero(&(userinfo[i])' not in uc_b and uc_b.index('cyg_scheduler_lock();') < uc_b.index('userinfo[i] = u;') < uc_b.index('cyg_scheduler_unlock();'), 'credentials replaced in one step'
grp_b = source_of('init/group.c')
assert 'g->cats = GROUP_C_DEFAULT_ACCEPT;' in c_function(grp_b, 'int group_accept_parse(const char *s, struct group_set *g)')
assert re.search(r'#define GROUP_C_DEFAULT_ACCEPT\s+\(GROUP_C_ALL & ~\(GROUP_C_ADMIN \| GROUP_C_MAINT\)\)', source_of('include/group.h'))
gs_b = c_function(grp_b, 'static int grp_save(void)')
assert '!g_save_failed' in gs_b and 'g_save_failed = rc != 0;' in gs_b, 'a failed group save is written again'
pull_b = c_function(grp_b, 'static void grp_pull(struct grp_peer *ctl, char *buf)')
assert 'g_unsaved |= r.changed;' in pull_b and 'r.changed |= g_unsaved;' in pull_b and 'HTTPD_reconf = 1;' in c_function(grp_b, 'static void grp_after_save(unsigned changed)'), 'what a failed save needed is kept; admin credentials reach the web server'
serve_b = c_function(grp_b, 'static void grp_serve(int ls, char *buf)')
assert 'grp_write_by(s, (unsigned char *)buf, n, cyg_current_time() + 500)' in serve_b and 'grp_cmd_take' not in grp_b, 'reply deadline; command removed once delivered'
assert 'row[k].ip == ip' in c_function(grp_b, 'static int grp_cmd_find(const unsigned char mac[6], unsigned long ip)'), 'a command goes only to the address its member announces from'
assert 'ioctl(s, FIONBIO, &on);' in c_function(grp_b, 'static int grp_write_by(int s, const unsigned char *b, int n, cyg_tick_count_t deadline)')
gjs = (web / 'group.js').read_text(encoding='utf-8')
assert "var DEFAULT_ACCEPT = 'wifi:1,2,3,4,5,6,7;clients;fw;time';" in gjs and "if (accept === DEFAULT_ACCEPT) accept = '';" in gjs
assert 'empty for the default (every category but admin and maint' in (web / 'llms.txt').read_text(encoding='utf-8')
print('PASS: 3.6.11 group: admin and maint opted in, admin credentials reloaded, failed saves retried, reply deadline, commands only to their member; login limiter lets the right password in; credentials swapped in one step; scan, ping and traceroute without the settings lock; Wi-Fi worker save under the lock; legacy CMD refused; multipart bounds; traceroute DNS once')

# --- fork C (3.6.11 system / flash). Paste into tools/test_wifi_ui.py, in the 3.6.11 block.
# Uses the helpers already defined there: repo, router, tempfile, subprocess, re, Path,
# source_of(rel) (router-relative, CRLF folded), c_function(text, signature).
#
# ALSO CHANGE in the 3.6.9 block (the lease cap changed from 497 to 248 days):
#   assert 'tag = 0xffffffffUL / 100 - 1;' in source_of('dhcpc/src/dhcpc.c')
# ->
#   assert 'if (tag > DHCPC_LEASE_MAX_S)' in source_of('dhcpc/src/dhcpc.c')
#
# tools/btn_func_test.c is already built and run by the "Buttons" block: its new checks
# (button held when the state is loaded) run there with no change to the runner.

# DHCP T1/T2 (dhcpc/src/dhcpc.c), host test built with AddressSanitizer and UBSan
dhcpc_src = source_of('dhcpc/src/dhcpc.c')
with tempfile.TemporaryDirectory(prefix='tomada-dhcpc-lease-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_text((repo / 'tools/dhcpc_lease_test.c').read_text().replace('/* IMPLEMENTATION */', c_function(dhcpc_src, 'static void dhcpc_lease_times(unsigned int lease_s')))
    run('dhcpc_lease', ['gcc', '-std=gnu99', '-Wall', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('dhcpc_lease', [str(binary)], check=True)
# DHCP client without an Ethernet link: the Wi-Fi uplink of a bridge does not depend on it
with tempfile.TemporaryDirectory(prefix='tomada-dhcpc-link-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_text((repo / 'tools/dhcpc_link_test.c').read_text()
        .replace('/* IMPLEMENTATION */', c_function(dhcpc_src, 'static int dhcpc_link_check(char *ifn)') + c_function(dhcpc_src, 'void do_dhcpc(dhcpc_if *difp)'))
        .replace('/* REBIND */', dhcpc_src[dhcpc_src.index('case CMD_DO_REBIND:'):dhcpc_src.index('case CMD_TIMEOUT:')])
        .replace('/* TIMEOUT */', dhcpc_src[dhcpc_src.index('case CMD_TIMEOUT:'):dhcpc_src.index('case CMD_CHANGE_STATE:\n            default:')]))
    run('dhcpc_link', ['gcc', '-std=gnu99', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('dhcpc_link', [str(binary)], check=True)
assert dhcpc_src.count('ifr_link_check(') == 2, 'every link test goes through dhcpc_link_check'
# cable uplink: the DHCP client follows the Ethernet link; a renewal by hand keeps the lease
with tempfile.TemporaryDirectory(prefix='tomada-dhcpc-uplink-') as temp:
    binary = Path(temp) / 'dhcpc_uplink_test'
    cfile = Path(temp) / 'dhcpc_uplink_test.c'
    cfile.write_text((repo / 'tools/dhcpc_uplink_test.c').read_text().replace('/* IMPLEMENTATION */',
        c_function(dhcpc_src, 'static int dhcpc_link_check(char *ifn)') + c_function(dhcpc_src, 'void do_dhcpc(dhcpc_if *difp)')
        + c_function(dhcpc_src, 'static void free_dhcpc(') + dhcpc_src[dhcpc_src.index('/* Cable uplink (bridge without'):]))
    run('dhcpc_uplink', ['gcc', '-std=gnu99', '-Wno-int-to-pointer-cast', '-Wno-pointer-to-int-cast', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('dhcpc_uplink', [str(binary)], check=True)

# a packet too big for WireGuard is answered with "fragmentation needed"
with tempfile.TemporaryDirectory(prefix='tomada-ip-forward-') as temp:
    binary = Path(temp) / 'ip_forward_test'
    cfile = Path(temp) / 'ip_forward_test.c'
    cfile.write_text((repo / 'tools/ip_forward_test.c').read_text().replace('/* IMPLEMENTATION */',
        'static void\n' + c_function(source_of('tcpip/sys/netinet/ip_input.c'), 'ip_forward(m, srcrt)\n\tstruct mbuf *m;')))
    run('ip_forward', ['gcc', '-std=gnu99', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('ip_forward', [str(binary)], check=True)

# route flushes under the network lock; a default route already there is replaced
with tempfile.TemporaryDirectory(prefix='tomada-net-rt-flush-') as temp:
    binary = Path(temp) / 'net_rt_flush_test'
    cfile = Path(temp) / 'net_rt_flush_test.c'
    rt_src = source_of('lib/net_rt.c')
    cfile.write_text((repo / 'tools/net_rt_flush_test.c').read_text().replace('/* IMPLEMENTATION */', ''.join(
        c_function(rt_src, s) for s in ('cyg_bool_t RT_set_default(', 'static int ifprt_delete( struct radix_node *rn, void *ifp )\n{',
        'void RT_ifp_flush(char *ifname)\n{', 'static int ifart_delete(', 'void RT_ifa_flush(unsigned int ipaddr)\n{',
        'static int staticrt_delete( struct radix_node *rn, void *vifp )\n{', 'void RT_staticrt_flush(void)\n{'))))
    run('net_rt_flush', ['gcc', '-std=gnu99', '-include', 'stddef.h', '-Wno-incompatible-pointer-types', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('net_rt_flush', [str(binary)], check=True)
lan_w, wan_w = source_of('init/lan_start.c'), source_of('init/wan_start.c')
assert 'RT_set_default(LAN_NAME, primary_lan_ip_set.gw_ip)' in lan_w and 'RT_set_default(primary_wan_ip_set[i].ifname, primary_wan_ip_set[i].gw_ip)' in wan_w, 'a new gateway replaces the old default route'

eth_close = c_function((repo / 'ra305x_drivers/eth_ra305x/if_ra305x.c').read_text(encoding='latin-1'), 'void ra305x_close(void)')
assert eth_close.index('~(RAFE_PDMA_TX_DMA_EN | RAFE_PDMA_RX_DMA_EN)') < eth_close.index('RAFE_PDMA_RX_DMA_BUSY') < eth_close.index('rxctrl_free('), 'the DMA is idle before its buffers are freed'
assert re.search(r'#define DHCPC_LEASE_MAX_S\s+\(0x7fffffffUL / 100\)', dhcpc_src) and 'if (tag > DHCPC_LEASE_MAX_S)' in dhcpc_src
new_lease = c_function(dhcpc_src, 'static void new_lease(dhcpc_if *difp)')
# the uplink comes back: the lease is confirmed without being given up first
rebind = dhcpc_src[dhcpc_src.index('case CMD_DO_REBIND:'):dhcpc_src.index('case CMD_TIMEOUT:')]
assert 'ifp->state == DHCPSTATE_BOUND && dhcpc_link_check(ifp->ifname)' in rebind and 'ifp->state = DHCPSTATE_REBINDING;' in rebind and 'no_lease' not in rebind and '->ip =' not in rebind
assert 'ifp->state == DHCPSTATE_BOUND' in c_function(source_of('dhcpc/src/dhcpc_api.c'), 'void DHCPC_uplink_up(void)'), 'only interfaces holding a lease'
assert new_lease.index('no_lease(difp);') < new_lease.index('timeout('), 'the answer replaces the pending lease timer'
assert 'dhcpc_lease_times(lease->leased_time, t1s, t2s, &lease->t1, &lease->t2);' in new_lease and 'ntohl(tag) * 100' not in new_lease, 'T1/T2 only through the clamp'

# configuration: no erase without a backup copy, no cut backup, bounded seed copy
cfgp = source_of('cfg/cfg_prof.c')
save = c_function(cfgp, 'int CFG_save(int id)')
assert save.index('if (++cfg_erase_nobak < 3) {') < save.index('rc=flsh_erase(flsh_cfg_off, flsh_cfg_sz );'), 'the erase waits for the backup copy'
refuse = save[save.index('if (++cfg_erase_nobak < 3) {'):]
assert refuse.index('rc = -1;') < refuse.index('goto err;') < refuse.index('rc=flsh_erase'), 'a refused save fails before the erase'
assert save.count('cfg_erase_nobak = 0;') == 1
wprof = c_function(cfgp, 'int CFG_write_prof(char * file, int max)')
assert 'if (optr >= max) {' in wprof and 'settings longer than %d bytes' in wprof, 'a cut list is an error'
assert 'CFG_get_strn(CFG_SYS_RND_SEED, seed, sizeof seed);' in c_function(cfgp, 'void CFG_reset_default()') and 'CFG_get_str(CFG_SYS_RND_SEED, seed)' not in cfgp

# buttons: held at load ignored (host test), restarts held off for 2 minutes
btn_src = source_of('init/btn_func.c')
assert 'btn_state_from(&rst, IS_SWRST_ON() != 0);' in btn_src and 'btn_state_from(&st[i], pin_raw(ne.pin) == ne.high);' in btn_src and 'rst.pressed = ' not in btn_src
brun = c_function(btn_src, 'static void btn_run(int act, const char *what)')
assert brun.index('cyg_current_time() < BTN_REBOOT_HOLDOFF_TICKS') < brun.index('mon_snd_cmd(MON_CMD_REBOOT);'), 'no button restart in the first 2 minutes'
assert re.search(r'#define BTN_REBOOT_HOLDOFF_TICKS\s+\(120 \* 100\)', btn_src)

# watchdog of the network alarm thread, LAN DHCP retry chain
health_src = source_of('init/health.c')
tick = c_function(health_src, 'void health_tick(void)')
assert 'if (++full < 10)' in tick and 'full = 0;' in tick and 'LAN_dhcp_watch();' in tick, 'a timeout table full for 5 minutes is not alive'
lan_src = source_of('init/lan_start.c')
assert 'timeout((timeout_fun *)mon_snd_cmd, (void *)MON_CMD_LAN_DHCPC' not in lan_src, 'the retries go through lan_dhcp_kick'
kick = c_function(lan_src, 'static void lan_dhcp_kick(void *arg)')
assert 'lan_dhcp_arm(100);' in kick and 'lan_dhcp_queued = 1;' in kick
retry = c_function(lan_src, 'void LAN_dhcp_retry(void)')
assert 'if (mon_snd_cmd(MON_CMD_LAN_INIT)) {' in retry and retry.index('lan_dhcp_active = 0;') > retry.index('MON_CMD_LAN_INIT')
watch = c_function(lan_src, 'void LAN_dhcp_watch(void)')
assert 'lan_dhcp_active && !lan_dhcp_armed && !lan_dhcp_queued' in watch
assert 'static void lan_dhcp_arm(int delay)' in lan_src, 'not "ticks": a macro of sys/param.h'

# log ring: the character is stored with interrupts off
putc = c_function(source_of('init/logbuf.c'), 'void logbuf_putc(char c)')
assert putc.index('HAL_DISABLE_INTERRUPTS(old);') < putc.index('ring[i & (LOG_SIZE - 1)] = c;') < putc.index('HAL_RESTORE_INTERRUPTS(old);')

# flash: an erase that does not finish is an error; kept data read back
spi_src = (repo / 'packages/devs/flash/spi/ra305x/v3_0/src/mx25lxxx.c').read_bytes().decode('latin1').replace('\r\n', '\n')
erase = c_function(spi_src, 'static int mx25lxxx_erase_sector(struct cyg_flash_dev *dev, cyg_flashaddr_t block_base)')
assert erase.count('retval = raspi_wait_ready(1500) ? CYG_FLASH_ERR_ERASE : CYG_FLASH_ERR_OK;') == 2 and 'retval = CYG_FLASH_ERR_OK;' not in erase
assert 'tBE2' in erase and 'raspi_wait_ready(950)' not in spi_src, 'erase wait above the datasheet maximum (VS011)'
flsh_src = source_of('drivers/flshdrv.c')
ferase = c_function(flsh_src, 'int flsh_erase(unsigned int addr, unsigned int len)')
assert ferase.count('flsh_verify(') == 2 and 'if (rc != CYG_FLASH_ERR_OK) {' in ferase, 'program-back verified, a failed erase stops'
assert 'static int flsh_verify(cyg_flashaddr_t a, const char *p, unsigned int len)' in flsh_src
commit_prof = source_of('cfg/cfg_prof.c')
commit = c_function(commit_prof, 'int CFG_commit(int id)\n{')
assert 'CFG_commit: %d change(s), last key %s (%08x), flags %x, caller %08x\\n' in commit
assert 'CFG_id2str(cfg_last_cid), cfg_last_cid, id,' in commit and '__builtin_return_address(0)' in commit
load_fn = c_function(commit_prof, 'int CFG_load(')
assert re.search(r'if \(!rc && cfg_from_backup == 1\) \{.*?cfg_flash\.offset = 0;\s*cfg_flash\.len = flsh_cfg_sz;', load_fn, re.S), 'after a load from the backup copy the next save erases the main window'
assert 'cfg_last_cid = cid;' in c_function(commit_prof, 'static void cfg_count_update(unsigned int cid)')

# time after the 2036 NTP rollover, seed saved under the group lock, random pool locked
wg_src = source_of('wg/wg_ecos.c')
wg_time_src = source_of('wg/wg_time.h')
assert 'ref == 0 || ref > secs' in wg_time_src and 'secs >= WG_NTP_TO_UNIX' in wg_time_src and '61505152' not in wg_src and 'if (secs < 3900000000UL) return -1;' not in wg_time_src
renew = c_function(wg_src, 'static void seed_renew(int delayable)\n{')
assert renew.index('group_cfg_lock();') < renew.index('CFG_set_str(CFG_SYS_RND_SEED, val);') < renew.index('CFG_save_user()') < renew.index('group_cfg_unlock();')
assert 'CFG_get_strn(CFG_SYS_GROUP_ROLE, role, sizeof role);' in wg_src, 'a group node renews its seed too'
rnd = c_function(source_of('crypto/sys_ecos.c'), 'long x_getrandom(void *b, size_t n)')
assert rnd.index('cyg_scheduler_lock();') < rnd.index('pool_ctr++;') < rnd.index('cyg_scheduler_unlock();') and rnd.index('blake2s_final(&x, pool_key);') < rnd.index('cyg_scheduler_unlock();')
assert 'renewed every boot' not in source_of('crypto/sys_ecos.c')
print('PASS: 3.6.11 system: no config erase without a backup copy, cut backup refused, bounded seed copy, buttons held at load ignored and no button restart in the first 2 minutes, alarm watchdog with a full timeout table, LAN DHCP retries never lost, DHCP T1/T2 clamped, log store with interrupts off, SPI erase errors, program-back verified, NTP era 1, seed under the group lock and on group nodes, locked random pool')

# the delayed seed renewal does not save unsaved changes; LAN address fix never asks for a save
with tempfile.TemporaryDirectory() as temp:
    cfile, binary = Path(temp) / 'seed_renew.c', Path(temp) / 'seed_renew'
    harness = (repo / 'tools/seed_renew_test.c').read_text()
    assert harness.count('/* SEED_RENEW */\n') == 1
    cfile.write_text(harness.replace('/* SEED_RENEW */\n', renew.replace('\r\n', '\n')))
    run('seed_renew', ['gcc', '-std=gnu99', '-Wall', str(cfile), '-o', str(binary)], check=True)
    run('seed_renew', [str(binary)], check=True)
assert 'seed_renew(1);' in wg_src and wg_src.count('seed_renew(0);') == 1, 'only the new key is saved at once'
assert 'telnet_accepted = telnet_last_rx;' in source_of('cli/cmd_proc.c'), 'telnet login deadline counted from the accept'
# LAN address in the same network as the Internet side: the real block of config_wans on the host
wan_c = source_of('init/wan_start.c')
with tempfile.TemporaryDirectory(prefix='tomada-lan-conflict-') as temp:
    block = wan_c[wan_c.index('#define _STEP 7\n'):wan_c.index('#endif /* AUTO_FIX_IP_CONFLICTS */')]
    (Path(temp) / 'lan_conflict.inc').write_text(block, encoding='latin1')
    binary = Path(temp) / 'lan_conflict_test'
    run('lan_conflict', ['gcc', '-std=gnu99', '-Wall', f'-I{temp}', '-o', str(binary), str(repo / 'tools/lan_conflict_test.c')], check=True)
    run('lan_conflict', [str(binary)], check=True)
assert 'CFG_COM_SAVE' not in wan_c, 'wan_start saves only through CFG_save_user'
print('PASS: no automatic save of unsaved changes, telnet login deadline')
print('PASS: LAN address conflict: restart only after the new address is saved and solves it')

# 3.6.11: backup and restore up to 32000 bytes, CLI profile bound, accept help text, version
api_b = source_of('websrc/cgi/cgi_v2/cgi_api.c')
assert 'CFG_backup_text(buf, 32768)' in c_function(api_b, 'void CGI_config_backup(http_req *req)'), 'backup buffer'
assert 'len > 32000)' in c_function(api_b, 'void CGI_config_restore(http_req *req)'), 'restore limit'
restore_body = c_function(api_b, 'void CGI_config_restore(http_req *req)')
assert restore_body.index('GROUP_BUSY_ERR') < restore_body.index('CFG_restore_text(copy'), 'no restore while a group controller waits for its members'
assert re.search(r'#define\s+HTTPD_BODY_CONFIG_MAX\s+\(40\*1024\)', source_of('httpd/src/httpd.c')), 'restore body limit'
assert 'f.size > 32000' in js_all
assert 'CFG_write_prof(fb, CFG_PROFILE_LEN_MAX - 1024)' in source_of('cli/cmd_cfg.c'), 'room for the last item'
assert 'are taken only when ticked here' in source_of('websrc/web/index.html')
print('PASS: 3.6.11 settings backup and restore up to 32000 bytes, CLI profile bound, admin and maintenance opt-in text')
# Review fixes of 3.6.11
sntp = c_function(source_of('wg/wg_ecos.c'), 'static int sntp_ask(')
assert '(pkt[0] >> 6) == 3 || pkt[1] == 0 || pkt[1] > 15' in wg_time_src and '(pkt[0] & 7) != 4' in wg_time_src, 'SNTP: no LI 3, stratum 0 or above 15, server mode only'
assert 'if (zero)' in wg_time_src, 'SNTP: no zero transmit timestamp'
assert sntp.index('wg_sntp_parse(pkt, n, &nu)') < sntp.index('clock_base_unix = nu;')
flsh = c_function(source_of('drivers/flshdrv.c'), 'int flsh_erase(')
full_branch = flsh[flsh.index('if ((addr <= baddr) && ((addr + len) >= baddr_end))'):flsh.index('} else if (((addr+len) > baddr)')]
assert 'rc != CYG_FLASH_ERR_OK' in full_branch and 'rc = -1;' in full_branch and 'break;' in full_branch, 'flsh_erase: full block erase error stops the loop'
post_unl = c_function(source_of('httpd/src/httpd.c'), 'static int http_post_unlocked(')
assert "q[j] == '%' || q[j] == '+'" in post_unl and post_unl.index("q[j] == '%'") < post_unl.index('"ACTION="'), 'escaped field names keep the lock'
assert '%41CTION=telnet&ACTION=diag' in (router.parent.parent / 'tools' / 'http_post_test.c').read_text(), 'host test of the escaped name'
mon_fw = source_of('init/mon_task.c')
fw_up = mon_fw[mon_fw.index('/* the rules put back after the WAN stop'):]
assert fw_up.index('FW_flush();') < fw_up.index('FW_init();') < fw_up.index('fw_reload_unlock();'), 'FW_init after a flush: boot order of the rules'
auth_src = source_of('websrc/auth/auth_v2/auth_check.c')
kick = c_function(source_of('init/lan_start.c'), 'static void lan_dhcp_kick(')
assert kick.index('lan_dhcp_queued = 1;') < kick.index('mon_snd_cmd(MON_CMD_LAN_DHCPC)') < kick.index('lan_dhcp_queued = 0;'), 'queued set before the send, reset on failure'
assert re.search(r'lan_dhcp_active = 0;\s*lan_dhcp_queued = 0;\s*untimeout\(', source_of('init/lan_start.c')), 'static LAN: no DHCP chain left'
# 64-bit interface totals (lib/net_stat.c): 10 slots, and the 30 s fold covers every interface of the page
netif_src = source_of('lib/net_stat.c')
netif_upd = c_function(netif_src, 'void netif_totals_update(')
assert re.search(r'#define NETIF64_MAX\s+11\b', netif_src), 'NETIF64_MAX is 11'
assert all(f'"{n}"' in netif_upd for n in ['eth0', 'eth1', 'apcli0'] + [f'ra{i}' for i in range(7)] + ['wg0']), 'netif_totals_update folds eth0, eth1, apcli0, ra0..ra6 and wg0'
assert 'cgiFunc ignores the legacy CMD' in source_of('websrc/cgi/cgi_v2/cgi_api.c') and 'runs CGI_do_cmd for any POST' not in source_of('websrc/cgi/cgi_v2/cgi_api.c')
print('PASS: 3.6.11 review fixes: SNTP zero/KoD/alarm refused, flsh_erase full-block error, escaped form names keep the lock, FW_init after flush, limiter table-full delay, DHCP queued flag, stale comment')
# 3.6.12
dhcpc_src = source_of('dhcpc/src/dhcpc.c')
man = dhcpc_src[dhcpc_src.index('CFG_WAN_DHCP_MAN, &val'):]
man = man[:man.index('else')]
assert 'lease->expiry' in man and 'lease->leased_time' not in man, 'manual DHCP: timeout in ticks (expiry), not seconds'
btn_src = source_of('init/btn_func.c')
board = c_function(btn_src, 'static void btn_board_init(void)')
assert '#if BOARD_LV_WR01M' in board and 'HAL_SYSCTL_REG(0x60)' in board and '~(3UL << 24)' in board and '|= 1UL << 24' in board, 'GPIO45-46 (UART1 group) made GPIO on the LV-WR01M'
assert btn_src.index('btn_board_init();') < btn_src.index('cyg_thread_create(10, btn_thread'), 'pin group set before the button thread'
uplink = btn_src[btn_src.index('case BTN_A_UPLINK:'):]
assert uplink.index('wifi_ui_is_busy()') < uplink.index('wlan_drv_set("apcli0", "ApCliEnable=0")') and 'reconnect skipped: Wi-Fi is being applied' in uplink, 'button reconnect waits for the Wi-Fi worker'
assert 'int wifi_ui_is_busy(void) { return wifi_ui_busy; }' in source_of('websrc/cgi/cgi_v2/cgi_api.c')
grp_src = source_of('init/group.c')
for fn in ('int group_command(', 'static int grp_cmd_find('):
    body = c_function(grp_src, fn)
    assert body.count('cyg_scheduler_lock();') == 1 and body.count('cyg_scheduler_unlock();') >= 1, fn + ': g_cmds under the scheduler lock'
assert 'cyg_scheduler_lock();\t/* g_cmds is also written by httpd' in grp_src and 'cyg_scheduler_lock();\n\t\t\t\tmemset(g_cmds, 0, sizeof g_cmds);' in grp_src
ent = c_function(source_of('crypto/sys_ecos.c'), 'void crypto_entropy_add(')
assert ent.index('cyg_scheduler_lock();') < ent.index('blake2s_update(&pool') < ent.index('cyg_scheduler_unlock();'), 'entropy pool under the scheduler lock'
fn_src = source_of('ipfilter/ip_fastnat.c')
assert 'extern char *getifname(void *ptr);' in fn_src and 'extern struct mbuf *m_pullup2(struct mbuf *n, int len);' in fn_src
assert '(nat->nat_ort == NULL) ||\n\t\t\t(rif != nat->nat_ort->rt_ifp)' in fn_src, 'fast path: nat_ort checked before rt_ifp'
chk = c_function(fn_src, 'void nat_check_fcache(')
assert chk.count('nat->nat_fstate.rule') == 1, 'nat_check_fcache: one assignment of fr'
assert 'Fuck' not in source_of('init/httpd_config.c')
assert '(cyg_thread_entry_t *)mon_main' in source_of('init/mon_task.c')
assert '"lstate_full\\":%lu", fr_lstate_full' in source_of('websrc/cgi/cgi_v2/cgi_api.c')
res = c_function(source_of('init/health.c'), 'static void health_resources(void)')
assert 'fr_lstate_full != lstate_seen' in res and 'lstate_quiet = 10;' in res and 'health_event("State table full:' in res, 'state table pressure event, rate limited'
# network buffer peaks and drops between two health rounds still give an event
assert 'health_buf_peak(&buf_peak, pct, drops)' in res and 'health_event("Network buffers at %u%% peak since start (%s), %lu times full", pct, pool, drops);' in res
assert 'peak = health_buf_worst(mt, mp, ct, cp, &pool);' in res and 'pct = peak;' in res and res.count('peak, drops);') == 2, 'every buffer event carries the higher of the mbuf and cluster peaks'
assert 'health_buf_log(cu, ct, cp, mu, mt, mp, drops, cl_drops, &ro);' in res, 'the hourly line gets the mbuf values'
# mbuf pool of 300 KB in every configuration and in the tracked linker script (the clusters keep 2400 KB)
for rel in ('.config', 'defconfig', 'config/ap_router/outline/config', 'config/ap_router/outline/defconfig'):
    assert re.search(r'^CONFIG_NET_MBUF_USAGE=300$', source_of(rel), re.M), rel + ': mbuf pool size'
assert re.search(r'^CONFIG_NET_MBUF_USAGE=300$', (repo / 'default_config/w1.config').read_text(), re.M), 'w1.config: mbuf pool size'
assert res.count('buf_said = 1;') == 2 and 'if (buf_said)\n\t\thealth_buf_reported(&buf_peak, pct, drops);\n\telse if (health_buf_peak(&buf_peak, pct, drops))' in res, 'one buffer event a round, its values marked as reported'
assert 'health_event("Network buffers back to %u%% (peak %u%%), %lu times full", pct,' in res, 'the recovery event carries peak and drops'
with tempfile.TemporaryDirectory(prefix='tomada-health-peak-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    peak_src = source_of('init/health.c')
    peak_impl = peak_src[peak_src.index('#define BUF_PEAK_MIN'):peak_src.index('/* Failed handshake events', peak_src.index('#define BUF_PEAK_MIN'))]
    cfile.write_text((repo / 'tools/health_peak_test.c').read_text().replace('/* IMPLEMENTATION */', peak_impl))
    run('health_peak', ['gcc', '-std=gnu99', '-Wall', f"-I{router / 'include'}", str(cfile), '-o', str(binary)], check=True)
    run('health_peak', [str(binary)], check=True)
assert 'lstate_full' in source_of('websrc/web/llms.txt')
print('PASS: 3.6.12 DHCP manual timeout in ticks, WPS pin group GPIO, group commands locked, button reconnect vs Wi-Fi worker, entropy lock, fast NAT prototypes and NULL check, 32 login slots, state table pressure')

# 3.6.12: compact "Devices in the group" table (source assertions)
assert '<div class="grp-cards" id="grp-peers"' in page and 'grp-table' not in page + parts['index.css'] + parts['group.js'], 'group: cards, no table'
assert re.search(r'\.grp-cards\{display:grid[^}]*gap:12px\}', parts['index.css']) and '.grp-card>details{margin-top:auto' in parts['index.css'], 'group: cards side by side have the same height'
assert "'grp-acts'" in parts['group.js'], 'actions in one row container'
assert re.search(r'\.grp-acts\{display:flex;flex-wrap:wrap', parts['index.css']), 'actions side by side'
print('PASS: 3.6.12 compact group devices table')

# 3.6.13: light backlog items (group command slot, memory text, idle deadline, peer default; empty state table, dead code, lan_start/net_rt warnings, SPI program errors, port range from 1)
# 3.6.13: group light fixes (source assertions)
serve_b = c_function(grp_src, 'static void grp_serve(int ls, char *buf)')
find_b = c_function(grp_src, 'static int grp_cmd_find(const unsigned char mac[6], unsigned long ip)')
assert 'cyg_current_time() + 150)' in serve_b and 'cyg_current_time() + 300)' not in serve_b, 'idle connection: 1.5 s read deadline'
assert 'listen(s, 4) < 0' in c_function(grp_src, 'static int grp_tcp_listen(void)'), 'listen backlog 4'
assert 'cmd = g_cmds[i].cmd;' in find_b and 'return cmd;' in find_b and 'slot' not in find_b, 'the command is copied under the lock'
assert 'slot' not in serve_b and 'cmd = grp_cmd_find(mac, from.sin_addr.s_addr);' in serve_b, 'no slot used after the unlock'
assert re.search(r'cyg_scheduler_lock\(\);\n\t+for \(i = 0; i < GROUP_PEERS; i\+\+\)\n\t+if \(g_cmds\[i\]\.cmd == cmd && !memcmp\(g_cmds\[i\]\.mac, mac, 6\)\)', serve_b), 'the delivered command is cleared by MAC under the lock'
assert "p.mem_kb == null ? '–' : memText(p.mem_kb)" in parts['group.js'], 'no "undefined KB" for a peer without memory'

assert peer is None or 'accept=(0x2F, 0x7F)' in peer.read_text(), 'the PC peer announces the firmware default accept (all but admin and maintenance)'
# 3.6.13: light system fixes (source assertions)
ipst_src = source_of('ipfilter/ip_state.c')
assert not re.search(r'^static [^\n]*\b(ips_table|ips_num|ips_wild|ips_stats|icmpreplytype4)\b', ipst_src, re.M), 'no unused upstream state table variables'
cgi_dead = source_of('websrc/cgi/cgi_v2/cgi_api.c')
assert 'int CGI_do_cmd(' not in cgi_dead and 'int CGI_do_cmd(' not in source_of('include/cgi_api.h') and 'CGI_DO_CMD' not in source_of('include/cgi_api.h'), 'the legacy CGI_do_cmd is removed'
assert 'httpd_flush_each' not in source_of('httpd/src/httpd.c'), 'no flush-each-write flag'
lan_w = source_of('init/lan_start.c')
assert re.search(r'^extern int opmode;$', lan_w, re.M) and 'extern  opmode;' not in lan_w and lan_w.count('extern int opmode;') == 1, 'opmode is declared once, as int'
assert lan_w.index('extern void DHCPC_renew(const char *intf);') < lan_w.index('DHCPC_renew(LAN_NAME);'), 'DHCPC_renew is declared before its first use'
assert 'if(value > 16) return -1;' in c_function(lan_w, 'int Wireless_down()'), 'Wireless_down returns a value on every path'
netrt_src = source_of('lib/net_rt.c')
assert all(h in netrt_src for h in ('#include <stdlib.h>', '#include <arpa/inet.h>', '#include <cfg_def.h>', 'extern int Check_IP(char *str);', 'extern int Check_MASK(char *str);')), 'net_rt.c declares what it calls'
spi_src = (repo / 'packages/devs/flash/spi/ra305x/v3_0/src/mx25lxxx.c').read_bytes().decode('latin1').replace('\r\n', '\n')
spi_prog = c_function(spi_src, 'static int mx25lxxx_program(')
assert spi_prog.count('if (raspi_wait_ready(') == 4 and spi_prog.count('return CYG_FLASH_ERR_PROGRAM;') == 3 and re.search(r'\n\traspi_wait_ready\(', spi_prog) is None, 'a page write that never finishes is an error, not ignored'
pf_src = source_of('init/port_fwd.c')
assert 'else if (lo == 1)' in pf_src and '"port <= %d"' in pf_src, 'a range starting at 1 is "port <= hi", not "port 0 >< hi+1"'
# Port forwarding from the tunnel and between the NAT networks
with tempfile.TemporaryDirectory(prefix='tomada-port-fwd-nat-') as temp:
    # the way back: the session of a forwarded connection and its replies (ipfilter/ip_nat.c)
    pf_nat = source_of('ipfilter/ip_nat.c')
    binary = Path(temp) / 'test'
    cfile = Path(temp) / 'port_fwd_nat_test.c'
    impl = ''.join(c_function(pf_nat, sig) for sig in ('void *nat_side_ifp(void *ifp)', 'nat_t *nat_inlookup(fin, flags, p, src, mapdst, write)', 'nat_t *nat_outlookup(fin, flags, p, src, dst, write)'))
    cfile.write_bytes((repo / 'tools/port_fwd_nat_test.c').read_text().replace('/* IMPLEMENTATION */', impl).encode('latin1'))
    run('port_fwd_nat', ['gcc', '-std=gnu99', '-w', '-DCONFIG_NAT_PORT_RESTRICTED_CONE', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('port_fwd_nat', [str(binary)], check=True)
assert 'nat->nat_ifp = nat_side_ifp(fin->fin_ifp);\n\tnat->nat_ptr = np;' in pf_nat, 'a new session belongs to the interface its replies leave on'
fr_check_src = c_function(source_of('ipfilter/fil.c'), 'int fr_check(ip, hlen, ifp, out, mp)')
assert fr_check_src.index('changed = ip_natin(ip, fin);') < fr_check_src.index('list = ipfilter[out][fr_active];'), 'the filter sees the translated destination'
ne_rules = c_function(source_of('init/net_extra.c'), 'void net_extra_fw_rules(void (*set)(char *))\n{')
assert ne_rules.index('pf_fw_load(set);') < ne_rules.index('fw_rules_load(set);') < ne_rules.index('block in quick'), 'the forwarded ports pass before the isolation'
wan_fix = source_of('init/wan_start.c')
assert wan_fix.index('strncpy(old, inet_ntoa') < wan_fix.index('SYS_lan_ip = ip;') < wan_fix.index('health_event("LAN address changed %s to %s') < wan_fix.index('mon_snd_cmd(MON_CMD_REBOOT);'), 'the LAN address change leaves an event with both addresses'
assert len('LAN address changed 192.168.100.100 to 192.168.100.100: same network as the Internet side') < 96, 'the event fits HEALTH_EVENT_TEXT_MAX'
assert re.search(r'#define\s+SYS_INTERNEL_VER_STR\s+"3\.\d+\.\d+"', source_of('include/version.h')), 'version.h: a well-formed "3.N.N" version string (no edit needed at each release)'
print('PASS: 3.6.13 group command copied under the lock, load without memory, 2 s idle deadline and backlog 4, peer default accept; dead code removed, lan_start and net_rt declarations, SPI program errors, port range from 1, version 3.6.15')

# 3.6.13: critical review fixes (incomplete install blocks restarts, failed saves keep the change count, factory reset saves, firewall reload under splimp, SPI wait by time and BP3 bit, login after a password change, 2 s group idle deadline, SNTP era 1 check, 32 timeouts)
# 3.6.13 flash and restart fixes (review findings 1, 2, 6, 9)
# firmware install that did not complete: sticky flag, restart refused, wait without a cap
rb_src = source_of('cli/ramboot.c')
geometry = c_function(rb_src, 'static int rb_flash_geometry(unsigned int size, int erase)')
install = c_function(rb_src, 'static int rb_flash_install(const unsigned char *image, unsigned int size)')
assert 'static volatile int rb_fw_incomplete;' in rb_src and rb_src.count('rb_fw_incomplete = 0;') == 1 and rb_src.count('rb_fw_incomplete = 1;') == 1, 'one place sets the flag, one clears it'
assert 'if (!rb_block_blank(pos,n)) rb_fw_incomplete = 1;' in rb_src, 'the flag is raised only when the erase changes a block'
assert geometry.index('rb_fw_incomplete = 1;') < geometry.index('cyg_flash_erase(pos,n,&err)'), 'the flag is set before the first erase'
assert install.index('rb_flash_verify(TF_FW_FIRST,image,size)') < install.index('rb_fw_incomplete = 0;') < install.rindex('return 0;'), 'cleared only after the header and the whole image are verified'
assert 'int ramboot_fw_incomplete(void) { return rb_fw_incomplete; }' in rb_src
mon_src = source_of('init/mon_task.c')
allowed = c_function(mon_src, 'static int mon_reboot_allowed(void)')
assert 'while (ramboot_flash_busy())' in allowed and 'wd_alive(WD_MON);' in allowed and allowed.index('wd_alive(WD_MON);') < allowed.index('cyg_thread_delay(10);'), 'the thread watchdog is fed while waiting for the install'
assert '1800' not in mon_src and 'waited' not in allowed, 'no time cap: a restart in the middle of the install is the same as a power cut'
assert allowed.index('ramboot_flash_busy()') < allowed.index('ramboot_fw_incomplete()') < allowed.index('Restart refused: the firmware install did not complete; install the firmware again\\n'), 'the flag is read after the install ended'
case_reboot = mon_src[mon_src.index('case MON_CMD_REBOOT:'):]
case_reboot = case_reboot[:case_reboot.index('break;', case_reboot.index('cmd |= MON_CMD_WAN_STOP;'))]
assert case_reboot.index('mon_reboot_allowed()') < case_reboot.index('cmd = 0;') < case_reboot.index('cmd |= MON_CMD_WAN_STOP;'), 'a refused restart stops nothing: the device keeps working'
final_reboot = mon_src[mon_src.index('if (cmd & MON_CMD_REBOOT)\n'):]
final_reboot = final_reboot[:final_reboot.index('sys_reboot();')]
assert final_reboot.index('mon_reboot_allowed()') < final_reboot.index('continue;') < final_reboot.index('CFG_save_before_reboot();') < final_reboot.index('0xb0000034'), 'checked again before the reset'
api_src = source_of('websrc/cgi/cgi_v2/cgi_api.c')
assert 'WEB_printf(req, ",\\"incomplete\\":%d,\\"cal_incomplete\\":%d}}", ramboot_fw_incomplete(), ramboot_cal_incomplete());' in api_src and 'extern int ramboot_fw_incomplete(void);' in api_src, 'wifi_state firmware.incomplete'
assert 'state.firmware && state.firmware.incomplete' in js_all and 'The firmware install did not complete' in js_all and "'bad')" in js_all[js_all.index('state.firmware.incomplete'):][:420], 'red message on the status page'
llms_src = source_of('websrc/web/llms.txt')
assert 'incomplete (1 when an installation started erasing' in llms_src and 'firmware.incomplete stays 1' in llms_src
# a refused or failed save keeps the pending changes; factory reset always writes
cfg_src = source_of('cfg/cfg_prof.c')
save_fn = c_function(cfg_src, 'int CFG_save(int id)')
assert re.search(r'\n    if \(!rc\) \{\n        CFG_LOCK\(\);\n        cfg_update_cnt = cfg_update_cnt > saved_update \? cfg_update_cnt - saved_update : 0;\n        cfg_state_cnt = cfg_state_cnt > saved_state \? cfg_state_cnt - saved_state : 0;\n        CFG_UNLOCK\(\);\n    \}\n', save_fn) and save_fn.count('cfg_state_cnt =') == 1, 'only a save that wrote counts the changes as saved'
assert save_fn.index('if (rc) {') < save_fn.index('cfg_update_cnt = cfg_update_cnt >') and save_fn.rindex('free(snap);') < save_fn.index('cfg_update_cnt = cfg_update_cnt >')
assert 'cfg_count_update(cid);' in cfg_src and cfg_src.count('cfg_update_cnt++') == 1, 'set/del count through cfg_count_update'
assert 'ramboot_fw_incomplete()' in before and before.index('cfg_keep_state_only()') < before.index('CFG_save(0)'), 'restart save: state only, not after an incomplete install'
assert re.search(r'CFG_commit\(CFG_DELAY_EVENT\);\s*/\*[^*]*\*/\s*if \(CFG_save_user\(\)\)', source_of('init/httpd_config.c')), 'profile upload saves at once'
reset_fn = c_function(cfg_src, 'void CFG_reset_default()')
assert reset_fn.index('CFG_commit(CFG_DELAY_EVENT);') < reset_fn.index('cfg_update_cnt = 1;') < reset_fn.index('CFG_save_user()') and 'for (tries = 0; tries < 3; tries++)' in reset_fn and 'if (!CFG_save_user())\n\t\t\tbreak;' in reset_fn, 'factory reset marks the changes pending and retries (the third try erases without a backup)'
# the firewall reload of the WAN up path holds the network like the other two
up = mon_src[mon_src.index('FW_init loads\n'):]
up = up[:up.index('fw_reload_unlock();')]
assert re.search(r'CFG_get\(CFG_FW_EN, &val\);\n\t+if \(val == 0\) \{\n\t+s = splimp\(\);\n\t+FW_flush\(\);\n\t+FW_init\(\);\n\t+flush_fcache\(\);\n\t+splx\(s\);', up), 'FW_EN=0: flush, init and fast-path flush under splimp'
assert re.search(r'\} else \{\n\t+FW_flush\(\);\n\t+FW_init\(\);\n\t+s = splimp\(\);\n\t+flush_fcache\(\);\n\t+splx\(s\);', up)
# SPI wait: time based, bit 5 is an error only on the Atmel chip
spi_src = (repo / 'packages/devs/flash/spi/ra305x/v3_0/src/mx25lxxx.c').read_bytes().decode('latin1').replace('\r\n', '\n')
wait = c_function(spi_src, 'static int raspi_wait_ready(int sleep_ms)')
assert '500000' not in wait and 'cyg_current_time()' in wait and '#include <cyg/kernel/kapi.h>' in spi_src, 'the wait ends on the clock'
assert 'unsigned int ms = (unsigned int)sleep_ms * 2 + 20;' in wait and 'max_polls = ms * 100' in wait and 'udelay(10);' in wait, 'twice the requested time plus 20 ms; the poll count bounds it if the clock does not run'
assert 'cyg_uint8 busy = SR_WIP;' in wait and wait.index('spi_chip_info->id == MFR_ATMEL') < wait.index('busy |= SR_EPE;') and 'SR_WIP | SR_EPE' not in wait, 'SR_EPE counts only on the Atmel AT25DF'
assert '#define MFR_ATMEL\t\t0x1f' in spi_src
assert 'raspi_wait_ready(1500)' in spi_src and wait.index('raspi_read_sr(&sr)') < wait.index('return 0;') < wait.index('flash: not ready after')
# 3.6.13 review fixes: login limiter during a refusal, group read deadline, SNTP era 1, timeout table
group_fx = source_of('init/group.c')
assert 'grp_read_all(s, req, sizeof req, cyg_current_time() + 150)' in group_fx and 'cyg_current_time() + 100)' not in c_function(group_fx, 'static void grp_serve(int ls, char *buf)'), 'idle connection: 1.5 s read deadline'
wg_fx = source_of('wg/wg_ecos.c')
assert 'secs < 3900000000UL' in wg_time_src and 'ref == 0 || ref > secs' in wg_time_src and 'secs >= WG_NTP_TO_UNIX' in wg_time_src, 'SNTP era 1 needs an era 1 reference timestamp'
assert re.search(r'#define NTIMEOUTS 32\b', source_of('tcpip/os/timeout.c')), 'timeout table: 32 slots'
print('PASS: 3.6.13 critical review fixes: restarts refused after an incomplete install and never cut an install, failed saves keep pending changes, factory reset always saves, firewall reload under splimp, SPI wait by time and no BP3 false error, login after a password change, 2 s idle group deadline, SNTP era 1 reference check, 32 timeout slots')
# 3.6.13: second review of patch 0032 (modules started again after a late refused restart, refused logins checked once a second without blocking)
assert final_reboot.index('mon_reboot_allowed()') < final_reboot.index('mon_reboot_refused(cmd);') < final_reboot.index('continue;') and '(cmd & ~0xff) | MON_CMD_INIT' in c_function(mon_src, 'static void mon_reboot_refused(int cmd)'), 'a late refused restart starts the stopped modules again'
print('PASS: 3.6.13 second review: modules restarted after a late refused restart, refused logins checked once a second without blocking the HTTP thread')
# 3.6.14: CGI and page improvements
api14 = source_of('websrc/cgi/cgi_v2/cgi_api.c')
scan14 = c_function(api14, 'void CGI_wifi_scan(http_req *req)')
assert 'if (req->method != METHOD_POST) { WEB_printf(req,"ERROR: POST required"); return; }' in scan14 and 'POST required\\",\\"raw' not in scan14, 'a GET of the scan answers as the other POST-only pages'
ds14 = api14[api14.index('wifi_ui_get_uplink(sc, &ul)'):]
ds14 = ds14[:ds14.index('else\n            WEB_printf(req, ",\\"uplink\\":null");')]
assert '\\"connected\\"' not in ds14 and 'ul.connected' not in ds14 and '\\"tx\\":%u,\\"rx\\":%u}' in ds14, 'device_state.uplink has no always-zero connected field'
assert 'd.uplink.connected' not in js_all, 'the page does not use uplink.connected'
rst14 = c_function(cfgp_text, 'int CFG_restore_text(char *buf, int n)')
assert rst14.index('CFG_init_prof();') < rst14.index('CFG_read_prof(buf, n)') and 'CFG_SYS_WG_KEY' in rst14 and 'CFG_SYS_RND_SEED' in rst14 and 'cfg_update_cnt = 1;' in rst14, 'restore: defaults first, device key and seed kept, save pending'
fw14 = c_function(api14, 'void CGI_fw_apply(http_req *req)')
assert fw14.index('CFG_get_strn(FW_RULE_CFG(i), line, sizeof line);') < fw14.index('if (!strcmp(line, want)) continue;') < fw14.index('cfg_undo_set(&undo, FW_RULE_CFG(i), want)'), 'fw_apply writes only the rules that changed'
assert 'CFG_set_str(FW_RULE_CFG(i), i < n ? out[i] : "")' not in fw14, 'fw_apply no longer sets every rule key'
grp14 = c_function(api14, 'void CGI_group_apply(http_req *req)')
assert 'WEB_query(req,"FORGET")' in grp14 and 'FORGET=1 needs ROLE=off' in grp14 and 'CFG_SYS_GROUP_KEY, CFG_SYS_GROUP_SALT, CFG_SYS_GROUP_SET' in grp14, 'group_apply: FORGET=1 with ROLE=off drops the key, its salt and the shared set'
assert 'id="grp-forget"' in page and 'Forget key' in page and "body.set('FORGET', '1')" in parts['group.js'], 'Group tab: Forget key'
assert 'id="admin-open-warn"' in page and "$('admin-open-warn').hidden = !!state.admin_password_set;" in js_all and 'download the settings backup' in page, 'Access: a clear warning without an admin password'
assert 'first 65 minutes after power-up' in page and 'happens the next day' in page, 'Automatic restart: the 65 minute rule and the next-day rule'
assert 'returns to its default value' in page, 'Restore: missing settings return to their default'
# 3.6.14: DNS and DDNS do nothing in repeater mode, httpd extra[] terminated, empty-output strings, CLI improvements
dns_src = source_of('dnsmasq/src/dnsmasq.c')
ddns_src = source_of('ddns/ddns_main.c')
net_src = source_of('cli/cmd_net.c')
assert re.search(r'void DNS_init\(void\)\s*\{[^}]*?if \(opmode == 3\)\s*return;', dns_src), 'DNS_init does nothing in repeater mode'
assert re.search(r'void DNS_update\(void\)\s*\{[^}]*?if \(opmode == 3\)\s*return;', dns_src), 'DNS_update does nothing in repeater mode'
assert re.search(r'void DDNS_init\(void\)\s*\{[^}]*?if \(opmode == 3\)\s*return;', ddns_src), 'DDNS_init does nothing in repeater mode'
assert 'DNS relay is off in repeater mode' in net_src and net_src.index('DNS relay is off in repeater mode') < net_src.index('DNS_shutdown();', net_src.index('net_dns_cmd(int argc')), 'net dns restart reports repeater mode before touching the daemon'
httpd_src = source_of('httpd/src/httpd.c')
assert 'strcpy(extra, (fileptr->flag & CACHE) ? "Cache-Control: no-cache" : "");' in httpd_src, 'do_file always terminates extra[] (diag_snprintf with nothing to write does not)'
assert re.search(r"item\[0\] = 0;\s*snprintf\(item, sizeof item, \"%s\", val\);", source_of('init/group.c')), 'grp_item_set terminates item before snprintf'
rb14 = source_of('cli/ramboot.c')
assert 'flash boot-env 0x%x-0x%x crc32=%08x' in rb14 and 'flash config-sector 0x%x-0x%x crc32=%08x' in rb14 and 'flash calibration 0x%x-0x%x crc32=%08x' in rb14 and 'TF_FW_FIRST-1,crc' in rb14, 'ramboot prints the flash ranges as first-last (for example 0x40000-0x4ffff)'
os14 = source_of('cli/cmd_os.c')
assert '#define OS_SPI_RD_MAX 4096' in os14 and 'if (len > OS_SPI_RD_MAX)' in os14 and 'len too large (max %d)\\n", OS_SPI_RD_MAX' in os14, 'spi rd refuses a length above OS_SPI_RD_MAX'
assert 'if (!net_dhcpc_active(argv[1]))' in net_src and 'printf("DHCP client not active\\n");' in net_src, 'net dhcpc remain says when the client is not active'
llms14 = (web / 'llms.txt').read_text(encoding='utf-8')
assert 'a GET answers "ERROR: POST required"' in llms14 and 'ROLE=off&FORGET=1' in llms14 and 'uplink.connected' not in llms14 and 'connected seconds' not in llms14, 'llms.txt: FORGET=1, GET of the scan, no uplink.connected'
print('PASS: 3.6.14 DNS and DDNS off in repeater mode, httpd extra[], empty string from grp_item_set, CLI messages, llms.txt')
print('PASS: 3.6.14 scan GET answer, no uplink.connected, complete restore, fw_apply writes changed rules only, group Forget key, admin and restart notes')
restore_fn = c_function(source_of('websrc/cgi/cgi_v2/cgi_api.c'), 'void CGI_config_restore(http_req *req)')
assert restore_fn.index('group_cfg_lock();') < restore_fn.index('CFG_restore_text(copy, len)') < restore_fn.index('group_cfg_unlock();') < restore_fn.index('cfg_commit_save()'), 'config restore: settings lock around CFG_restore_text, released before the save'
print('PASS: 3.6.14 config restore keeps the admin password unless the file has one, under the settings lock')
# Reason for the last restart: RAM record in an area of the linker script, announced where the reason is known
for ld_name in ('target.ld', 'arch/mips/target.ld.tmp'):	# the generated script is in the upstream tree: both are kept equal
    ld_src = source_of(ld_name)
    assert ld_src.index('__bss_end = .;') < ld_src.index('. = ALIGN (0x4000); restart_reason_area = .; . = . + 64;') < ld_src.index('__heap1 = ALIGN (0x8);'), f'{ld_name}: restart record after the BSS (not cleared at start-up), before the heap, on a 16 KB boundary'
assert 'restart_reason.o' in source_of('init/Makefile'), 'restart_reason.c is built'
rr_src = source_of('init/restart_reason.c')
assert '| 0x20000000U' in rr_src and 'extern unsigned char restart_reason_area[];' in rr_src, 'the record is read and written through the uncached alias of the linker area'
main_src = source_of('init/main.c')
assert main_src.index('restart_reason_take(0);') < main_src.index('logbuf_capture();') < main_src.index('CFG_start(1);'), 'the record is read first thing in main()'
health_src = source_of('init/health.c')
assert 'snprintf(ev.text, sizeof(ev.text), "Started (%s)", restart_reason_text(restart_reason_last(0)));' in health_src and 'restart_crash_last(&c)' in health_src and 'health_event("Started' not in health_src, 'the Started event carries the reason'
assert 'health_started();' in c_function(health_src, 'void health_tick(void)') and 'health_started();' in c_function(health_src, 'void health_event(const char *fmt, ...)'), '"Started" is recorded by the first event or round'
assert re.search(r'health_event\("Restarting: %s", d\);\s*restart_reason_set\(RR_UPLINK, 0\);\s*mon_snd_cmd\(MON_CMD_REBOOT\);', health_src), 'uplink restart announces its reason'
assert re.search(r'health_event\("Restarting: RAM trial[^"]*"\);\s*restart_reason_set\(RR_RAM_TRIAL, 0\);\s*mon_snd_cmd\(MON_CMD_REBOOT\);', health_src), 'RAM trial restart announces its reason'
sched_src = source_of('init/sched.c')
# default time zone: UTC in the firmware, in the factory settings and on the page
assert 'return -180' not in sched_src and "if (!v[0]) return 0;" in sched_src, 'sched.c: UTC when no time zone is set'
assert '\nSYS_TZ_OFFSET=0\n' in source_of('config/ap_router/outline/profile.txt'), 'factory settings: UTC'
assert "state.tz_offset : 0)" in source_of('websrc/web/system.js'), 'system.js: UTC when the state has no time zone'
# the CI looks for eCos_root.img: the name must not depend on the user who builds
assert re.search(r'^IMAGE_NAME = eCos_root$', (repo / 'Makefile').read_text(encoding='utf-8'), re.M), 'Makefile: fixed image name'
assert re.search(r'restart_reason_set\(RR_SCHEDULED, 0\);\s*mon_snd_cmd\(MON_CMD_REBOOT\);', sched_src), 'scheduled restart announces its reason'
assert sched_src.index('#include <restart_reason.h>') < sched_src.index('#endif'), 'sched.c: the header only in the firmware build (the host test has no include path for it)'
assert re.search(r'restart_reason_set\(RR_GROUP, 0\);\s*mon_snd_cmd\(MON_CMD_REBOOT\);', source_of('init/group.c')), 'group restart announces its reason'
btn_src = source_of('init/btn_func.c')
assert re.search(r'restart_reason_set\(RR_BUTTON, 0\);\s*mon_snd_cmd\(MON_CMD_REBOOT\);', btn_src) and re.search(r'btn_factory_reset\(ramboot_fw_incomplete\(\), CFG_reset_default\)[^;]*\{.*?\} else \{.*?restart_reason_set\(RR_BUTTON, 1\);\s*mon_snd_cmd\(MON_CMD_REBOOT\);', btn_src, re.S), 'button restart (detail 0) and factory defaults (detail 1)'
swrst_src = source_of('drivers/swrst.c')
cfgcmd_src = source_of('cli/cmd_cfg.c')
assert 'ramboot_fw_incomplete()' in swrst_src and swrst_src.index('ramboot_fw_incomplete()') < swrst_src.index('CFG_reset_default();'), 'swrst: incomplete install checked before factory defaults'
assert 'ramboot_fw_incomplete()' in cfgcmd_src and cfgcmd_src.index('ramboot_fw_incomplete()') < cfgcmd_src.index('CFG_reset_default();'), 'cmd_cfg: incomplete install checked before factory defaults'
assert 'health_event("Restart refused' in source_of('init/mon_task.c'), 'mon_task: refused restart is logged'
rb_src = source_of('cli/ramboot.c')
assert re.search(r'restart_reason_set\(RR_INSTALL, 0\);\s*cyg_thread_delay\(200\);\s*mon_snd_cmd\(2', rb_src), 'the end of an installation announces its reason'
assert re.search(r'rb_dma_stop\(&eth, &wifi\) < 0\).*?return -1;\s*\}\s*restart_reason_set\(RR_RAM_TEST, 0\);.*?memcpy\(\(void \*\)RB_TRAMP', rb_src, re.S), 'Test in RAM announces its reason once the DMA is idle, right before the jump'
wd_src = source_of('watchdog/watchdog_main.c')
assert 'mask |= 1 << i;' in wd_src and wd_src.index('wd_tripped = 1;\n\trestart_reason_set(RR_WATCHDOG, mask);') > wd_src.index('mask |= 1 << i;'), 'the thread watchdog announces its reason with the mask of the silent threads'
mon_src = source_of('init/mon_task.c')
assert mon_src.count('restart_reason_cancel();') == 3, 'a refused restart gives the record back to "running" (lost restart, first refusal, mon_reboot_refused)'
assert mon_src.index('restart_reason_default(RR_REQUESTED);') < mon_src.index('CFG_save_before_reboot();') and mon_src.index('restart_reason_default(RR_REQUESTED);') > mon_src.index('Restart refused; modules not restarted'), 'mon_main: a restart nobody announced counts as requested'
api_rr = source_of('websrc/cgi/cgi_v2/cgi_api.c')
assert re.search(r'WEB_printf\(req,"OK"\);\s*restart_reason_set\(RR_REQUESTED, 0\);\s*mon_snd_cmd\(MON_CMD_REBOOT\);', c_function(api_rr, 'void CGI_system_apply(http_req *req)')), 'restart from the page announces its reason'
assert '\\"last_restart\\":\\"%s\\"' in c_function(api_rr, 'void CGI_wifi_state(http_req *req)') and '\\"last_restart\\":\\"%s\\"' in c_function(api_rr, 'void CGI_device_state(http_req *req)'), 'last_restart in wifi_state and device_state'
# the page shows every reason the firmware can give
reasons = re.findall(r'return "(\w+)";', rr_src)
shown = set(re.findall(r"(\w+): '", re.search(r'var RESTART_TEXT = \{(.*?)\};', parts['index.js'], re.S).group(1)))
assert len(reasons) == 14 and set(shown) == set(reasons), 'Last restart: text for each reason (12 announced, unannounced, power_on)'
assert '<dt>Last restart</dt><dd id="st-lastrestart">' in page and "$('st-lastrestart').textContent = state.last_restart" in parts['index.js'], 'Overview: Last restart row'

# cgi_api.c: rollback when a write fails, bounded read, tables of the old CGI removed
assert 'ps_cgi_cmds' not in api_rr and 'as_cgi_cmds' not in api_rr, 'unused command tables of the old CGI are gone'
router_fn = c_function(api_rr, 'static int wifi_ui_is_router(void)\n{')
assert 'CFG_get_str(' not in router_fn and router_fn.count('CFG_get_strn(') == 2, 'wifi_ui_is_router: bounded reads'
routes_fn = c_function(api_rr, 'void CGI_routes_apply(http_req *req)')
assert routes_fn.index('olds[i].had = CFG_get_strn(CFG_RT_ENTRY + i + 1, olds[i].old') < routes_fn.index('rt_routes_remove();') < routes_fn.index('CFG_set_str(CFG_RT_ENTRY + i + 1, line)') < routes_fn.index('if (olds[i].had) CFG_set_str(CFG_RT_ENTRY + i + 1, olds[i].old);') < routes_fn.index('free(olds);'), 'routes_apply: the old lines come back if a write fails'
group_fn = c_function(api_rr, 'void CGI_group_apply(http_req *req)')
assert 'CFG_set_str(' not in group_fn and group_fn.count('goto fail;') == 8 and re.search(r'fail:\s*group_undo_run\(undo, nundo\);\s*CFG_commit\(CFG_NO_EVENT\);\s*WEB_printf\(req,"ERROR: settings could not be applied"\);', group_fn), 'group_apply: every write goes through the undo list'
assert re.search(r'static int group_undo_set\(.*?CFG_get_strn\(id, u\[\*n\]\.old.*?return CFG_set_str\(id, val\);', api_rr, re.S), 'group_undo_set keeps the old value before writing'
dbg_src = (router / 'cli/cmd_dbg.c').read_text()
wd_src = (router / 'watchdog/watchdog_main.c').read_text()
mon_src = (router / 'init/mon_task.c').read_text()
d6_src = (router / 'dhcpv6/common.c').read_text()
# rst: console restart goes through the same guard as the other restarts
assert '"rst" , &sys_rst_cmd' in dbg_src and '"rst" , &sys_reboot' not in dbg_src, 'rst does not call sys_reboot directly'
assert re.search(r'static int sys_rst_cmd\(int argc, char\* argv\[\]\)\s*\{.*?ramboot_flash_busy\(\).*?rst refused.*?ramboot_fw_incomplete\(\).*?rst refused.*?mon_snd_cmd\(MON_CMD_REBOOT\);', dbg_src, re.S), 'rst refuses during/after an incomplete install before sys_reboot'
# thread watchdog: no trip (hardware watchdog keeps being fed) while the install is incomplete
assert re.search(r'if \(!n\)\s*return 0;\s*if \(ramboot_fw_incomplete\(\)\) \{.*?return 0;\s*\}\s*wd_tripped = 1;', wd_src, re.S), 'wd_check does not trip when the firmware install is incomplete'
assert wd_src.count('wd_refused = 1;') == 1 and 'if (!wd_refused)' in wd_src, 'watchdog refusal is logged once'
# mon_task: a restart lost in the full mailbox no longer replaces the command just read when refused
assert re.search(r'if \(mon_reboot_lost\) \{[^}]*?mon_reboot_lost = 0;\s*if \(mon_reboot_allowed\(\)\)\s*cmd = MON_CMD_REBOOT;\s*else\s*restart_reason_cancel\(\);\s*\}', mon_src, re.S), 'lost restart keeps the original command when refused, and gives the record back'
# dhcpv6 duidstr: truncation detected with diag_snprintf semantics (return <= size - 1)
assert re.search(r'cp \+= n;\s*/\*[^*]*\*/\s*if \(n >= ep - \(cp - n\) - 1\)\s*break;', d6_src, re.S), 'duidstr detects a full buffer'

# 3.6.15: group protocol LVG3 (PBKDF2-HMAC-SHA256 key with a per-group salt, made in the group thread),
# the corrections in group.c, group.js in ES5 (host test: tools/group_test.c, tools/wifi_ui_test.js)
g15 = source_of('init/group.c')
gh15 = source_of('include/group.h')
api15 = source_of('websrc/cgi/cgi_v2/cgi_api.c')
cfg15 = source_of('include/cfg_id.h')
assert re.search(r'#define CFG_SYS_GROUP_SALT\s+CFG_SYS_\(216,CFG_TYPE_STR\)', cfg15) and len(re.findall(r'CFG_SYS_\(216,', cfg15)) == 1, 'key 216 used once'
assert 'CFG_STR_ENTRY_( SYS_GROUP_SALT )' in source_of('cfg/cfg_data.c') and '\nSYS_GROUP_SALT=\n' in source_of('config/ap_router/outline/profile.txt'), 'SYS_GROUP_SALT in the three places, empty by default'
assert "{ 'L', 'V', 'G', '3' }" in g15 and "{ 'L', 'V', 'G', '2' }" in g15
for name, value in (('GROUP_KDF_ITER', 40000), ('GROUP_PASS_MIN', 12), ('GROUP_PASS_MAX', 63), ('GROUP_JOIN_S', 60), ('GROUP_ANN_HDR', 40), ('GROUP_SALT_LEN', 16)):
    assert re.search(r'#define %s\s+%d\b' % (name, value), gh15), name
assert '"lvwr-group-v3"' in g15 and '"lvwr-group-v3 gid"' in g15 and 'GROUP_ANN_PLAIN + 16)' in gh15 and '(GROUP_ANN_HDR + GROUP_ANN_PLAIN + 16)' in gh15
assert 'pbkdf2_hmac_sha256(' in c_function(g15, 'void group_key_derive_n(') and 'hmac_sha256(' in c_function(g15, 'void group_gid(') and '#include "sha2.h"' in g15
# the derivation runs in the group thread only, one place, with its time in the log; the CGI makes no key
assert len(re.findall(r'\bgroup_key_derive\(', g15)) == 2 and 'group_key_derive(g_pass, salt, key);' in c_function(g15, 'static void grp_derive_timed('), 'group_key_derive: its definition and grp_derive_timed'
assert 'group: key derived in %u ms (%u iterations)' in c_function(g15, 'static void grp_derive_timed(') and 'group_key_derive' not in api15
apply15 = c_function(api15, 'void CGI_group_apply(http_req *req)')
assert 'group_pass_ok(key)' in apply15 and 'KEY must be the group passphrase, 12-63 printable ASCII characters' in apply15 and '8-63' not in apply15 and 'CFG_get_strn(CFG_SYS_GROUP_SALT' in apply15
assert apply15.index('CFG_SYS_ADMPASS') < apply15.index('group_set_pass(key)') and apply15.index('cfg_commit_save()') < apply15.index('group_set_pass(key)'), 'the passphrase is handed over after the check and the save'
assert 'static const int ids[3] = { CFG_SYS_GROUP_KEY, CFG_SYS_GROUP_SALT, CFG_SYS_GROUP_SET };' in apply15 and 'i < 3' in apply15
# the passphrase waits in RAM only for the derivation or the search, and is wiped in every exit
assert 'wipe(g_pass, sizeof g_pass);' in c_function(g15, 'static void grp_pass_end(void)') and 'wipe(g_pend, sizeof g_pend);' in c_function(g15, 'static int grp_pass_take(void)')
assert c_function(g15, 'void group_set_pass(const char *pass)').count('wipe(g_pend, sizeof g_pend);') == 2 and 'g_wake = 1;' in c_function(g15, 'void group_set_pass(const char *pass)')
tick15 = c_function(g15, 'static int grp_pass_tick(long now)')
assert tick15.count('grp_pass_end();') == 3 and 'now + GROUP_JOIN_S' in tick15, 'controller done, role off, role changed under a search'
search15 = c_function(g15, 'static int grp_search_step(long now)')
assert search15.count('grp_pass_end();') == 2 and search15.count('wipe(key, sizeof key);') == 1, 'timeout and found'
assert c_function(g15, 'static int grp_controller_key(void)').count('wipe(key, sizeof key);') == 3 and 'wipe(kh, sizeof kh);' in c_function(g15, 'static void grp_key_store(')
thr15 = c_function(g15, 'static void group_thread(cyg_addrword_t arg)')
assert thr15.index('if (was != g_role)') < thr15.index('grp_pass_end();') < thr15.index('grp_pass_tick(now)'), 'another role: the passphrase goes before a new one is taken'
assert 'group_set_pass(key)' in apply15 and 'if (g_pend_on && !g_wake)' in c_function(g15, 'static int grp_pass_take(void)'), 'a passphrase is taken after the role it belongs to was read'
# the same passphrase again keeps salt and key; a member searches, one group at a time, only the table's groups
ctl15 = c_function(g15, 'static int grp_controller_key(void)')
assert ctl15.index('grp_derive_timed(g_salt, key);') < ctl15.index('memcmp(key, g_key, 32)') < ctl15.index('x_getrandom(salt, sizeof salt)') < ctl15.index('grp_key_store(key, salt, 0);')
assert 'grp_key_store(key, g_join[i].salt, 1);' in search15 and 'g_join[i].done = 1;' in search15
assert 'strlen(k) == 64' in c_function(g15, 'static void grp_load_cfg(void)') and 'strlen(s) == 32' in c_function(g15, 'static void grp_load_cfg(void)'), 'a key is valid with its salt'
# announcements: LVG2 reported (every 10 minutes, and in the state), other groups cost no derivation
heard15 = c_function(g15, 'static void grp_heard(')
assert heard15.index('group_is_v2_announce(in, n)') < heard15.index('group_announce_head(') < heard15.index('group_join_offer(') < heard15.index('memcmp(salt, g_salt, GROUP_SALT_LEN) || memcmp(gid, g_gid, 8)') < heard15.index('group_announce_open(')
assert 'group_key_derive' not in heard15 and 'group_peer_heard(' in heard15 and 'a.uptime' not in heard15
old15 = c_function(g15, 'static void grp_old_protocol(long now)')
assert 'now - g_v2_logged >= 600' in old15 and 'group: LVG2 announcement heard: a device with the old group protocol is on the LAN' in old15
state15 = c_function(g15, 'int group_state_json(char *buf, int size)')
assert '\\"join\\":\\"%s\\",\\"heard\\":%d,\\"old_protocol\\":%s,\\"other_group\\":%s' in state15
# corrections in group.c: no "%.*s", truncation checks for the firmware's snprintf, the JSON, the settings lock
assert '%.*' not in g15 and 'memcpy(base, name, hash - name);' in c_function(g15, 'static void grp_value(')
assert 'k >= b->size - b->len - 1' in c_function(g15, 'static int grp_build_cb(') and 'k >= size - 1' in c_function(g15, 'int group_build(')
assert 'k >= j->size - j->n - 1' in c_function(g15, 'static void grp_jstep(') and '#define ADD(' not in g15 and 'if (j->bad) {' in state15 and '{\\"error\\":\\"state too large\\"}' in state15
assert int(re.search(r'#define GROUP_JSON_MAX\s+(\d+)', gh15).group(1)) >= 6144
cgs15 = c_function(api15, 'void CGI_group_state(http_req *req)')
assert 'malloc(GROUP_JSON_MAX)' in cgs15 and 'group_state_json(buf, GROUP_JSON_MAX)' in cgs15 and '4608' not in cgs15, 'heap buffer, sized for 8 devices'
ref15 = c_function(g15, 'static int grp_refresh2(char *buf, int save)')
assert ref15.count('group_cfg_lock();') == 1 and ref15.count('group_cfg_unlock();') == 4
assert ref15.index('group_cfg_lock();') < ref15.index('n = grp_package(buf);') < ref15.index('group_hash(buf, n, h);') < ref15.index('CFG_set_str(CFG_SYS_GROUP_GEN, v);') < ref15.rindex('group_cfg_unlock();'), 'the package is made under the settings lock'
# the log lines of the group are not hidden as noise by the page
noise15 = re.compile(re.search(r'var logNoise = /(.*)/;', parts['maint.js']).group(1))
logs15 = re.findall(r'diag_printf\("(group: [^"]*)"', g15)
assert len(logs15) > 20 and not [m for m in logs15 if noise15.search(m)], 'logNoise does not match the group log lines'
# page: group.js in ES5, 12-63 characters, texts; the other pages keep 8-63 for the Wi-Fi passwords
gjs15 = (web / 'group.js').read_text(encoding='utf-8')
assert not re.search(r'\basync\b|\bawait\b|=>|`|\blet\b|\bconst\b|globalThis', gjs15), 'group.js is ES5'
assert r'var KEY_OK = /^[\x20-\x7e]{12,63}$/;' in gjs15 and 'Passphrase: 12–63 printable ASCII characters.' in gjs15 and 'ui.asciiKey' not in gjs15
assert r'function asciiKey(v) { return /^[\x20-\x7e]{8,63}$/.test(v); }' in parts['index.js'], 'asciiKey (Wi-Fi passwords) untouched'
assert '12–63 printable characters; Generate makes 20' in parts['index.html'] and 'firmware 3.6.15 or later' in parts['index.html'] and '3.6.7 or later' not in parts['index.html']
llms15 = (web / 'llms.txt').read_text(encoding='utf-8')
assert '12-63 printable ASCII' in llms15 and 'LVG3' in llms15 and 'old_protocol' in llms15 and 'firmware 3.6.15 or later' in llms15 and '8-63 printable ASCII; empty or absent keeps the saved one' not in llms15
print('PASS: 3.6.15 group LVG3: key 216, PBKDF2 constants, derivation only in the group thread with its time logged, passphrase wiped in every exit, same passphrase keeps salt and key, LVG2 reported, other groups cost no derivation, group.c corrections (no %.*s, truncation, JSON buffer and error, package under the settings lock), 12-63 passphrase in CGI and page, group.js in ES5')

# 3.6.15, review fixes: diag, httpd, restarts
diag_fx = (router.parent.parent / 'packages/infra/v3_0/src/diag.cxx').read_bytes().decode('latin1').replace('\r\n', '\n')
chk_fx = diag_fx[diag_fx.index('static cyg_bool diag_check_string('):]
chk_fx = chk_fx[:chk_fx.index('\n}\n') + 3]
assert 'int maxlen' in chk_fx and '(maxlen < 0 || s-str < maxlen)' in chk_fx, 'diag: the string check reads at most the precision'
vp_fx = diag_fx[diag_fx.index('_vprintf(void (*putc)'):diag_fx.index('struct _sputc_info')]
assert vp_fx.index('diag_check_string(fmt, -1)') < vp_fx.index('if (fmt == NULL)\n        return 0;') < vp_fx.index('while ((c = *fmt++)'), 'diag: a NULL format returns 0 on every path (the console refuses it first)'
assert '#define LEASE_SECS  3600\n' in source_of('dhcpd/src/dhcps_net.c'), 'dhcps: NAT leases last 1 h'
for memdump_f in ('ap/ap_cfg.c', 'common/cmm_info.c', 'common/cmm_cfg.c', 'include/rtmp.h'):
    assert 'memdump' not in (router.parent.parent / 'ra305x_drivers/Jedi_7628/embedded' / memdump_f).read_bytes().decode('latin1').lower(), 'driver: no memory dump command'
mon_fx = source_of('init/mon_task.c')
assert 'if (mon_reboot_allowed())\n\t\t\t\tcmd = MON_CMD_REBOOT;\n\t\t\telse\n\t\t\t\trestart_reason_cancel();' in mon_fx, 'mon: a refused lost restart gives the record back'
final_fx = mon_fx[mon_fx.index('if (cmd & MON_CMD_REBOOT)\n'):]
final_fx = final_fx[:final_fx.index('sys_reboot();')]
assert final_fx.count('mon_reboot_allowed()') == 2 and final_fx.index('CFG_save_before_reboot();') < final_fx.rindex('mon_reboot_allowed()') < final_fx.index('0xb0000034'), 'mon: the restart is checked again after the config save and the delay, before the reset registers'
assert final_fx.count('mon_reboot_refused(cmd);') == 2, 'mon: both late refusals start the modules again'
assert 'sched_reboot_refused();' in c_function(mon_fx, 'static int mon_reboot_allowed(void)'), 'mon: an incomplete install lets a scheduled restart be sent again'
sched_fx = source_of('init/sched.c')
assert 'int tries = 0, last_min = -1;' in sched_fx and 'reboot_sent' not in re.sub(r'sched_reboot_sent', '', sched_fx) and 'sched_reboot_mark_sent();' in sched_fx, 'sched: the sent flag is shared with mon (cleared on refusal)'
rb_fx = source_of('cli/ramboot.c')
wdt_fx = rb_fx[rb_fx.index('"watchdog-test"'):]
wdt_fx = wdt_fx[:wdt_fx.index('Watchdog_network_test();')]
assert 'if (rb_flashing)' in wdt_fx and 'if (rb_fw_incomplete)' in wdt_fx and wdt_fx.count('return -1;') == 2, 'ramboot: watchdog-test refused while writing or with an incomplete install'
launch_fx = c_function(rb_fx, 'static int rb_launch(')
assert 'WARNING: flash install incomplete: do not restart the RAM image before installing again' in launch_fx and 'if (rb_fw_incomplete)' in launch_fx and launch_fx.index('if (rb_fw_incomplete)') < launch_fx.index('HAL_DISABLE_INTERRUPTS(irq);'), 'ramboot: Test in RAM with an incomplete install only warns (it is the recovery path)'
httpd_fx = source_of('httpd/src/httpd.c')
assert 'static char *get_mime_type(' not in httpd_fx and 'static int is_json_page(' not in httpd_fx and 'static void mime_fix(' not in httpd_fx and '#include <http_mime.h>' in httpd_fx, 'httpd: the Content-Type code lives in http_mime.h'
print('PASS: 3.6.15 review fixes: diag precision and NULL format, mime header test, restarts rechecked, scheduled restart sent again after a refusal, watchdog-test guarded')
# 3.6.15 (group review): flood during the search, unauthenticated TCP, replay, rollback, passphrase, key in RAM, join result, nonce
g16 = source_of('init/group.c')
gh16 = source_of('include/group.h')
api16 = source_of('websrc/cgi/cgi_v2/cgi_api.c')
js16 = (web / 'group.js').read_text(encoding='utf-8')
# the search tries the pair heard most often; a full table makes room by dropping the oldest pair already tried
assert 'i = group_join_next(g_join, g_join_n);' in c_function(g16, 'static int grp_search_step(long now)') and 'unsigned char heard;' in gh16
assert 'int group_join_next(' in gh16 and 'int group_join_next(const struct group_join *t, int n)' in g16
# the controller serves only an address that announced in the last 35 s, once in 2 s, and waits 1.5 s for the request
serve16 = c_function(g16, 'static void grp_serve(int ls, char *buf)')
allowed16 = c_function(g16, 'static int grp_serve_allowed(unsigned long ip)')
assert 'group_serve_ok(now, seen, GROUP_PEER_AGE_S, last, GROUP_SERVE_GAP_S)' in allowed16 and '#define GROUP_SERVE_GAP_S\t2' in g16
assert serve16.index('grp_serve_allowed(from.sin_addr.s_addr)') < serve16.index('grp_read_all(') and 'cyg_current_time() + 150)' in serve16, 'refused before anything is read'
# a failed save: the old values back and no change left pending (as grp_pull), in both exits
apply16 = c_function(api16, 'void CGI_group_apply(http_req *req)')
assert re.search(r'if \(cfg_commit_save\(\)\) \{\s*/\*[^*]*\*/\s*group_undo_run\(undo, nundo\);\s*CFG_commit\(CFG_NO_EVENT\);', apply16), 'save failed: undo, then CFG_commit'
assert re.search(r'fail:\s*group_undo_run\(undo, nundo\);\s*CFG_commit\(CFG_NO_EVENT\);', apply16), 'fail: undo, then CFG_commit'
# the passphrase is cleared from the request body after it was handed over; only its own span
assert apply16.index('group_set_pass(key);') < apply16.index('group_query_wipe(req, key);')
wipe16 = c_function(api16, 'static void group_query_wipe(http_req *req, char *val)')
assert 'req->method != METHOD_POST' in wipe16 and 'req->query != base' in wipe16 and 'val < base || val >= end' in wipe16 and 'ADMPASS' not in wipe16
# the group state: an error answer is shown
assert 'if (d.error) throw new Error(d.error);' in js16 and "'Could not read the group state' + (e && e.message ? ': ' + e.message : '.')" in js16
# a key that is not valid leaves nothing in RAM; the old key without a salt is dropped by a save that happens anyway
load16 = c_function(g16, 'static void grp_load_cfg(void)')
assert load16.count('wipe(g_key, sizeof g_key);') == 1 and 'wipe(g_gid, sizeof g_gid);' in load16 and 'wipe(g_salt, sizeof g_salt);' in load16
save16 = c_function(g16, 'static int grp_save(void)')
assert save16.index('CFG_set_str(CFG_SYS_GROUP_KEY, "");') < save16.index('CFG_commit(CFG_NO_EVENT)') and 'if (k[0] && !sl[0])' in save16
# the search result goes after a pull that worked and after 5 minutes
assert '#define GROUP_JOIN_RES_S\t300' in g16 and 'group_join_res_stale(now, g_join_res_at, GROUP_JOIN_RES_S)' in c_function(g16, 'static void group_thread(cyg_addrword_t arg)')
pull16 = c_function(g16, 'static void grp_pull(struct grp_peer *ctl, char *buf)')
assert re.search(r'g_err = 0;\s*if \(g_join_res == GRP_J_NOMATCH \|\| g_join_res == GRP_J_NOGROUP\)\s*g_join_res = GRP_J_NONE;', pull16)
# the nonces: the pool takes later input (time of the first request, arrival of the first packets); nothing is written to flash
thr16 = c_function(g16, 'static void group_thread(cyg_addrword_t arg)')
ent16 = c_function(g16, 'static void grp_entropy_time(void)')
assert 'crypto_entropy_add(&t, sizeof t);' in ent16 and 'cyg_current_time()' in ent16 and 'CFG_' not in ent16
assert thr16.index('crypto_entropy_ready()') < thr16.index('grp_entropy_time();') < thr16.index('for (;;)') and thr16.count('grp_entropy_time();') == 3
pool16 = c_function(source_of('crypto/sys_ecos.c'), 'void crypto_entropy_add(const void *d, size_t n)')
assert 'if (pool_ready) {' in pool16 and pool16.index('blake2s_update(&x, pool_key, 32);') < pool16.index('blake2s_final(&x, pool_key);') < pool16.index('blake2s_update(&pool')
# routes: the rollback deletes the new entries from the last (CFG_del moves the later ones down)
rb16 = routes_fn[routes_fn.index('if (rc) {'):routes_fn.index('free(olds);')]
assert 'for (i = RT_ROUTES_MAX - 1; i >= 0; i--)' in rb16 and 'for (i = 0; i < RT_ROUTES_MAX; i++)' not in rb16, 'routes rollback: descending'
print('PASS: 3.6.15 group review (flood during the search, TCP only for announced addresses and once in 2 s, replay, undo after a failed save, passphrase cleared from the request, error shown, key wiped, join result, nonce pool, routes rollback)')

# ---- 3.6.17 phase 2 firmware fixes (uplink monitor, client left, one save per change, boot wait, dnsmasq, wlan_apply lock, fw rule print, secrets, strict IPv4) ----
# 1. uplink monitor every second: the beacon timeout is tested at that rate, the null frame keep-alive stays at 2 s
drv_ap = repo / 'ra305x_drivers/Jedi_7628/embedded/ap'
mlme_src = (drv_ap / 'ap_mlme.c').read_bytes().decode('latin1').replace('\r\n', '\n')
assert re.search(r'\n\tApCliIfMonitor\(pAd\);\n', mlme_src) and not re.search(r'OneSecPeriodicRound % 2 == 0\)\n\t\tApCliIfMonitor', mlme_src), 'ApCliIfMonitor runs every second'
apcli_src = (drv_ap / 'ap_apcli.c').read_bytes().decode('latin1').replace('\r\n', '\n')
monitor = c_function(apcli_src, 'VOID ApCliIfMonitor(RTMP_ADAPTER *pAd)')
assert '((pAd->Mlme.OneSecPeriodicRound % 2) == 0)' in monitor.split('ApCliRTMPSendNullFrame')[0][-300:], 'null frame every 2 s'
# silent main router: directed probes after 2 s, drop after 8 s, local AP restarted only when needed
assert 'apcli_link_lost(' in monitor and 'apcli_probe_due(' in monitor and 'ApCliEnqueueProbeRequest(' in monitor, 'probe before dropping the uplink'
assert 'apcli_ap_restart_needed(' in c_function(apcli_src, 'BOOLEAN ApCliAutoConnectExec('), 'reconnect restarts the AP only when needed'
assert 'APCLI_SYNC_IDLE, APCLI_MT2_PEER_PROBE_RSP' in (drv_ap / 'apcli_sync.c').read_bytes().decode('latin1'), 'probe response handled while connected'
sync_src = (drv_ap / 'apcli_sync.c').read_bytes().decode('latin1').replace('\r\n', '\n')
probe_rsp = sync_src[sync_src.rindex('static VOID ApCliPeerProbeRspConnectedAction(\n\tIN'):]
probe_rsp = probe_rsp[:probe_rsp.index('\n}\n')]
assert re.search(r'if \(MAC_ADDR_EQUAL\(pFrame->Hdr\.Addr1, pApCliEntry->wdev\.if_addr\)\s*&& MAC_ADDR_EQUAL\(pFrame->Hdr\.Addr2, pAd->MacTab\.Content\[pApCliEntry->MacTabWCID\]\.Addr\)\)\s*pApCliEntry->ApCliRcvBeaconTime = ', probe_rsp), 'only a probe response from the main router to us counts as life'
assert re.search(r'&& !ApScanRunning\(pAd\)\)\s*ApCliEnqueueProbeRequest\(', monitor), 'no probe while a scan is off channel'
link = apcli_src[apcli_src.index('/* uplink link decisions'):apcli_src.index('/* end of uplink link decisions */')]
with tempfile.TemporaryDirectory(prefix='tomada-apcli-link-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_text((repo / 'tools/apcli_link_test.c').read_text().replace('/* IMPLEMENTATION */', link))
    run('apcli_link', ['gcc', '-std=gnu99', '-Wall', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('apcli_link', [str(binary)], check=True)

# Uplink to the main router: auto connect, connection state, profile settings
drv = repo / 'ra305x_drivers/Jedi_7628/embedded'
def drv_source(rel):
    return (drv / rel).read_bytes().decode('latin1').replace('\r\n', '\n')

def apcli_host_test(name, code):
    with tempfile.TemporaryDirectory(prefix=f'tomada-{name}-') as temp:
        cfile = Path(temp) / 'test.c'
        binary = Path(temp) / 'test'
        cfile.write_bytes((repo / f'tools/{name}_test.c').read_text().replace('/* IMPLEMENTATION */', code).encode('latin1'))
        run(name, ['gcc', '-std=gnu99', '-Wall', '-Wno-pointer-sign', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
        run(name, [str(binary)], check=True)

up_apcli, up_cfg = drv_source('ap/ap_apcli.c'), drv_source('ap/ap_cfg.c')
up_ioctl, up_prof = drv_source('os/ecos/ap_ioctl.c'), drv_source('common/cmm_profile.c')
assert 'apcli_auto_watchdog(pAd);' in monitor, 'a lost uplink scan is recovered'
apcli_host_test('apcli_auto', '\n'.join([
    c_function(up_cfg, 'INT Set_ApCli_Bssid_Proc(\n'),
    cut_between(up_apcli, '/* The auto connect runs from the scan', 'BOOLEAN ApcliCompareAuthEncryp(\n\tIN', 'uplink auto connect'),
    c_function(up_apcli, 'BOOLEAN ApCliSetIfState(\n'),
    c_function(up_cfg, 'INT Set_ApCli_AutoConnect_Proc(\n'),
    cut_between(drv_source('common/scan.c'), '/* uplink scan probes', '/* end of uplink scan probes */', 'uplink scan probes')]))
apcli_host_test('apcli_state',
    cut_between(up_ioctl, '#ifdef APCLI_SUPPORT\n/* Data flows only', '/* Web UI: associated Wi-Fi clients', 'uplink state')
    + c_function(up_ioctl, 'int wifi_ui_get_uplink('))
# every security the two settings pages can save, as the CGI computes it, goes through the driver's reader
up_cgi = source_of('websrc/cgi/cgi_v2/cgi_api.c')
up_saves = {key: re.findall(rf'(?:SET|WIFI_CHANGE)\(CFG_WLN_{key},\s*(.*?)\);', up_cgi, re.S) for key in ('ApCliAuthMode', 'ApCliEncrypType')}
assert len(up_saves['ApCliAuthMode']) == len(up_saves['ApCliEncrypType']) == 2, 'uplink security is saved by setup_apply and wifi_apply'
up_table = ''
for n, (auth, cipher) in enumerate(zip(up_saves['ApCliAuthMode'], up_saves['ApCliEncrypType'])):
    for part, expr in (('auth', auth), ('cipher', cipher)):
        up_table += f'static const char *saved_{part}_{n}(const char *security, const char *upsec) {{ (void)security; (void)upsec; return {expr}; }}\n'
apcli_host_test('apcli_profile', c_function(up_prof, 'INT RTMPGetKeyParameter(\n')
    + 'static void parse_uplink(RTMP_ADAPTER *pAd, char *buffer)\n{\n'
    + 'static char tmpbuf[MAX_PARAM_BUFFER_SIZE];\nint i, j;\nchar *macptr;\nUCHAR macAddress[MAC_ADDR_LEN];\n'
    + 'APCLI_STRUCT *pApCliEntry;\nstruct wifi_dev *wdev;\n(void)j;\n'
    + cut_between(up_prof, '\t/* uplink profile settings', '\t/*ApCliDefaultKeyID*/', 'uplink profile') + '}\n' + up_table)
assert 'rt28xx_apcli_auth_pending(sc) > 0 ? 2' in c_function(source_of('websrc/cgi/cgi_v2/cgi_api.c'), 'static int wifi_ui_uplink_connected(void)\n'), 'a wrong password reads as authenticating'

# who closed: only the two "frame received from the client" points of the driver mark the event
jedi = repo / 'ra305x_drivers/Jedi_7628/embedded'
rtmp_def = (jedi / 'include/rtmp_def.h').read_text(encoding='latin-1')
by_client = re.search(r'#define LVWR_EVENT_BY_CLIENT\s+(0x[0-9A-Fa-f]+)', rtmp_def).group(1)
assert re.search(rf'#define CW_BY_CLIENT\s+{by_client}u\b', source_of('init/client_watch.c')), 'same marker in the driver and in client_watch'
marked, unmarked = [], []
for rel in ('ap/ap_auth.c', 'ap/ap_assoc.c', 'common/cmm_wpa.c'):
    for flag, mark, who in re.findall(r'RTMPSendWirelessEvent\(pAd, IW_(DEAUTH|DISASSOC)_EVENT_FLAG( \| LVWR_EVENT_BY_CLIENT)?, ([\w>-]+),', (jedi / rel).read_text(encoding='latin-1')):
        (marked if mark else unmarked).append((rel, flag, who))
assert marked == [('ap/ap_auth.c', 'DEAUTH', 'Addr2'), ('ap/ap_assoc.c', 'DISASSOC', 'Addr2')], marked
assert unmarked == [('ap/ap_auth.c', 'DEAUTH', 'pInfo->Addr'), ('ap/ap_assoc.c', 'DISASSOC', 'pStaAddr'), ('common/cmm_wpa.c', 'DEAUTH', 'pEntry->Addr')], unmarked
print('PASS: client events tell who closed the connection')

# 2. "Client left" also for a client that was removed and joined again between two rounds (driver flush after an uplink drop)
health_src = source_of('init/health.c')
hc = c_function(health_src, 'static void health_clients(void *dev)')
# the periodic round only counts the clients for the LED: client events come from the driver events (client_watch)
assert 'led_clients = ' in hc and not re.search(r'health_event|health_client_|prev|emit', hc), 'health_clients writes no client event'
assert 'health_client_event' not in health_src and 'health_client_rejoined' not in health_src and 'client_watch_alive' not in health_src
brief = c_function(health_src, 'static void health_client_brief(')
assert 'health_event_amend(ev_tab, ev_count, ev_next, "Client joined: ", key, text)' in brief and brief.index('cyg_scheduler_lock();') < brief.index('health_event_amend(') < brief.index('cyg_scheduler_unlock();') and 'Client seen briefly: ' in brief, 'the joined event is rewritten under the scheduler lock'
with tempfile.TemporaryDirectory(prefix='tomada-health-brief-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    ev_text_max = re.search(r'#define HEALTH_EVENT_TEXT_MAX	(\d+)', source_of('include/health.h')).group(1)
    ev_def = health_src[health_src.index('#define EV_MAX'):health_src.index('static int ev_next, ev_count;') + len('static int ev_next, ev_count;')]
    started = health_src[health_src.index('static int ev_started;'):health_src.index('/* i-th event from the newest')] + c_function(health_src, 'static void health_clock(void)')
    cfile.write_text((repo / 'tools/health_brief_test.c').read_text().replace('/* IMPLEMENTATION */', ev_def + chr(10) + c_function(health_src, 'static int health_event_amend(')).replace('/* STARTED */', started).replace('/* BRIEF */', c_function(health_src, 'static void health_client_brief(')))
    run('health_brief', ['gcc', '-std=gnu99', '-Wall', f'-DHEALTH_EVENT_TEXT_MAX={ev_text_max}', str(cfile), '-o', str(binary)], check=True)
    run('health_brief', [str(binary)], check=True)
with tempfile.TemporaryDirectory(prefix='tomada-cpuload-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cpu_src = source_of('cli/cmd_cpuload.c')
    la = cpu_src[cpu_src.index('#define LA_SHIFT'):cpu_src.index('static cyg_alarm cpuload_alarm_obj;')]
    cfile.write_text((repo / 'tools/cpuload_test.c').read_text().replace('/* IMPLEMENTATION */', la + c_function(cpu_src, 'static unsigned long cpuload_avg(')))
    run('cpuload', ['gcc', '-std=gnu99', '-Wall', str(cfile), '-o', str(binary)], check=True)
    run('cpuload', [str(binary)], check=True)
assert 'avg[i] = cpuload_avg(avg[i], x, avg_n, e[i]);' in c_function(source_of('cli/cmd_cpuload.c'), 'static void cpuload_tick('), 'the averages go through cpuload_avg'
# behaviour of health_wrong_psk and health_clients with stubbed kernel and driver calls (B2, B3, B10)
with tempfile.TemporaryDirectory(prefix='tomada-health-flow-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    impl = '\n'.join([
        c_function(health_src, 'static void health_client_brief('),
        c_function(health_src, 'static void health_clients(void *dev)'),
        health_src[health_src.index('#define WPSK_QUIET_S'):health_src.index('static void health_resources(void)')],
    ])
    cfile.write_text((repo / 'tools/health_flow_test.c').read_text().replace('/* EVENTS */', ev_def + chr(10) + c_function(health_src, 'static int health_event_amend(')).replace('/* IMPLEMENTATION */', impl))
    run('health_flow', ['gcc', '-std=gnu99', '-Wall', f'-DHEALTH_EVENT_TEXT_MAX={ev_text_max}', str(cfile), '-o', str(binary)], check=True)
    run('health_flow', [str(binary)], check=True)
# Event text buffer (B47: 72 characters cut "dBm)" off events with a 32-character name) and rate limit of "Wi-Fi handshake failed" events (B40)
ev_max = re.search(r'#define HEALTH_EVENT_TEXT_MAX	(\d+)', source_of('include/health.h'))
assert ev_max and int(ev_max.group(1)) >= 80 and re.search(r'#define EV_TEXT_MAX	HEALTH_EVENT_TEXT_MAX\b', health_src) and 'char text[EV_TEXT_MAX];' in health_src, 'event text buffer holds the longest client event'
# every buffer that copies the text of an event has the same size (the page sent 72 characters of it: B47)
assert 'char etext[HEALTH_EVENT_TEXT_MAX];' in source_of('websrc/cgi/cgi_v2/cgi_api.c') and '#include <health.h>' in source_of('websrc/cgi/cgi_v2/cgi_api.c'), 'CGI event buffer sized from HEALTH_EVENT_TEXT_MAX'
for rel in ('websrc/cgi/cgi_v2/cgi_api.c', 'init/health.c', 'httpd/src/httpd.c'):
    assert not re.search(r'char etext\[\d+\]|health_event_get\([^)]*,\s*\w+,\s*\d+\)', source_of(rel)), rel + ': event text buffer with a fixed size'
wpsk_quiet = re.search(r'#define WPSK_QUIET_S	(\d+)', health_src)
assert wpsk_quiet and int(wpsk_quiet.group(1)) == 300
with tempfile.TemporaryDirectory(prefix='tomada-health-event-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_text((repo / 'tools/health_event_test.c').read_text().replace('/* IMPLEMENTATION */', health_src[health_src.index('#define WPSK_QUIET_S'):health_src.index('/* failed Wi-Fi handshake reports queued')]))
    run('health_event', ['gcc', '-std=gnu99', '-Wall', f'-DEV_TEXT_MAX={ev_max.group(1)}', str(cfile), '-o', str(binary)], check=True)
    run('health_event', [str(binary)], check=True)
wp = c_function(health_src, 'static void health_wrong_psk(void)')
assert 'health_wpsk_allow(tab, WPSK_TAB, mac, uptime_s(), &more)' in wp and wp.index('health_wpsk_allow') < wp.index('health_event('), 'wrong password events go through the rate limit'
assert wp.count('health_event("Wi-Fi handshake failed from') == 3 and 'Wrong Wi-Fi' not in wp, 'the event does not claim a wrong password'
assert 'diag_printf("Wi-Fi handshake failed' in wp and 'tab, WPSK_TAB, mac,' in wp, 'held back reports still go to the serial console'
# held-back counts are flushed after the quiet period (B2) and a global cap bounds forged MACs (B3)
assert 'health_wpsk_flush(tab, WPSK_TAB, uptime_s(), mac, &more)' in wp and 'health_wpsk_global(&glob, uptime_s(), 1)' in wp, 'flush and global cap are used by health_wrong_psk'
assert wp.index('health_wpsk_global(&glob, uptime_s(), 0)') < wp.index('health_wpsk_allow') < wp.index('health_wpsk_global(&glob, uptime_s(), 1)') < wp.index('health_event(') < wp.index('health_wpsk_flush('), 'per-MAC limit, then global cap, then flush'
assert re.search(r'#define WPSK_GLOBAL_MAX	3\b', health_src) and re.search(r'#define WPSK_GLOBAL_S	300\b', health_src)
# Wi-Fi client events (B2, B3): hook ring, refusal limiter and list comparison (init/client_watch.c)
with tempfile.TemporaryDirectory(prefix='tomada-clientwatch-tests-') as temp:
    binary = Path(temp) / 'client_watch_test'
    run('client_watch', ['gcc', '-std=gnu99', '-Wall', '-DCLIENT_WATCH_HOST_TEST', f'-I{router}/include', '-o', str(binary), str(repo / 'tools/client_watch_test.c')], check=True)
    run('client_watch', [str(binary)], check=True)
cw_src = source_of('init/client_watch.c')
cw_hook = c_function(cw_src, 'static int cw_queue(')
assert not re.search(r'malloc|diag_printf|health_event|cyg_semaphore_wait|cyg_thread_delay|wifi_ui_get_clients|cyg_mutex', cw_hook), 'the driver hook only queues'
assert 'cyg_semaphore_post(&cw_sem)' in c_function(cw_src, 'void lvwr_client_event(') and 'CW_LOCK()' in cw_hook and 'CW_UNLOCK()' in cw_hook, 'ring under the scheduler lock, post after it'
assert 'char cw_stack[8192]' in cw_src and 'cyg_semaphore_timed_wait(&cw_sem, cyg_current_time() + cw_wait_ticks(cw_uptime()))' in cw_src, '8 KB stack; the wait ends at the next reconciliation'
rtmp_def = (repo / 'ra305x_drivers/Jedi_7628/embedded/include/rtmp_def.h').read_bytes().decode('latin1')
assert re.search(r'#define WIFI_UI_CLIENT_EVENTS\s+1', rtmp_def) and 'lvwr_client_event((unsigned int)(__Event_flag)' in rtmp_def, 'RTMPSendWirelessEvent hook in rtmp_def.h'
assert rtmp_def.count('LVWR_CLIENT_EVENT(__Event_flag, __pAddr,') == 4 and 'RtmpOsSendWirelessEvent(__pAd, (__Event_flag) & ~LVWR_EVENT_BY_CLIENT,' in rtmp_def, 'the hook runs with and without SYSTEM_LOG_SUPPORT; the driver call stays, without the marker'
assert 'client_watch.o' in source_of('init/Makefile') and 'client_watch_start();' in source_of('init/main.c'), 'client_watch is built and started'
assert 'void health_client_seen_briefly(' in health_src and 'void *health_wifi_dev(void)' in health_src, 'client_watch uses the seen-briefly rewrite and the Wi-Fi device of health.c'
# events only from the driver; the list is read only to settle a join and to reconcile silently every 5 minutes
assert re.search(r'#define CW_RECON_S\t300\b', cw_src) and re.search(r'#define CW_SETTLE_S\t\d+', cw_src) and 'Client events reconciled: %d' in cw_src, 'five minute silent reconciliation'
assert 'client_watch_alive' not in cw_src and 'client_watch_alive' not in source_of('include/client_events.h')

# dhcps_net.c: LIB_etherpacket_send returns true on success, so the failure message is for !rc (B46)
dhcps_src = source_of('dhcpd/src/dhcps_net.c')
assert re.search(r'int rc = LIB_etherpacket_send\(.*?;\s*if \(!rc\)\s*diag_printf\("dhcps %s: send of type', dhcps_src, re.S), 'dhcps send failure reported when rc is 0'
# behaviour: the cut-out send block prints the message for a failed send and only then
send_block = re.search(r'\n(\t\{\n\t\tint rc = LIB_etherpacket_send.*?\n\t\})\n', dhcps_src, re.S)
assert send_block, 'dhcps send block not found'
with tempfile.TemporaryDirectory(prefix='tomada-dhcps-send-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    # the address words are 32 bits on the target: the same on the host
    dns_block = cut_between(dhcps_src, '\t\t/* upstream DNS as of now', '\t}\n\tif (type != DHCPNAK && req->ciaddr)', 'dhcps DNS option').replace('unsigned long', 'unsigned int')
    dns2 = c_function(source_of('init/net_extra.c'), 'unsigned long net_extra_dns2(void)').replace('unsigned long', 'unsigned int')
    cfile.write_text((repo / 'tools/dhcps_send_test.c').read_text().replace('/* IMPLEMENTATION */', send_block.group(1))
                     .replace('/* DNS_BLOCK */', dns_block).replace('/* DNS2 */', dns2)
                     .replace('/* ADD_OPTION */', c_function(source_of('dhcpd/src/common_subr.c'), 'int dhcpd_add_option(')))
    assert 'dnsg[1] != old_second' in source_of('init/dns_config.c'), 'isolation rules follow the second DNS server too'
    run('dhcps_send', ['gcc', '-std=gnu99', '-Wall', str(cfile), '-o', str(binary)], check=True)
    run('dhcps_send', [str(binary)], check=True)
print('PASS: event text size, failed handshake rate limit, dhcps send failure test')

# DHCP servers: message type bounds, lease host name, address taken after expiry (tools/dhcpd_msg_test.c, dhcps_assign_test.c)
dhcpd_c = source_of('dhcpd/src/dhcpd.c')
leases_c = source_of('dhcpd/src/leases.c')
dynamic_c = source_of('dhcpd/src/dynamic_leases.c')
dhcps_c = source_of('dhcpd/src/dhcps_net.c')
dhcpd_parts = [
    re.search(r'^struct dhcpd\n\{.*?\n\};\n', source_of('dhcpd/include/dhcpd.h'), re.S | re.M).group(0),
    'struct dhcpInfo { int rcv_ifp; struct dhcpd payload; };\n',
    c_function(source_of('dhcpd/src/common_subr.c'), 'unsigned char *dhcpd_pickup_opt('),
    c_function(leases_c, 'void DHCPD_FlushLeaseEntry('),
    c_function(leases_c, 'struct dhcpOfferedAddr *DHCPD_AddLease('),
    c_function(leases_c, 'int DHCPD_dumplease('),
    # its int * list holds pointers: typed as such for a 64-bit host
    c_function((repo / 'ra305x_ap_adv/ra305x_router/lib/lib_util.c').read_bytes().decode('latin1').replace('\r\n', '\n'),
               'int str2arglist(char *buf, int *list, char c, int max)\n{').replace('int *list', 'char **list'),
    re.search(r'^struct saved_leases \{[^\n]*\n', dynamic_c, re.M).group(0),
    c_function(dynamic_c, 'static void dleases2cfg('),
    c_function(dynamic_c, 'void DHCPD_WriteDynLeases('),
    c_function(dynamic_c, 'void DHCPD_LoadDynLeases('),
    re.search(r'^static void \(\*dhcpd_message_handler_table\[.*?\n\};[ \t]*\n', dhcpd_c, re.S | re.M).group(0),
    c_function(dhcpd_c, 'static int dhcpd_message_type('),
    c_function(dhcpd_c, 'static void dhcpd_dispatch('),
]
# constants and types as compiled; the driver's interface pointers are opaque on the host
wifi_acl_h = source_of('include/wifi_acl.h')
dhcps_types = '\n'.join([
    re.search(r'^#define NETS\b.*?^#define POOL_LAST[^\n]*\n', dhcps_c, re.S | re.M).group(0),
    re.search(r'^#define DEV_MAX\b[^\n]*\n', wifi_acl_h, re.M).group(0),
    re.search(r'^struct dev_fix \{.*?\n\};\n', wifi_acl_h, re.S | re.M).group(0),
    re.search(r'^struct lease \{.*?\nstruct net \{.*?\n\};\n', dhcps_c, re.S | re.M).group(0)
        .replace('\tstruct ifnet *ifp;\n', '\tvoid *ifp;\n').replace('\tstruct ifnet *ifp2;\n', '\tvoid *ifp2;\n'),
    re.search(r'^struct res_tab \{[^\n]*\n', dhcps_c, re.M).group(0),
])
dhcps_assign_parts = [c_function(dhcps_c, s) for s in (
    'static int host_addr(', 'static void pool_range(', 'static int in_pool(', 'static struct lease *by_mac(',
    'static int ip_taken(', 'static int is_free(', 'static unsigned int mac_hash(', 'static struct lease *assign(')]
dhcps_handle_parts = dhcps_assign_parts + [c_function(dhcps_c, s) for s in ('static void quarantine(', 'static void handle(')]
for group, source in (
        ('dhcps_dns', (repo / 'tools/dhcps_dns_test.c').read_text()
            .replace('/* IMPLEMENTATION */', c_function(dhcps_c, 'void DHCPS_net_set_dns('))),
        ('dhcpd_msg', (repo / 'tools/dhcpd_msg_test.c').read_text()
            .replace('/* IMPLEMENTATION */', '\n'.join(dhcpd_parts))
            .replace('/* SEND_ACK */', c_function(dhcpd_c, 'int send_ack(struct dhcpInfo *oldpacketinfo, struct in_addr yiaddr)\n{'))),
        ('dhcps_assign', (repo / 'tools/dhcps_assign_test.c').read_text()
            .replace('/* IMPLEMENTATION_TYPES */', dhcps_types)
            .replace('/* IMPLEMENTATION */', '\n'.join(dhcps_assign_parts)))):
    with tempfile.TemporaryDirectory(prefix='tomada-' + group + '-') as temp:
        cfile = Path(temp) / 'test.c'
        binary = Path(temp) / 'test'
        cfile.write_text(source)
        run(group, ['gcc', '-std=gnu99', '-Wall', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                    '-I', str(router / 'dhcpd/include'), str(cfile), '-o', str(binary)], check=True)
        run(group, [str(binary)], check=True)

# MAT tables of the repeater uplink: aged entries of every bucket freed when full (tools/mat_table_test.c)
mat_dir = 'ra305x_drivers/Jedi_7628/embedded/'
mat_h, mat_c, mat4_c, mat6_c = [(repo / (mat_dir + rel)).read_bytes().decode('latin1').replace('\r\n', '\n') for rel in
                              ('include/mat.h', 'common/cmm_mat.c', 'common/cmm_mat_iparp.c', 'common/cmm_mat_ipv6.c')]
mat_constants = '\n'.join(re.search(rf'^#define {name}\b(?:[^\n]*\\\n)*[^\n]*$', mat_h, re.M).group(0) for name in (
    'MAT_ETHER_HDR_LEN', 'isMcastEtherAddr', 'isZeroEtherAddr', 'IS_UCAST_MAC', 'IS_GOOD_IP', 'IS_MULTICAST_IP', 'IS_MULTICAST_IPV6_ADDR', 'MAT_ENTRY_COPY',
    'MAT_MAX_HASH_ENTRY_SUPPORT', 'MAT_IP_ENTRY_AGEOUT_TIME', 'MAT_IP_ADDR_HASH', 'MAT_IP_ADDR_HASH_INDEX',
    'MAT_IPV6_ADDR_HASH', 'MAT_IPV6_ADDR_HASH_INDEX', 'MAT_MAX_NODE_NUM'))
mat_types = '\n'.join(re.search(rf'^typedef struct _{name}\n\{{.*?\n\}}[^\n]*\n', text, re.S | re.M).group(0)
                      for text, name in ((mat4_c, 'IPMacMappingEntry'), (mat4_c, 'IPMacMappingTable'),
                                         (mat6_c, 'IPv6MacMappingEntry'), (mat6_c, 'IPv6MacMappingTable')))
mat_parts = [c_function(mat_c, 'NDIS_STATUS MATDBEntryFree('),
             cut_between(mat_c, '#ifndef KMALLOC_BATCH\n/* Makes room', 'PUCHAR MATDBEntryAlloc(', 'MAT room in a full table'),
             c_function(mat_c, 'PUCHAR MATDBEntryAlloc(IN'),
             c_function(mat4_c, 'VOID IPMacEntryRemove('), c_function(mat6_c, 'VOID IPv6MacEntryRemove('),
             c_function(mat4_c, 'VOID *IPMacTableSweep('), c_function(mat6_c, 'VOID *IPv6MacTableSweep('),
             re.search(r'^#define NEED_UPDATE_IPMAC_TB[^\n]*\n', mat4_c, re.M).group(0),
             cut_between(mat4_c, 'static inline NDIS_STATUS getDstIPFromIpPkt(', 'static inline NDIS_STATUS getSrcIPFromIpPkt(', 'MAT destination address'),
             c_function(mat4_c, 'static PUCHAR IPMacTableLookUp('), c_function(mat6_c, 'static PUCHAR IPv6MacTableLookUp('),
             c_function(mat4_c, 'static PUCHAR MATProto_ARP_Rx(\n'), c_function(mat4_c, 'static BOOLEAN isDHCPNewLeaseReply('),
             c_function(mat4_c, 'static PUCHAR MATProto_IP_Rx(\n'), c_function(mat6_c, 'static PUCHAR MATProto_IPv6_Rx(\n'),
             c_function(mat4_c, 'static UCHAR  DHCP_MAGIC'),
             c_function(mat4_c, 'VOID dumpIPMacTb('), c_function(mat6_c, 'NDIS_STATUS  dumpIPv6MacTb('),
             c_function(mat4_c, 'static NDIS_STATUS IPMacTableUpdate(\n\tIN'),
             c_function(mat6_c, 'static NDIS_STATUS IPv6MacTableUpdate(\n\tIN')]
with tempfile.TemporaryDirectory(prefix='tomada-mat-table-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    source = (repo / 'tools/mat_table_test.c').read_text()
    for mark, part in (('CONSTANTS', mat_constants), ('TYPES', mat_types), ('IMPLEMENTATION', '\n'.join(mat_parts))):
        source = source.replace('/* %s */\n' % mark, part + '\n')
    cfile.write_bytes(source.encode('latin1'))
    # no -Wall: the driver's own style
    run('mat_table', ['gcc', '-std=gnu99', '-w', '-Werror=implicit-function-declaration', '-fsanitize=address,undefined',
                      '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('mat_table', [str(binary)], check=True)
with tempfile.TemporaryDirectory(prefix='tomada-ap-forward-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_text((repo / 'tools/ap_forward_test.c').read_text().replace('/* IMPLEMENTATION */',
        c_function((repo / (mat_dir + 'ap/ap_data.c')).read_bytes().decode('latin1'), 'INT ap_rx_foward_handle(')), encoding='latin1')
    run('ap_forward', ['gcc', '-std=gnu99', '-Wall', str(cfile), '-o', str(binary)], check=True)
    run('ap_forward', [str(binary)], check=True)
# lengths and counts received over the air (tools/wifi_bounds_test.c)
def driver_text(rel):
    return (repo / (mat_dir + rel)).read_bytes().decode('latin1').replace('\r\n', '\n')

wb_wpa, wb_ap, wb_apcli, wb_rx = [driver_text(rel) for rel in ('common/cmm_wpa.c', 'ap/ap_wpa.c', 'ap/ap_apcli.c', 'tx_rx/wdev_rx.c')]
wb_base, wb_oid = driver_text('include/dot11_base.h'), driver_text('include/oid.h')
wb_headers = '\n'.join([
    *(re.search(rf'^typedef enum _{name} \{{.*?^\}}[^\n]*\n', wb_oid, re.S | re.M).group(0)
      for name in ('NDIS_802_11_AUTHENTICATION_MODE', 'NDIS_802_11_PRIVACY_FILTER', 'NDIS_802_11_WEP_STATUS')),
    cut_between(wb_base, '/* 2-byte Frame control field */', 'typedef struct GNU_PACKED _HEADER_PS_POLL', '802.11 header'),
    *(re.sub(r'^#include[^\n]*\n', '', driver_text(rel), flags=re.M) for rel in ('include/dot11i_wpa.h', 'include/wpa_cmm.h')),
    cut_between(driver_text('include/wpa.h'), '#define\tSET_UINT16_TO_ARRARY(', '#define\tADD_ONE_To_64BIT_VAR(', 'EAPOL lengths'),
    *re.findall(r'^#define MIX_CIPHER_WPA[^\n]*\n', driver_text('include/wpa.h'), re.M)])
wb_parts = [c_function(driver_text('common/crypt_aes.c'), 'INT AES_Key_Unwrap ('),
            c_function(wb_wpa, 'BOOLEAN RTMPParseEapolKeyData('), c_function(wb_wpa, 'BOOLEAN PeerWpaMessageSanity('),
            c_function(wb_wpa, '\nVOID WpaEAPOLKeyAction('), c_function(wb_wpa, 'BOOLEAN WpaSuiteCountsValid('),
            *(c_function(wb_ap, name) for name in ('BOOLEAN RTMPCheckMcast(', 'BOOLEAN RTMPCheckUcast(', 'BOOLEAN RTMPCheckAKM(',
                                                   'BOOLEAN RTMPCheckAUTH(', 'UINT\tAPValidateRSNIE(')),
            c_function(wb_apcli, '\nBOOLEAN ApCliValidateRSNIE('),
            cut_between(wb_rx, '#define RESET_FRAGFRAME(', 'PNDIS_PACKET RTMPDeFragmentDataFrame(', 'fragment reset'),
            c_function(wb_rx, 'PNDIS_PACKET RTMPDeFragmentDataFrame('), c_function(wb_rx, 'VOID rx_eapol_frm_handle('),
            '#define DOT11_N_SUPPORT\n' + c_function(wb_rx, 'VOID rx_data_frm_announce(') + '#undef DOT11_N_SUPPORT\n',
            c_function(driver_text('common/mlme.c'), 'VOID BssCipherParse(')]
wb_parts += ['#undef PeerPairMsg2Action\n#undef PeerPairMsg4Action']
wb_parts += [c_function(wb_wpa, f'\nVOID {name}(') for name in ('PeerPairMsg2Action', 'WPAPairMsg3Retry', 'PeerPairMsg4Action')]
wb_data = c_function(wb_rx, 'VOID dev_rx_data_frm(')
wb_skip = cut_between(wb_data, '\t/* 1. skip 802.11 HEADER */', '#if defined(SOFT_ENCRYPT)', 'header skip')
wb_mic = cut_between(wb_data, '\t\tif (bFragment && (pFmeCtrl->Wep)', '#ifdef CONFIG_AP_SUPPORT', 'TKIP MIC length')
wb_wps = cut_between(c_function(driver_text('common/cmm_sanity.c'), 'BOOLEAN PeerBeaconAndProbeRspSanity(\n'),
                     '\tif (pPeerWscIe && (PeerWscIeLen > 0)', 'SanityCheck:', 'WPS element')
wb_assoc = re.search(r'\n( +if \([^\n]*eid_ptr->Len >= MIN_LEN_OF_RSNIE\)\)\n.*?\n +break;)', driver_text('ap/ap_assoc.c'), re.S).group(1)
wb_linkup = cut_to_block_end(c_function(wb_apcli, 'BOOLEAN ApCliLinkUp('), '\t\t\t\tPUCHAR pVIE;\n', 'uplink RSN element')
wb_allow = cut_between(wb_data, '\tif (pEntry && pEntry->wdev && pEntry->wdev->rx_pkt_allowed)', '\twdev = pEntry->wdev;', 'rx_pkt_allowed')
wb_drop = wb_data[wb_data.index('\ndrop:\n'):]
wb_cm_counter = '\n'.join(re.findall(r'^unsigned int lvwr_rx_cm_seen, lvwr_rx_cm_dropped;', wb_rx, re.M))
wb_cm = cut_between(c_function(wb_rx, 'static INT rtmp_chk_rx_err('), '\t\tif (rxd_base->rxd_2.icv_err) {', '\t\tif (rxd_base->rxd_2.tkip_mic_err)', 'CM bit')
wb_mlme = driver_text('include/mlme.h')
wb_reasons = '\n'.join(re.findall(r'^#define NUM_OF_TID[^\n]*', driver_text('include/rtmp_def.h'), re.M) +
                        re.findall(r'^#define LVWR_RXDROP_\w+[^\n]*', driver_text('include/rtmp.h'), re.M) +
                        re.findall(r'^#define IMMED_BA[^\n]*', wb_mlme, re.M))
wb_headers = '\n'.join([wb_headers,
    cut_between(wb_mlme, 'typedef struct GNU_PACKED _DELBA_PARM{', '/*BAControl and BARControl are the same */', 'Block Ack fields'),
    'typedef struct GNU_PACKED { HEADER_802_11 Hdr; UCHAR Octet[1]; } FRAME_802_11, *PFRAME_802_11;',
    cut_between(wb_mlme, 'typedef struct GNU_PACKED _FRAME_ADDBA_REQ {', 'FRAME_DELBA_REQ, *PFRAME_DELBA_REQ;', 'ADDBA frames'),
    'FRAME_DELBA_REQ, *PFRAME_DELBA_REQ;'])
wb_parts += [c_function(driver_text('common/cmm_sanity.c'), f'BOOLEAN {name}(\n')
             for name in ('PeerAddBAReqActionSanity', 'PeerAddBARspActionSanity', 'PeerDelBAActionSanity')]
wb_aralink = c_function(wb_rx, 'VOID Indicate_ARalink_Packet(')
wb_dup = cut_between(wb_rx, '#define SN_NQOS_INDEX', '/*\n All Rx routines', 'duplicate check')
wb_bar = re.search(r'if \(bar->BARControl\.Compressed == 0\) \{.*?BARecSessionTearDown\([^\n]*\n\s*\}', wb_rx, re.S).group(0)
wb_busy = cut_between(driver_text('os/ecos/ap_ioctl.c'), '\tr->chan_busy = -1;', '#endif /* AP_QLOAD_SUPPORT */', 'channel busy').replace('#ifdef AP_QLOAD_SUPPORT\n', '')
wb_headers += '\n' + driver_text('include/os/lvwr_wpa_hs.h') + re.search(r'^static struct lvwr_wpa_hs lvwr_hs[^\n]*', wb_wpa, re.M).group(0)
with tempfile.TemporaryDirectory(prefix='tomada-wifi-bounds-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    source = (repo / 'tools/wifi_bounds_test.c').read_text()
    for mark, part in (('HEADERS', wb_headers), ('IMPLEMENTATION', '\n'.join(wb_parts)), ('WPS_APPEND', wb_wps),
                       ('ASSOC_RSN', wb_assoc), ('LINKUP_RSN', wb_linkup),
                       ('HEADER_SKIP', wb_skip), ('TKIP_MIC', wb_mic), ('RX_ALLOW', wb_allow), ('RX_DROP', wb_drop),
                       ('RX_CM_COUNTER', wb_cm_counter), ('RX_CM', wb_cm),
                       ('RX_REASONS', wb_reasons), ('RX_ARALINK', wb_aralink), ('RX_DUPLICATE', wb_dup),
                       ('BAR_TID', wb_bar), ('CHAN_BUSY', wb_busy)):
        assert source.count(f'/* {mark} */') == 1
        source = source.replace(f'/* {mark} */', part)
    cfile.write_bytes(source.encode('latin1'))
    # no -Wall: the driver's own style
    run('wifi_bounds', ['gcc', '-std=gnu99', '-g', '-w', '-Werror=implicit-function-declaration', '-fsanitize=address,undefined',
                        '-fno-sanitize=alignment', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('wifi_bounds', [str(binary)], check=True)
# management frames received before any key is proved (tools/frame_bounds_test.c)
fb_sanity, fb_auth, fb_assoc, fb_apcli, fb_mlme = [driver_text(rel) for rel in
    ('common/cmm_sanity.c', 'ap/ap_auth.c', 'ap/ap_assoc.c', 'ap/ap_apcli.c', 'common/mlme.c')]
fb_wep, fb_ba = driver_text('common/cmm_wep.c'), driver_text('common/ba_action.c')
fb_head = '\n'.join(driver_text(f'include/{rel}') for rel in ('rtmp_def.h', 'rtmp_comm.h', 'dot11i_wpa.h', 'dot11n_ht.h', 'mlme.h', 'oid.h'))
def fb_define(name):
    return re.search(rf'^#define[ \t]+{name}\b.*$', fb_head, re.M).group(0).split('/*')[0]
def fb_type(rel, name):
    text = driver_text(f'include/{rel}')
    end = re.search(rf'\}}\s*(?:GNU_PACKED\s*)?{name}\b[^;]*;', text).end()
    return text[text.rindex('typedef struct', 0, end):end]
fb_constants = [fb_define(name) for name in (
    'MAC_ADDR_LEN', 'LENGTH_802_11', 'TIMESTAMP_LEN', 'CIPHER_TEXT_LEN', 'MAX_LEN_OF_SSID', 'MAX_LEN_OF_SUPPORTED_RATES',
    'MAX_VIE_LEN', 'MIN_LEN_OF_RSNIE', 'MAX_LEN_OF_RSNIE', 'SIZE_HT_CAP_IE', 'SIZE_ADD_HT_INFO_IE', 'CKIP_NEGOTIATION_LENGTH',
    'BSS_INFRA', 'BSS_ADHOC', 'CAP_IS_ESS_ON', 'AUTH_MODE_OPEN', 'AUTH_MODE_KEY', 'MLME_SUCCESS', 'LEN_WEP_IV_HDR',
    'LEN_ICV', 'LEN_WEP128', 'BAND_WIDTH_40', 'BW_40', 'MAX_LENGTH_OF_SUPPORT_RATES')]
# every element ID the parsers name
fb_constants += [fb_define(name) for name in sorted(set(re.findall(r'\bIE_[A-Z0-9_]+\b',
    ''.join((fb_sanity, fb_assoc, fb_apcli))))) if re.search(rf'^#define[ \t]+{name}\b', fb_head, re.M)]
fb_oui = {'CISCO_OUI': '0x00,0x40,0x96', 'WPA_OUI': '0x00,0x50,0xf2,0x01', 'RSN_OUI': '0x00,0x0f,0xac',
          'WME_INFO_ELEM': '0x00,0x50,0xf2,0x02,0x00,0x01', 'WME_PARM_ELEM': '0x00,0x50,0xf2,0x02,0x01,0x01',
          'RALINK_OUI': '0x00,0x0c,0x43', 'BROADCOM_OUI': '0x00,0x90,0x4c', 'WPS_OUI': '0x00,0x50,0xf2,0x04'}
fb_constants += [f'static UCHAR {name}[] = {{{value}}};' for name, value in fb_oui.items()]
fb_constants += [re.search(r'^typedef enum _NDIS_802_11_AUTHENTICATION_MODE \{.*?^\}[^\n]*', driver_text('include/oid.h'), re.M | re.S).group(0)]
fb_parts = ['typedef struct { UINT LowPart, HighPart; } FB_U64;\ntypedef struct { FB_U64 u; } LARGE_INTEGER;']
fb_parts += [fb_type(rel, name) for rel, name in (
    ('wpa_cmm.h', 'CIPHER_KEY'), ('ap.h', 'AUTH_FRAME_INFO'), ('rtmp.h', 'PEER_PROBE_REQ_PARAM'),
    ('dot11n_ht.h', 'OVERLAP_BSS_SCAN_IE'), ('mlme.h', 'CF_PARM'), ('mlme.h', 'QBSS_LOAD_PARM'),
    ('mlme.h', 'QOS_CAPABILITY_PARM'), ('mlme.h', 'BCN_IE_LIST'))]
fb_parts += [c_function(fb_wep, 'VOID\tRTMPInitWepEngine(')]
fb_parts += [c_function(fb_wep, 'BOOLEAN\tRTMPSoftDecryptWEP(')]
fb_parts += [c_function(fb_sanity, f'BOOLEAN {name}(') for name in (
    'PeerDeauthSanity', 'PeerAuthSanity', 'PeerDisassocSanity', 'PeerProbeReqSanity', 'PeerBeaconAndProbeRspSanity',
    'PeerBeaconAndProbeRspSanity2')]
fb_parts += [c_function(fb_auth, f'static BOOLEAN {name}(') for name in ('PeerDeauthReqSanity', 'APPeerAuthSanity')]
fb_parts += [c_function(fb_assoc, f'BOOLEAN {name}(') for name in ('PeerAssocReqCmmSanity', 'PeerDisassocReqSanity')]
fb_parts += [c_function(fb_apcli, 'BOOLEAN ApCliPeerAssocRspSanity(')]
fb_rx = c_function(driver_text('tx_rx/wdev_rx.c'), 'VOID dev_rx_data_frm(')
fb_amsdu = cut_between(fb_rx, 'if (RX_BLK_TEST_FLAG(pRxBlk, fRX_AMSDU)', '#endif /* DOT11_N_SUPPORT */', 'A-MSDU check')
fb_bss = c_function(fb_mlme, 'VOID BssEntrySet(')
fb_bss = fb_bss[fb_bss.index('\t\tpEid = (PEID_STRUCT) pVIE;\n'):fb_bss.rindex('\n\t}\n}\n')]
# the guards that sit in functions too large to build here
fb_addba = c_function(fb_ba, 'VOID PeerAddBAReqAction(')
assert fb_addba.index('if (Elem->MsgLen < sizeof(FRAME_ADDBA_REQ))\n\t\treturn;') < fb_addba.index('PeerAddBAReqActionSanity('), \
    'a short ADDBA request is dropped before anything answers it'
assert 'while (lvwr_ie_fits(pEid, (UCHAR *)pVIE + LengthVIE))' in fb_bss, 'BSS table elements'
assert fb_sanity.count('while (lvwr_ie_fits(pEid, (UCHAR *)Msg + MsgLen))') == 3, 'all beacon parsers'
assert not re.search(r'while \(\(Length \+ 2 \+ pEid->Len\) <= MsgLen\)', fb_sanity + fb_apcli), 'no length byte read unchecked'
assert '#include "os/lvwr_frame_bounds.h"' in driver_text('include/rtmp.h')
with tempfile.TemporaryDirectory(prefix='tomada-frame-bounds-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    source = (repo / 'tools/frame_bounds_test.c').read_text()
    for mark, part in (('CONSTANTS', '\n'.join(fb_constants)), ('IMPLEMENTATION', '\n'.join(fb_parts)), ('BSS_ENTRY', fb_bss), ('AMSDU_RX', fb_amsdu)):
        assert source.count(f'/* {mark} */') == 1
        source = source.replace(f'/* {mark} */', part)
    cfile.write_bytes(source.encode('latin1'))
    # no -Wall: the driver's own style
    run('frame_bounds', ['gcc', '-std=gnu99', '-g', '-w', '-Werror=implicit-function-declaration', '-fsanitize=address,undefined',
                         '-fno-sanitize=alignment', '-fno-sanitize-recover=all', f'-I{repo / (mat_dir + "include/os")}',
                         str(cfile), '-o', str(binary)], check=True)
    run('frame_bounds', [str(binary)], check=True)
# channel busy: HIF_MT reads MIB_MSDR16 once (primary); a failed reorder read leaves chan_busy at -1
qload_text = driver_text('ap/ap_qload.c')
assert qload_text.count('(pAd->chipCap.hif_type != HIF_MT))\n\t{\n\t\t/* in 20MHz') == 1, 'secondary busy read skipped on HIF_MT'
assert qload_text.count('AsicGetChBusyCnt(pAd, 1)') == 1 and 'QloadLatestChannelBusyTimeSec = 0;' in qload_text, 'secondary value is 0 on HIF_MT'
health_ro = cut_between(source_of('init/health.c'), 'if (!wifi_ui_get_reorder(ra0_dev(), &ro)) {', 'health_buf_log(cu, ct, cp, mu, mt, mp, drops, cl_drops, &ro);', 'chan_busy -1 on failed read')
assert health_ro.count('\t\tro.chan_busy = -1;\n') == 1 and health_ro.index('ro.chan_busy = -1;') > health_ro.index('memset(&ro, 0, sizeof(ro));'), 'health.c: chan_busy -1 after memset'
# broadcast held for sleeping clients (tools/psm_flag_test.c)
psm_ap = driver_text('ap/ap.c')
psm_parts = [c_function(driver_text('common/mt_ps.c'), 'BOOLEAN MtPsIndicate(RTMP_ADAPTER'),
             c_function(psm_ap, 'static VOID lvwr_psm_refresh(')]
psm_drain = cut_between(psm_ap, '\tif ((pAd->chipCap.hif_type == HIF_MT) && (pMacTable->fAnyStationInPsm == FALSE)) {', '#endif', 'broadcast drain')
assert c_function(psm_ap, 'VOID MacTableMaintenance(').count('fAnyStationInPsm = ') == 0, 'the flag is assigned by lvwr_psm_refresh only'
with tempfile.TemporaryDirectory(prefix='tomada-psm-flag-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    source = (repo / 'tools/psm_flag_test.c').read_text()
    for mark, part in (('IMPLEMENTATION', '\n'.join(psm_parts)), ('DRAIN', psm_drain)):
        assert source.count(f'/* {mark} */') == 1
        source = source.replace(f'/* {mark} */', part)
    cfile.write_bytes(source.encode('latin1'))
    run('psm_flag', ['gcc', '-std=gnu99', '-w', '-Werror=implicit-function-declaration', '-fsanitize=address,undefined',
                     str(cfile), '-o', str(binary)], check=True)
    run('psm_flag', [str(binary)], check=True)
rx_handle = c_function(mat_c, 'PUCHAR MATEngineRxHandle(')
assert rx_handle.index('NdisAcquireSpinLock') < rx_handle.index('pHandle->rx(') < rx_handle.index('NdisMoveMemory(pPktHdr') < rx_handle.index('NdisReleaseSpinLock'), 'MAT address copied under the lock'
assert 'pAd->MatCfg.nodeCount = 0;' in c_function(mat_c, 'NDIS_STATUS MATEngineExit('), 'MAT node count after the tables are freed'

# LAN DHCP offer to a client whose address is taken (tools/dhcpd_offer_test.c)
offer_parts = [c_function(leases_c, name) for name in (
    'void DHCPD_FlushLeaseEntry(', 'struct dhcpOfferedAddr *DHCPD_AddLease(', 'struct dhcpOfferedAddr *DHCPD_FindAndSetLease(',
    'int DHCPD_LeaseExpired(', 'struct dhcpOfferedAddr *DHCPD_OldestExpiredLease(', 'struct dhcpOfferedAddr *DHCPD_FindLeaseByChaddr(',
    'struct dhcpOfferedAddr *DHCPD_FindLeaseByYiaddr(', 'struct in_addr DHCPD_FindAddress(', 'int DHCPD_CheckIp(')]
offer_parts.append(c_function(dhcpd_c, 'static int discover(struct dhcpInfo *packetinfo)\n{'))
with tempfile.TemporaryDirectory(prefix='tomada-dhcpd-offer-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_text((repo / 'tools/dhcpd_offer_test.c').read_text().replace('/* IMPLEMENTATION */', '\n'.join(offer_parts)))
    run('dhcpd_offer', ['gcc', '-std=gnu99', '-w', '-Werror=implicit-function-declaration', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('dhcpd_offer', [str(binary)], check=True)

# LAN DHCP server start per operating mode (tools/dhcpd_init_test.c)
with tempfile.TemporaryDirectory(prefix='tomada-dhcpd-init-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_text((repo / 'tools/dhcpd_init_test.c').read_text().replace('/* IMPLEMENTATION */', c_function(dhcpd_c, 'void DHCPD_init(void)\n{')))
    run('dhcpd_init', ['gcc', '-std=gnu99', '-Wall', '-Werror=implicit-function-declaration', str(cfile), '-o', str(binary)], check=True)
    run('dhcpd_init', [str(binary)], check=True)

# DHCPDECLINE quarantine (tools/dhcps_decline_test.c), WireGuard rx thread (tools/wg_loop_test.c)
wg_loop_src = source_of('wg/wg_ecos.c')
assert 'if (unanswered < 0) unanswered = uptime();' in c_function(wg_loop_src, 'static void tx_thread(') and 'if (p >= 0) unanswered = -1;' in c_function(wg_loop_src, 'static void rx_thread('), 'silence is counted from data sent to data received'
for name, value in (('SILENCE_REKEY', 15), ('SILENCE_RETRY', 90), ('REKEY_TIMEOUT', 5)):
    assert re.search(rf'^#define {name}\s+{value}\s', wg_loop_src, re.M), name
dhcps_handler = '\n'.join([c_function(dhcps_c, s) for s in ('static void ip_bytes(', 'static unsigned long bytes_ip(')]
    + [c_function(source_of('init/wifi_acl.c'), s) for s in ('int dev_fix_find(', 'int dev_fix_other(')]
    + [c_function(dhcps_c, s) for s in ('static int res_find(', 'static int res_other(')] + dhcps_handle_parts)
dhcps_range = '\n'.join([f'#include "{router}/include/ipv4_strict.h"', c_function(source_of('init/net_extra.c'), 'int net_extra_pool_parse('),
                         c_function(dhcps_c, 'static void set_range('),
                         c_function(dhcps_c, 'int DHCPS_net_start(')])
for group, source in (
        ('dhcps_decline', (repo / 'tools/dhcps_decline_test.c').read_text()
            .replace('/* IMPLEMENTATION_TYPES */', dhcps_types)
            .replace('/* IMPLEMENTATION */', dhcps_handler)),
        ('dhcps_pool', '#define HAVE_NET_START\n' + (repo / 'tools/dhcps_pool_test.c').read_text()
            .replace('/* IMPLEMENTATION_TYPES */', dhcps_types)
            .replace('/* IMPLEMENTATION */', dhcps_handler + '\n' + dhcps_range)),
        ('wg_loop', (repo / 'tools/wg_loop_test.c').read_text()
            .replace('/* IMPLEMENTATION */', '\n'.join([c_function(wg_loop_src, 'static void watchdog_tick('),
                re.search(r'^#define PEER_RESOLVE_AFTER.*?\n(?=static void peer_refresh)', wg_loop_src, re.S | re.M).group(0),
                c_function(wg_loop_src, 'static void peer_refresh('), c_function(wg_loop_src, 'static void rx_thread(')]))
            .replace('wg_transport.h', f'{router}/wg/wg_transport.h'))):
    with tempfile.TemporaryDirectory(prefix='tomada-' + group + '-') as temp:
        cfile = Path(temp) / 'test.c'
        binary = Path(temp) / 'test'
        cfile.write_text(source)
        run(group, ['gcc', '-std=gnu99', '-Wall', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
        run(group, [str(binary)], check=True)

# DNS lookup over several servers (crypto/util.c): the next one after a silence, within the SNTP budget
with tempfile.TemporaryDirectory(prefix='tomada-dns-tests-') as temp:
    binary = Path(temp) / 'dns_resolve_test'
    run('wg', ['gcc', '-std=gnu99', '-Wall', f'-I{router}/crypto', f'-I{router}/wg', '-o', str(binary), str(repo / 'tools/dns_resolve_test.c'), str(router / 'crypto/util.c')], check=True)
    run('wg', [str(binary)], check=True)

# B9: the driver's "AP SETKEYS DONE" messages say which client and which key (pairwise / group)
wpa_drv = (repo / 'ra305x_drivers/Jedi_7628/embedded/common/cmm_wpa.c').read_bytes().decode('latin1')
setkeys_lines = re.findall(r'"AP SETKEYS DONE \((\w+)\) - [^"]*client %02x:%02x:%02x:%02x:%02x:%02x,', wpa_drv)
assert sorted(set(setkeys_lines)) == ['group', 'pairwise'], 'SETKEYS messages name the key type and print the client MAC'
assert len(setkeys_lines) == wpa_drv.count('AP SETKEYS DONE'), 'every SETKEYS message has the key type and the client MAC'

# Every CGI page that prints JSON is in is_json_page (httpd/include/http_mime.h) and the other way round (B11)
cgi_src = source_of('websrc/cgi/cgi_v2/cgi_api.c')
mime_src = source_of('httpd/include/http_mime.h')
listed = set(re.findall(r'"([A-Za-z0-9_]+\.html)"', c_function(mime_src, 'static int is_json_page(')))
real = set()
# A page counts as JSON if its CGI function, or a static helper it calls directly, prints a JSON start
# (WEB_xxx(req, "{ or "[). Limit: JSON built deeper than one helper, or written from a buffer that is
# not a literal, is not seen and would keep this test green while is_json_page misses the page (the
# reverse direction, a listed page that prints no JSON, fails loudly).
def prints_json(body, helpers=True):
    if re.search(r'WEB_\w+\(req,\s*"[{\[]', body):
        return True
    if helpers:
        for name in set(re.findall(r'\b([a-z_]\w*)\(', body)):
            m = re.search(r'\nstatic [^;{]*\b' + name + r'\([^;{]*\)\s*\n?\{', cgi_src)
            if m and prints_json(cgi_src[m.start():cgi_src.find('\n}\n', m.start())], False):
                return True
    return False
for page_file in sorted(web.glob('*.html')):
    m = re.match(r'<% CGI_(\w+)\(\); %>', page_file.read_text())
    if not m:
        continue
    cgi = c_function(cgi_src, 'void CGI_' + m.group(1).lower() + '(http_req *req)')
    if prints_json(cgi):
        real.add(page_file.name)
assert real and listed == real, f'is_json_page and the JSON pages differ: only in the list {sorted(listed - real)}, only in websrc {sorted(real - listed)}'
print('PASS: is_json_page matches the JSON pages in websrc')

# GET /group_clients.html: the JSON of CGI_group_clients on made-up snapshots, read back by a parser
assert (router / 'websrc/web/group_clients.html').read_text() == '<% CGI_GROUP_CLIENTS(); %>'
assert re.search(r'if \(!strcmp\(req->file, "group_clients\.html"\)\)\s+strcpy\(extra, "Cache-Control: no-store"\);', source_of('httpd/src/httpd.c')), 'group_clients: no-store'
assert 'off = !role[0] || !strcmp(role, "off");' in c_function(source_of('init/group.c'), 'struct group_snapshot *group_snapshot_get(void)')
assert '/group_clients.html' in source_of('websrc/web/llms.txt') and '/token_apply.html' in source_of('websrc/web/llms.txt')
cgi_src = source_of('websrc/cgi/cgi_v2/cgi_api.c')
gc_code = r"""#include <arpa/inet.h>
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <group.h>
#define METHOD_GET 1
#define METHOD_POST 2
typedef struct { int method; } http_req;
static void WEB_printf(http_req *req, const char *fmt, ...) { va_list ap; (void)req; va_start(ap, fmt); vprintf(fmt, ap); va_end(ap); }
static struct group_snapshot *snap;
static int freed;
struct group_snapshot *group_snapshot_get(void) { return snap; }
void group_snapshot_free(struct group_snapshot *s) { assert(s == snap); freed++; }
""" + c_function(cgi_src, 'static void wifi_ui_json(http_req *req, const char *s)\n{') + c_function(cgi_src, 'void CGI_group_clients(http_req *req)') + r"""
static void put(http_req *r) { CGI_group_clients(r); putchar('\n'); }
int main(void)
{
	static struct group_view_client c[2] = {
		{ 0, 1, 1, -40, { 2, 0x11, 0x22, 0x33, 0x44, 0xaa }, { 192, 168, 1, 20 }, 3, 620, "home", "a\"b\\c<d>&\n" },
		{ 1, 0, 2, 0, { 2, 0x11, 0x22, 0x33, 0x44, 0xbb }, { 0, 0, 0, 0 }, 0, 5, "Gue\"st\\", "" } };
	static struct group_snapshot s;
	http_req get = { METHOD_GET }, post = { METHOD_POST };

	strcpy(s.node[0].name, "repeater-a");
	s.node[0].mac[0] = 2; s.node[0].mac[5] = 1; s.node[0].self = 1; s.node[0].state = GROUP_NODE_OK;
	s.complete = 1; s.n_nodes = 1; s.n_clients = 1; s.client = c;
	snap = &s;
	put(&get);				/* group off */
	s.active = 1; s.complete = 0; s.n_nodes = 4; s.n_clients = 2;
	strcpy(s.node[1].name, "b\"<x>"); s.node[1].mac[0] = 2; s.node[1].mac[5] = 2; s.node[1].state = GROUP_NODE_OK; s.node[1].age = 4;
	s.node[2].mac[0] = 2; s.node[2].mac[5] = 3; s.node[2].state = GROUP_NODE_NO_DATA; s.node[2].age = -1;
	s.node[3].mac[0] = 2; s.node[3].mac[5] = 4; s.node[3].state = GROUP_NODE_STALE; s.node[3].age = 90;
	put(&get);				/* active */
	put(&post);
	snap = NULL;
	put(&get);				/* no memory */
	assert(freed == 2);
	return 0;
}
"""
with tempfile.TemporaryDirectory(prefix='tomada-group-clients-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_bytes(gc_code.encode('latin1'))
    run('group_clients', ['gcc', '-std=gnu99', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', f'-I{router}/include', str(cfile), '-o', str(binary)], check=True)
    result = run('group_clients', [str(binary)], check=True, capture_output=True, text=True)
if result:
    out = result.stdout
    off, on, posted, nomem = (json.loads(line) for line in out.splitlines())
    assert off == {'error': '', 'group': False, 'complete': True,
                   'nodes': [{'name': 'repeater-a', 'mac': '02:00:00:00:00:01', 'self': True, 'state': 'ok', 'age': 0}],
                   'clients': [{'mac': '02:11:22:33:44:aa', 'node': '02:00:00:00:00:01', 'self': True, 'network': 1, 'ssid': 'home',
                                'ip': '192.168.1.20', 'name': 'a"b\\c<d>&\n', 'rssi': -40, 'connected': 620, 'idle': 3}]}
    assert on['group'] is True and on['complete'] is False and [n['state'] for n in on['nodes']] == ['ok', 'ok', 'no_data', 'stale']
    assert on['nodes'][1]['name'] == 'b"<x>' and on['nodes'][2]['age'] == -1 and len(on['clients']) == 2
    assert on['clients'][1] == {'mac': '02:11:22:33:44:bb', 'node': '02:00:00:00:00:02', 'self': False, 'network': 2, 'ssid': 'Gue"st\\',
                                'ip': '', 'name': '', 'rssi': 0, 'connected': 5, 'idle': 0}
    assert posted == {'error': 'GET required'} and nomem == {'error': 'insufficient memory'}
    print(out.splitlines()[1])
    print('PASS: group_clients.html: group off and on, a node without data, escaping, GET only, no memory')


# 3. one flash save per change: the controller's new generation goes into the save of the change
grp_src = source_of('init/group.c')
assert 'static int grp_refresh2(char *buf, int save)' in grp_src and 'if (save && grp_save())' in grp_src
pre = c_function(grp_src, 'void group_cfg_precommit(void)')
assert 'grp_refresh2(buf, 0);' in pre and 'CFG_save' not in pre and 'grp_save' not in pre and 'g_role != GROUP_ROLE_CONTROLLER' in pre and 'free(buf);' in pre
api_src = source_of('websrc/cgi/cgi_v2/cgi_api.c')
ccs = c_function(api_src, 'static int cfg_commit_save(void)')
assert ccs.index('group_cfg_lock();') < ccs.index('group_cfg_precommit();') < ccs.index('CFG_commit(CFG_NO_EVENT)') < ccs.index('CFG_save_user()'), 'generation set under the lock before the commit'
take = c_function((router / 'init/wpa_fail.c').read_text(), 'int wpa_fail_take(')
assert take.index('WF_LOCK();') < take.index('cyg_current_time()'), 'the clock is read under the lock'
assert 'diag_printf("group: %s sent to %s\\n", grp_cmd_name(cmd), who_log);' in grp_src and 'group_log_label(a.name, a.mac, who, sizeof who);' in grp_src, 'the log tells devices apart by MAC'
assert 'if (cfg_user_unsaved && !wifi_ui_is_busy())' in grp_src and '"changes not saved, the group gets no updates"' in grp_src, 'the controller page says why nothing is published'
worker = c_function(api_src, 'static void wifi_ui_worker(cyg_addrword_t arg)')
# no package for a member while a Wi-Fi change is not saved: busy from before the POST releases the lock until after the save
serve = c_function(grp_src, 'static void grp_serve(')
assert serve.index('grp_refresh(buf);') < serve.index('if (!group_publish_ok(grp_busy(), cfg_user_unsaved)) {') < serve.index('grp_cmd_find(') < serve.index('group_reply_seal('), 'unsaved generation not served'
assert worker.rindex('wifi_ui_save();') < worker.index('wifi_ui_busy = 0;'), 'busy until the settings are saved'
assert '&& !(g_role == GROUP_ROLE_CONTROLLER && !group_publish_ok(grp_busy(), cfg_user_unsaved))) {\n\t\t\tg_ann_now = 0;\n\t\t\tgrp_announce(us);' in grp_src, 'announcement put off, not lost, while a change is unsaved'
save_user = c_function(source_of('cfg/cfg_prof.c'), 'int CFG_save_user(void)\n{')
assert save_user.index('rc=CFG_save(0);') < save_user.index('cfg_user_unsaved=rc!=0;') < save_user.index('cfg_save_unlock();'), 'a save that works clears the unsaved flag, a failed one sets it'
save_fn = c_function(api_src, 'static void wifi_ui_save(void)')
assert save_fn.index('group_cfg_lock();') < save_fn.index('group_cfg_precommit();') < save_fn.index('CFG_save_user()')

# 4. boot: wait for ra0 / apcli0 by polling (10 ticks, at most 200) instead of a fixed 2 s
main_src = source_of('init/main.c')
assert 'cyg_thread_delay(200);' not in main_src and 'wait_wifi_interfaces();\n    bdginit();' in main_src
wait = c_function(main_src, 'static void wait_wifi_interfaces(void)')
assert 'ifunit("ra0")' in wait and 'ifunit("apcli0")' in wait and 'cyg_thread_delay(10);' in wait and 'waited >= 200' in wait and 'ticks' in wait

# 5. dnsmasq: blocking select of 100 ms, no sleeps in the loop
dns_src = source_of('dnsmasq/src/dnsmasq.c')
assert 'cyg_thread_delay(2);' not in dns_src and dns_src.count('cyg_thread_delay(10);') == 1 and 'tv.tv_usec = 100000;' in dns_src
dloop = dns_src[dns_src.index('while (dns_running)'):dns_src.index('now = time(NULL);')]
assert 'cyg_thread_delay(10);' in dloop and dloop.index('if (ready < 0)') < dloop.index('cyg_thread_delay(10);'), 'a sleep only after a select error'

# 6. wlan_apply_runtime: one run at a time
lan_src = source_of('init/lan_start.c')
wlan = c_function(lan_src, 'void wlan_apply_runtime(void)')
assert 'cyg_mutex_init(&wlan_apply_mx);' in wlan and wlan.index('cyg_mutex_lock(&wlan_apply_mx);') < wlan.index('wlan_apply_runtime_locked();') < wlan.index('cyg_mutex_unlock(&wlan_apply_mx);')
locked = c_function(lan_src, 'static void wlan_apply_runtime_locked(void)'+chr(10)+'{')
assert 'group_cfg_lock' not in locked and 'fw_reload_lock' not in locked and 'cyg_mutex_lock' not in locked, 'the mutex is a leaf'
assert 'Lock order' in lan_src

# BS017: sched_net_apply and sched_net_reset one at a time; rt_find_hit read under splnet
sched_mx = source_of('init/sched.c')
apply_fn = c_function(sched_mx, 'void sched_net_apply(void)'+chr(10)+'{')
assert apply_fn.index('sched_net_lock();') < apply_fn.index('sched_net_apply_locked();') < apply_fn.index('cyg_mutex_unlock(&sched_net_mx);')
reset_fn = c_function(sched_mx, 'void sched_net_reset(void)'+chr(10)+'{')
assert reset_fn.index('sched_net_lock();') < reset_fn.index('memset(off_now') < reset_fn.index('cyg_mutex_unlock(&sched_net_mx);')
lock_fn = c_function(sched_mx, 'static void sched_net_lock(void)')
assert 'cyg_mutex_init(&sched_net_mx);' in lock_fn and 'cyg_mutex_lock(&sched_net_mx);' in lock_fn
present = c_function(source_of('init/static_rt.c'), 'static int rt_present(const struct rt_route *r)'+chr(10)+'{')
assert present.index('hit = rt_find_hit;') < present.index('splx(s);') and 'return hit;' in present

# 7. fw rule: separators go through the same output as printf (putchar is the buffered stdout)
parse_src = source_of('ipfilter/parse.c')
assert '#undef putchar\n#define putchar(c)\tdiag_printf("%c", (c))' in parse_src

# 8. secrets in the CLI: exact mask, boot script lines with a key are not logged (names: tools/cfg_secret_test.c)
sec_src = source_of('cli/cmd_cfg_secret.h')
for plain in ('WLN_WEP_KEYMODE', 'WLN_WEP_KEYSET', 'LAN_DHCPD_PASS_WDN', 'POE_PASSWDALG'):
    assert f'"{plain}"' in sec_src, plain
boot_src = source_of('cli/cmd_boot.c')
assert '#include "cmd_cfg_secret.h"' in boot_src and 'if (cfg_line_has_secret(shown))' in boot_src
assert boot_src.index('if (cfg_line_has_secret(shown))') < boot_src.index('CLI_exec_line(root, line)') < boot_src.index('diag_printf("startup %d: %s -> %s\\n"')

# 9. strict dotted quad (no leading zero) in the address parsers and the CGI validators
with tempfile.TemporaryDirectory(prefix='tomada-ipv4-strict-') as temp:
    binary = Path(temp) / 'ipv4_strict_test'
    run('ipv4_strict', ['gcc', '-std=gnu99', '-Wall', f'-I{router}/include', '-o', str(binary), str(repo / 'tools/ipv4_strict_test.c')], check=True)
    run('ipv4_strict', [str(binary)], check=True)
for rel in ('init/fw_rules.c', 'init/port_fwd.c', 'init/static_rt.c', 'init/logbuf.c', 'init/net_extra.c'):
    text = source_of(rel)
    assert '#include <ipv4_strict.h>' in text and 'ipv4_aton_strict(' in text and 'inet_aton(' not in text, rel
for field in ('dns, &a)', 'ip, &a_ip)', 'mask, &a_mask)', 'gw, &a_gw)', 'dns, &a_dns)'):
    assert f'ipv4_aton_strict({field}' in api_src, field
print('PASS: 3.6.17 phase 2 firmware (uplink monitor 1 s, client left after a flush, one save per change, boot wait, dnsmasq select, wlan_apply lock, fw rule print, CLI secrets, strict IPv4)')

# review fixes: one save in the Wi-Fi apply path, devices list restored after a failure, ACTION list, strict address in the devices list
api_r = source_of('websrc/cgi/cgi_v2/cgi_api.c')
wa = c_function(api_r, 'void CGI_wifi_apply(http_req *req)')
assert wa.index('group_cfg_precommit();') < wa.index('if (routed || was_routed) {'), 'precommit also before the worker save'
ds = c_function(api_r, 'static int devices_ui_save(http_req *req, struct dev_ent *e, int n)')
assert ds.index('dev_keys_get(') < ds.index('dev_save(e, n)') < ds.index('if (cfg_commit_save()) {') < ds.index('dev_keys_set(') < ds.index('CFG_commit(CFG_NO_EVENT);'), 'old keys back after a failed save'
assert 'dhcpres' not in api_r and 'trace, devices, netoff' in api_r
acl_r = source_of('init/wifi_acl.c')
assert 'ipv4_quad_ok(s, strlen(s))' in c_function(acl_r, 'int dev_ip_parse(const char *s, unsigned char ip[4])') and 'dev_keys_set(old);' in c_function(acl_r, 'int dev_save(const struct dev_ent *e, int n)')
print('PASS: 3.6.17 review fixes (one save in the Wi-Fi apply, devices list restored, strict device address)')

# 3.6.20: cache coherency of the clusters the Wi-Fi driver uses as TX buffers (F1) and its diagnostics (D1-D6)
drv = repo / 'ra305x_drivers/Jedi_7628/embedded'
def drv_src(rel):
    return (drv / rel).read_bytes().decode('latin1').replace('\r\n', '\n')

with tempfile.TemporaryDirectory(prefix='tomada-txd-diag-') as temp:
    binary = Path(temp) / 'txd_diag_test'
    run('txd_diag', ['gcc', '-std=gnu99', '-Wall', '-Wextra', '-DLVWR_TXD_HOST_TEST', f'-I{drv}/include/os', '-o', str(binary), str(repo / 'tools/txd_diag_test.c')], check=True)
    run('txd_diag', [str(binary)], check=True)

# 3.6.23: speed limit per client also for the Wi-Fi networks in NAT mode: host test of the shared token bucket and the decision
rl_inc = repo / 'ra305x_ap_adv/ra305x_router/include'
with tempfile.TemporaryDirectory(prefix='tomada-nat-rl-') as temp:
    binary = Path(temp) / 'nat_ratelimit_test'
    run('nat_rl', ['gcc', '-std=gnu99', '-Wall', '-Wextra', '-DLVWR_RL_HOST_TEST', f'-I{rl_inc}', '-o', str(binary), str(repo / 'tools/nat_ratelimit_test.c')], check=True)
    run('nat_rl', [str(binary)], check=True)
rl_eth = (repo / 'ra305x_ap_adv/ra305x_router/tcpip/sys/net/if_ethersubr.c').read_bytes().decode('latin1')
rl_bdg = (repo / 'ra305x_ap_adv/ra305x_router/tcpip/sys/net/bridge.c').read_bytes().decode('latin1')
# down in ether_output_frame, up before ip_fastpath; up also for unicast frames from a routed bridged raN
assert rl_eth.count('lvwr_rl_nat_drop(ifp,') == 2
assert '!(do_bridge && BDG_USED(ifp)) && m->m_len >= ETHER_HDR_LEN' in rl_eth
assert '(!(eh->ether_dhost[0] & 1) || !(do_bridge && BDG_USED(ifp))) &&' in rl_eth
rl_out = rl_eth[rl_eth.index('\nether_output_frame(ifp, m)'):]
assert rl_out.index('bdg_forward(m, eh, ifp)') < rl_out.index('lvwr_rl_nat_drop(ifp, mtod(m, struct ether_header *)->ether_dhost, 0,') < rl_out.index('altq_etherclassify')
assert rl_eth.index('lvwr_rl_nat_drop(ifp, eh->ether_shost, 1,') < rl_eth.index('(*ip_fastpath)(ifp, &m)')
assert '#include <lvwr_ratelimit.h>' in rl_bdg and rl_bdg.count('lvwr_rl_account(') == 1 and re.search(r'^int\nlvwr_rl_nat_drop\(', rl_bdg, re.M)
assert 'do_bridge && BDG_USED(ifp)' in rl_bdg[rl_bdg.index('lvwr_rl_nat_drop(struct'):]
# speed limit for the bridged networks the device routes for: the real functions of bridge.c on the host
assert 'if (once && bdg_ratelimit_drop(src, dst, &save_eh,' in rl_bdg
with tempfile.TemporaryDirectory(prefix='tomada-routed-rl-') as temp:
    block = rl_bdg[rl_bdg.index('#include <lvwr_ratelimit.h>\n'):rl_bdg.index('struct mbuf *\nbdg_forward(')]
    (Path(temp) / 'rl_bridge.inc').write_text(''.join(l for l in block.splitlines(True) if not l.startswith('#include')), encoding='latin1')
    binary = Path(temp) / 'routed_ratelimit_test'
    run('nat_rl', ['gcc', '-std=gnu99', '-Wall', '-DLVWR_RL_HOST_TEST', f'-I{rl_inc}', f'-I{temp}', '-o', str(binary), str(repo / 'tools/routed_ratelimit_test.c')], check=True)
    run('nat_rl', [str(binary)], check=True)

# 3.6.23: power save retrieve queue (apps_cr_q): host test of the pure helpers, and the places that use them
ps_data_path = drv_src('ap/ap_data.c')
ps_replace = c_function(ps_data_path, 'BOOLEAN lvwr_ps_replace_oldest(RTMP_ADAPTER *pAd')
with tempfile.TemporaryDirectory(prefix='tomada-ps-fifo-') as temp:
    binary = Path(temp) / 'ps_fifo_test'
    # the test compiles the driver function that drops the oldest packet
    (Path(temp) / 'ps_oldest_gen.h').write_text('static ' + ps_replace)
    run('ps_fifo', ['gcc', '-std=gnu99', '-Wall', '-Wextra', '-DLVWR_PS_HOST_TEST', f'-I{drv}/include/os', f'-I{temp}', '-o', str(binary), str(repo / 'tools/ps_fifo_test.c')], check=True)
    run('ps_fifo', [str(binary)], check=True)

# received frames held for reordering: the driver functions themselves, driven by a fake clock
ba_src = drv_src('common/ba_action.c')
ba_rx = drv_src('tx_rx/wdev_rx.c')
with tempfile.TemporaryDirectory(prefix='tomada-ba-reorder-') as temp:
    binary = Path(temp) / 'ba_reorder_test'
    ba_impl = [cut_between(ba_src, '#define REORDERING_PACKET_TIMEOUT', '#ifdef PEER_DELBA_TX_ADAPT', 'ba_reorder'),
               cut_between(ba_src, '#define ANNOUNCE_REORDERING_PACKET', 'VOID BA_MaxWinSizeReasign(', 'ba_reorder'),
               cut_between(ba_src, '/* Insert a reordering mpdu into sorted', '/* free all resource for reordering', 'ba_reorder'),
               cut_between(ba_src, '/* static int blk_count=0;', '/* \n * generate ADDBA request', 'ba_reorder'),
               c_function(ba_src, 'BOOLEAN ba_reordering_resource_init(').replace('os_alloc_mem', 'test_alloc_mem'),
               c_function(ba_src, 'BOOLEAN CntlEnqueueForRecv('),
               cut_between(ba_src, '#define INDICATE_LEGACY_OR_AMSDU', '#ifdef PEER_DELBA_TX_ADAPT\nstatic VOID Peer_DelBA_Tx_Adapt_Enable(\n\tIN PRTMP_ADAPTER pAd,\n\tIN PMAC_TABLE_ENTRY pEntry)\n{', 'ba_reorder'),
               c_function(ba_rx, 'static UCHAR rept_bar_wcid('),
               c_function(ba_rx, 'VOID dev_rx_ctrl_frm(')]
    (Path(temp) / 'ba_reorder_gen.h').write_text('\n'.join(ba_impl))
    run('ba_reorder', ['gcc', '-std=gnu99', '-Wall', '-Wno-unused', f'-I{temp}', '-o', str(binary), str(repo / 'tools/ba_reorder_test.c')], check=True)
    run('ba_reorder', [str(binary)], check=True)
# the lists are released only by the RX thread, after the frames of the ring; the 100 ms round only wakes it
ba_deliver = drv_src('os/ecos/rbus_main_end.c').split('#endif //#endif MT7628')[0]
assert ba_deliver.rindex('cyg_mbox_tryget(') < ba_deliver.rindex('BaReorderTimeoutRun(pAd);')
ba_tick = c_function(drv_src('common/mlme.c'), 'VOID MlmePeriodicExec(')
assert 'BaReorderTimeoutCheck(pAd);' in ba_tick and 'BaReorderTimeoutRun' not in ba_tick
ps_igmp = drv_src('common/igmp_snoop.c')
ps_mt_c = drv_src('common/mt_ps.c')
ps_andes_c = drv_src('mcu/andes_mt.c')
# D: limit on the sum of tx_queue (the packets of a sleeping MT7628 client stay there); multicast keeps its own limit
assert '#define LVWR_PS_QUEUE_MAX					48' in drv_src('include/rtmp_def.h')
# the limit is 128 while the network cluster pool has room, 48 when it is scarce and 8 when it is almost full, read for every packet without lock
assert '#define MAX_PACKETS_IN_PS_QUEUE				128' in drv_src('include/rtmp_def.h')
ps_diag_h = drv_src('include/os/lvwr_ps_diag.h')
assert '#define LVWR_PS_POOL_PCT		60' in ps_diag_h
assert '#define LVWR_PS_POOL_FULL_PCT	80' in ps_diag_h and '#define LVWR_PS_QUEUE_MIN		8' in ps_diag_h
assert 'lvwr_ps_queue_cap(used, total, LVWR_PS_QUEUE_MAX, MAX_PACKETS_IN_PS_QUEUE)' in ps_diag_h
ps_usage = c_function((repo / 'ra305x_ap_adv/ra305x_router/tcpip/os/support.c').read_text(errors='replace'), 'void net_cl_usage(unsigned int *used, unsigned int *total)')
assert 'mbstat.m_clusters' in ps_usage and 'mbstat.m_clfree' in ps_usage and 'nmbclusters' in ps_usage
assert not any(call in ps_usage for call in ('splimp', 'cyg_mempool', 'cyg_scheduler_lock', 'for (', 'while ('))
for src in (ps_data_path, ps_igmp):
    assert 'QID_AC_VO].Number, lvwr_ps_queue_limit())' in src and '> MAX_PACKETS_IN_PS_QUEUE' not in src
    assert 'tr_entry->ps_drop_cnt++;' in src
assert 'MAX_PACKETS_IN_MCAST_PS_QUEUE' in ps_data_path
# at the limit the oldest packet of the AC is replaced by the new one, in both places
assert 'ps_queued = lvwr_ps_replace_oldest(pAd, tr_entry, QueIdx, pPacket, uapsd);' in ps_data_path
assert 'uapsd = IS_ENTRY_CLIENT(tr_entry) && UAPSD_MR_IS_UAPSD_AC(&pAd->MacTab.Content[wcid], QueIdx);' in ps_data_path
ps_send = c_function(ps_data_path, 'INT APSendPacket(RTMP_ADAPTER *pAd, PNDIS_PACKET pPacket)\n{')
ps_after = ps_send[ps_send.index('if (ps_queued)'):]
assert ps_send.index('ps_queued = lvwr_ps_replace_oldest(') < ps_send.index('if (ps_queued)') and ps_after.index('UAPSD_PacketEnqueue(') < ps_after.index('rtmp_enq_req(')
assert ps_igmp.index('RTMP_SET_PACKET_UP(pSkbClone, UserPriority);') < ps_igmp.index('ps_queued = lvwr_ps_replace_oldest(pAd, tr_entry, QueIdx, pSkbClone, FALSE);')
assert 'if (!ps_queued && rtmp_enq_req(pAd, pSkbClone,' in ps_igmp
# no tx_swq slot is added and no counter changes, so the shared ring cannot fill from these drops
assert not any(word in ps_replace for word in ('rtmp_enq_req', 'tx_swq[', 'swq[', 'enqCount--', 'enqCount++', 'TR_ENQ_COUNT', 'TokenCount['))
assert ps_replace.index('RTMP_IRQ_LOCK(') < ps_replace.index('pQueue->Head != NULL') < ps_replace.index('RemoveHeadQueue(') < ps_replace.index('InsertTailQueueAc(') < ps_replace.index('RTMP_IRQ_UNLOCK(') < ps_replace.index('RELEASE_NDIS_PACKET(')
# the PS-Poll handler marks the head: under the same lock, since the head can now be dropped
ps_poll = c_function(ps_mt_c, 'VOID MtHandleRxPsPoll(RTMP_ADAPTER *pAd')
assert ps_poll.count('RTMP_IRQ_LOCK(') == 1 and ps_poll.count('RTMP_IRQ_UNLOCK(') == 1
ps_lock, ps_unlock = ps_poll.index('RTMP_IRQ_LOCK('), ps_poll.index('RTMP_IRQ_UNLOCK(')
assert ps_lock < ps_poll.index('if (tr_entry->tx_queue[i].Head)') < ps_poll.index('RTMP_SET_PACKET_MOREDATA(') < ps_poll.index('RTMP_SET_PACKET_TXTYPE(') < ps_unlock < ps_poll.index('RTMPDeQueuePacket(')
assert not any(word in ps_poll[ps_lock:ps_unlock] for word in ('return', 'goto', 'MTWF_LOG', 'printk'))
assert 'ps_drop_cnt' not in drv_src('common/ps.c') and 'ps_drop_cnt' not in drv_src('common/cmm_data.c')
# A: counters, shown by stainfo=all, cleared at association; the failed retrieve message is rate limited
rtmp_h = drv_src('include/rtmp.h')
assert 'UINT ps_drop_cnt;' in rtmp_h and 'UINT ps_retr_fail_cnt;' in rtmp_h and 'UINT ps_to_cnt;' in rtmp_h and 'ULONG ps_cr_since;' in rtmp_h
assert rtmp_h.index('UINT8 PsDeQWaitCnt;') < rtmp_h.index('UINT ps_drop_cnt;') < rtmp_h.index('}STA_TR_ENTRY;'), 'new fields at the end of STA_TR_ENTRY'
assert 'ps_tr->ps_drop_cnt' in drv_src('common/cmm_info.c') and '"PsRtFail", "PsTo"' in drv_src('common/cmm_info.c')
assert 'tr_entry->ps_drop_cnt = 0;' in drv_src('ap/ap_assoc.c')
assert 'tr_entry->ps_cr_since = 0;' in drv_src('ap/ap_assoc.c')
# B: one drain function, called by the firmware event and by the one second tick; the FIFO is only touched under irq_lock
drain = c_function(ps_mt_c, 'VOID MtPsCrQDrain(RTMP_ADAPTER *pAd)')
assert 'MtPsCrQDrain(pAd);' in c_function(ps_andes_c, 'static VOID CmdPsRetrieveStartRspFromCR(')
assert 'apps_cr_q' not in c_function(ps_andes_c, 'static VOID CmdPsRetrieveStartRspFromCR(')
ap_mlme = drv_src('ap/ap_mlme.c')
assert ap_mlme.index('MacTableMaintenance(pAd);') < ap_mlme.index('MtPsCrQDrain(pAd);')
assert drain.count('MtStartPSRetrieve(') == 1 and drain.count('lvwr_ps_fifo_rotate(') == 1 and 'lvwr_rl_ok(' in drain
assert 'if (RTDebugLevel >= RT_DEBUG_WARN && lvwr_rl_ok(' in drain and drain.index('RTDebugLevel >= RT_DEBUG_WARN') < drain.index('lvwr_rl_ok(') < drain.index('ps retrieve failed')
assert 'RT_DEBUG_WARN' not in c_function(ps_mt_c, 'INT MtPsCrQTimeout(') and 'ps retrieve timeout' in ps_mt_c and 'ps_retr_fail_cnt++;' in drain
assert drain.index('RTMP_IRQ_LOCK(') < drain.index('MtStartPSRetrieve(') < drain.index('lvwr_ps_fifo_rotate(') < drain.rindex('RTMP_IRQ_UNLOCK(')
assert drain.index('RTMP_IRQ_UNLOCK(&pAd->irq_lock, irqflags);\n\t\t\tMtHandleRxPsPoll(') < drain.index('MtHandleRxPsPoll(')
indicate = c_function(ps_mt_c, 'BOOLEAN MtPsIndicate(')
assert indicate.index('RTMP_IRQ_LOCK(&pAd->irq_lock, irqflags);') < indicate.index('MtStartPSRetrieve(') < indicate.index('RTMP_IRQ_UNLOCK(&pAd->irq_lock, irqflags);')
# C: timeout of the wait for the mailbox, handled by the maintenance tick as legacy power save
assert '#define LVWR_PS_CR_TIMEOUT\t\t1000' in drv_src('include/os/lvwr_ps_diag.h')
maint = c_function(drv_src('ap/ap.c'), 'VOID MacTableMaintenance(')
assert 'MtPsCrQTimeout(pAd, pEntry->wcid, cyg_current_time());' in maint and maint.index('MtPsCrQTimeout(') < maint.index('/* 3. garbage collect the ps_queue')
tmo = c_function(ps_mt_c, 'INT MtPsCrQTimeout(')
assert tmo.index('RTMP_IRQ_LOCK(') < tmo.index('lvwr_ps_cr_timeout_action(') < tmo.index('lvwr_ps_fifo_remove(') < tmo.index('APPS_RETRIEVE_DONE') < tmo.index('RTMP_IRQ_UNLOCK(') < tmo.index('printk(') < tmo.index('MtHandleRxPsPoll(')
# D2: disassociation takes the wcid out of apps_cr_q
assert 'MtPsCrQRemove(pAd, wcid);' in c_function(drv_src('mgmt/mgmt_entrytb.c'), 'BOOLEAN MacTableDeleteEntry(')
assert 'MTWF_LOG' not in indicate[indicate.index('RTMP_IRQ_LOCK('):indicate.index('RTMP_IRQ_UNLOCK(')]
assert 'tr_entry->ps_cr_since = lvwr_ps_stamp(cyg_current_time());' in indicate
assert 'lvwr_ps_fifo_remove(' in c_function(ps_mt_c, 'VOID MtPsCrQRemove(')
# stuck in START_PS, GOING or WAIT_EVENT: watched every second, decided under irq_lock, acted on after it
assert '#define LVWR_PS_STUCK_TIMEOUT\t1000' in drv_src('include/os/lvwr_ps_diag.h')
assert 'MtPsStuckCheck(pAd, pEntry->wcid, cyg_current_time());' in maint and maint.index('MtPsStuckCheck(') < maint.index('/* 3. garbage collect the ps_queue')
stuck = c_function(ps_mt_c, 'VOID MtPsStuckCheck(')
assert stuck.index('RTMP_IRQ_LOCK(') < stuck.index('lvwr_ps_stuck_action(') < stuck.index('ps_to_cnt++') < stuck.index('RTMP_IRQ_UNLOCK(') < stuck.index('ps retrieve timeout') < stuck.index('CMDTHREAD_PS_CLEAR') < stuck.index('MtPsSendToken(pAd, wcid);')
after = stuck[stuck.index('MtPsSendToken(pAd, wcid);'):]
assert after.index('MtEnqTxSwqFromPsQueue(') < after.index('PWR_ACTIVE') < after.index('APPS_RETRIEVE_DONE') < after.index('RTMP_IRQ_UNLOCK(') < after.index('MtHandleRxPsPoll(')
assert stuck.count('token_enq_all_fail = TRUE;') == 2
# both places that start a retrieve restart the watch
assert ps_mt_c.count('tr_entry->ps_stuck_since = 0;') == 2 and 'tr_entry->ps_stuck_since = 0;' in drv_src('ap/ap_assoc.c')
# the recovery of the DMA reset is not started by failed RX allocations
rx_src = drv_src('common/cmm_data_pci.c')
assert 'lvwr_ps_rx_reset_drop(lvwr_ps_rx_in_reset(pAd->RxReset, RxRingNo), &pAd->RxResetDropCount)' in rx_src and 'RxResetDropCount++' not in rx_src
assert 'if (pNewPacket && !lvwr_ps_rx_in_reset(pAd->RxReset, RxRingNo))' in rx_src, 'ring 1 (transmit status, radio processor) is not dropped after a reset'
assert rx_src.count('MtPsRecovery(pAd);') == 1
# DMA areas leave the cache before they are used through the uncached address
dma_src = drv_src('os/ecos/rt_rbus_pci_util.c')
for fn, area in (('void RtmpAllocDescBuf(', 'DescMBuf'), ('void RTMP_AllocateFirstTxBuffer(', 'FirstTx_SIZE')):
    body = c_function(dma_src, fn)
    index = 'DescMBuf_Index' if area == 'DescMBuf' else 'FirstTx_Index'
    assert body.index(f'HAL_DCACHE_FLUSH(&{area}[{index}][0], sizeof({area}[0]));') < body.index('asm volatile ("sync"') < body.index('CYGARC_UNCACHED_ADDRESS(') < body.index(f'{index}++')
    assert f'typedef char lvwr_{"desc" if area == "DescMBuf" else "first_tx"}_size_check[(sizeof({area}[0]) % 32) ? -1 : 1];' in dma_src
# recovery: the second argument is a queue (tx_queue has WMM_QUE_NUM entries), not the client index
ps_recovery = c_function(ps_mt_c, 'VOID MtPsRecovery(')
assert re.findall(r'MtEnqTxSwqFromPsQueue\(\s*pAd\s*,\s*(\w+)\s*,', ps_recovery) == ['QID_AC_BE']
print('PASS: 3.6.23 power save retrieve queue (counters, drain with rotation, timeout, per-client limit)')

# shared software TX FIFO: accounting, per client quota, protocol frames as voice, drop counters
with tempfile.TemporaryDirectory(prefix='tomada-lvwr-swq-') as temp:
    binary = Path(temp) / 'lvwr_swq_test'
    run('lvwr_swq', ['gcc', '-std=gnu99', '-Wall', '-Wextra', '-DLVWR_SWQ_HOST_TEST', f'-I{drv}/include', '-o', str(binary), str(repo / 'tools/lvwr_swq_test.c')], check=True)
    run('lvwr_swq', [str(binary)], check=True)
swq_c = drv_src('common/cmm_data.c')
swq_pci = drv_src('common/cmm_data_pci.c')
swq_data = drv_src('ap/ap_data.c')
# every write and clear of a tx_swq[] slot is accounted
assert swq_c.count('lvwr_swq_put(&pAd->lvwr_swq') == 2 and swq_c.count('lvwr_swq_take(&pAd->lvwr_swq') == 3
assert swq_c.count('->swq[fifo_swq->deqIdx] = 0;') == 3 and swq_pci.count('lvwr_swq_put(&pAd->lvwr_swq') == 1
assert 'NdisZeroMemory(&pAd->lvwr_swq, sizeof(pAd->lvwr_swq));' in swq_c
assert swq_c.count('lvwr_swq_count_full(') == 1
# the quota refusal takes the single drop_pkt release and skips the enqueue
assert 'if (lvwr_swq_refused(pAd, pPacket, tr_entry, QueIdx) ||\n\t\t\trtmp_enq_req(pAd, pPacket, QueIdx, tr_entry, FALSE,NULL) == FALSE) {' in swq_data
assert 'if (!(prio_frame && UserPriority == LVWR_SWQ_PRIO_UP))\n\t\tRTMP_BASetup(' in swq_data
swq_type = swq_c[swq_c.index('lvwr_swq_promote('):]
assert swq_type.index('up = LVWR_SWQ_PRIO_UP;') < swq_type.index('bACM[WMM_UP2AC_MAP[up]]')
assert 'r->tx_ring_full = pAd->PrivateInfo.TxRingFullCnt;' in drv_src('os/ecos/ap_ioctl.c')
assert 'health: tx queues BE/BK/VI/VO' in source_of('init/health.c')
print('PASS: shared software TX FIFO accounting, per client quota and priority of protocol frames')

# short DHCP lease without DNS, age of unanswered UDP sessions
with tempfile.TemporaryDirectory(prefix='tomada-nat-age-') as temp:
    binary = Path(temp) / 'test'
    run('nat_age', ['gcc', '-std=gnu99', '-Wall', f'-I{router}/ipfilter', '-o', str(binary), str(repo / 'tools/nat_age_test.c')], check=True)
    run('nat_age', [str(binary)], check=True)
    run('dhcp_lease', ['gcc', '-std=gnu99', '-Wall', f'-I{router}/dhcpd/src', '-o', str(binary), str(repo / 'tools/dhcp_lease_test.c')], check=True)
    run('dhcp_lease', [str(binary)], check=True)
dhcps_src = source_of('dhcpd/src/dhcps_net.c')
assert 'lease = htonl(LEASE_TIME(n))' in dhcps_src and 'l->expires = now() + LEASE_TIME(n);' in dhcps_src, 'the lease kept is the one sent'
assert 'n->short_secs = n->dns ? 0 : short_secs;' in dhcps_src, 'networks with their own DNS keep full leases'
nat_src = source_of('ipfilter/ip_nat.c')
assert 'nat_speedup_done = 0;' in c_function(nat_src, 'void ip_natexpire()'), 'one scan of the full table per expiry period'
assert 'nat->nat_unreplied = (nat->nat_p == IPPROTO_UDP);' in nat_src
assert 'if(!nat->nat_unreplied)' in c_function(source_of('ipfilter/ip_fastnat.c'), 'void nat_check_fcache(nat_t *nat, tcphdr_t *tcp)')
print('PASS: short DHCP lease without DNS, unanswered UDP sessions, one NAT table scan per period')

# Clients of bridged networks joined before the uplink (init/uplink_rejoin.h): when they join again
with tempfile.TemporaryDirectory() as temp:
    binary = Path(temp) / 'uplink_rejoin_test'
    run('uplink_rejoin', ['gcc', '-std=gnu99', '-Wall', '-DUPLINK_REJOIN_HOST_TEST', f'-I{router}/init', '-o', str(binary), str(repo / 'tools/uplink_rejoin_test.c')], check=True)
    run('uplink_rejoin', [str(binary)], check=True)
rejoin = c_function(source_of('init/lan_start.c'), 'void lan_rejoin_poll(void)')
assert 'urj_due(&st, lan_uplink_connected(), now_s)' in rejoin and 'net_extra_bridge_base()' in rejoin
assert rejoin.index('wifi_ui_is_busy()') < rejoin.index('st.phase = URJ_DONE;') < rejoin.index('wlan_drv_set(ifn, cmd)')
assert 'lan_rejoin_poll();' in c_function(source_of('init/btn_func.c'), 'static void btn_thread(cyg_addrword_t arg)')
print('PASS: clients of bridged networks join again once the uplink is up')

# replay counters of the 4-way handshake (include/os/lvwr_wpa_hs.h)
with tempfile.TemporaryDirectory(prefix='tomada-wpa-hs-') as temp:
    binary = Path(temp) / 'wpa_hs_test'
    run('wpa_hs', ['gcc', '-std=gnu99', '-Wall', '-Wextra', '-fsanitize=address,undefined',
                   '-I', str(repo / 'ra305x_drivers/Jedi_7628/embedded/include'),
                   '-o', str(binary), str(repo / 'tools/wpa_hs_test.c')], check=True)
    run('wpa_hs', [str(binary)], check=True)

# keys of the link to the main router written to the hardware once (tools/uplink_key_test.c)
up_asic = (repo / 'ra305x_drivers/Jedi_7628/hw_ctrl/cmm_asic_mt.c').read_bytes().decode('latin1')
up_parts = cut_between(drv_source('include/wpa_cmm.h'), 'typedef struct _CMD_802_11_KEY {', '} CMD_802_11_KEY', 'key command') + '} CMD_802_11_KEY;\n'
up_parts += cut_between(up_asic, '#define LVWR_UPKEY_WRITING', '// TODO: Shiang-usw, fix me for WCID role', 'hardware keys of the uplink')
up_parts += c_function(up_asic, 'VOID MtAsicDelWcidTab(') + c_function(up_asic, 'VOID CmdProcAddRemoveKey(')
for up_file, up_name in (('common/cmm_wpa.c', 'VOID WPAInstallPairwiseKey('), ('common/cmm_wpa.c', 'VOID WPAInstallSharedKey('),
                         ('ap/ap_apcli.c', 'VOID APCliInstallPairwiseKey('), ('common/mlme.c', 'VOID MlmeRadioOff(')):
    up_parts += c_function(drv_source(up_file), up_name)
# the other places where a hardware key is, or may be, lost
for up_text, up_name in ((up_asic, 'VOID MtAsicUpdateRxWCIDTable('),
                         ((repo / 'ra305x_drivers/Jedi_7628/mac/mt_mac.c').read_bytes().decode('latin1'), 'INT mt_wtbl_init('),
                         (drv_source('common/cmm_mac_pci.c'), 'static VOID RadioResetAndRecovery(RTMP_ADAPTER *pAd, BOOLEAN PseReset)\n{'),
                         (drv_source('ap/ap_apcli.c'), 'BOOLEAN ApCliLinkUp('), (drv_source('ap/ap_apcli.c'), 'VOID ApCliLinkDown(')):
    assert 'lvwr_upkey_forget(' in c_function(up_text, up_name), f'hardware keys forgotten in {up_name}'
# and where the call is: after the reset of the engine that holds the keys, and on both sides of a clearing
up_reset = c_function(drv_source('common/cmm_mac_pci.c'), 'static VOID RadioResetAndRecovery(RTMP_ADAPTER *pAd, BOOLEAN PseReset)\n{')
assert up_reset.index('PSECoreReset(pAd)') < up_reset.index('lvwr_upkey_forget('), 'keys forgotten after the PSE reset'
for up_name in ('VOID MtAsicUpdateRxWCIDTable(', 'VOID MtAsicDelWcidTab('):
    up_body = c_function(up_asic, up_name)
    up_first = up_body.index('HW_IO_WRITE32(')
    assert up_body.index('lvwr_upkey_forget(') < up_first, f'keys forgotten before the registers in {up_name}'
    assert up_body.rindex('lvwr_upkey_forget(') > up_body.rindex('IO_WRITE32('), f'and after them in {up_name}'
    assert 'return;' not in up_body[up_first:], f'no exit of {up_name} skips the second call'
with tempfile.TemporaryDirectory(prefix='tomada-uplink-key-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_bytes((repo / 'tools/uplink_key_test.c').read_text().replace('/* IMPLEMENTATION */', up_parts).encode('latin1'))
    run('uplink_key', ['gcc', '-std=gnu99', '-Wall', '-Wno-pointer-sign', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('uplink_key', [str(binary)], check=True)

# group frames of the main router lost: probes, then a new connection (include/os/lvwr_uplink_group.h)
with tempfile.TemporaryDirectory(prefix='tomada-uplink-group-') as temp:
    binary = Path(temp) / 'uplink_group_test'
    run('uplink_group', ['gcc', '-std=gnu99', '-Wall', '-Wextra', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                         '-I', str(repo / 'ra305x_drivers/Jedi_7628/embedded/include'),
                         '-o', str(binary), str(repo / 'tools/uplink_group_test.c')], check=True)
    run('uplink_group', [str(binary)], check=True)
ug_rx = c_function(drv_source('tx_rx/wdev_rx.c'), 'VOID dev_rx_data_frm(')
assert ug_rx.index('lvwr_uplink_group_rx(') < ug_rx.index('rx_data_frm_announce('), 'group frames counted before anything above the driver sees them'
assert '!RX_BLK_TEST_FLAG(pRxBlk, fRX_CM))\n\t\tlvwr_uplink_group_rx(' in ug_rx, 'only decrypted frames count'
ug_monitor = c_function(up_apcli, 'VOID ApCliIfMonitor(')
assert 'lvwr_uplink_group_tick(' in ug_monitor and 'apcli_group_probe(' in ug_monitor and 'why = 3;' in ug_monitor
assert up_apcli.count('apcli_group_probe(') == 2 and 'apcli_group_probe' not in ug_rx, 'probes from the periodic check only'
ug_wpa = drv_source('common/cmm_wpa.c')
ug_parse = c_function(ug_wpa, 'BOOLEAN RTMPParseEapolKeyData(')
ug_install = ug_parse[ug_parse.index('else if ((pAd->chipCap.hif_type == HIF_MT) && IS_ENTRY_APCLI(pEntry))'):]
assert ug_install.index('not installed') < ug_install.index('return FALSE;') < ug_install.index('WPAInstallSharedKey(pAd,') < ug_install.index('of the main router installed'), 'no answer without the key of the router'
assert 'wpa: group key msg 1 dropped: invalid EAPOL length' in ug_wpa
ug_noise = re.search(r'var logNoise = /(.*)/;', source_of('websrc/web/maint.js')).group(1)
for line in ('wpa: group key 2 of the main router installed (renewal)', 'uplink: apcli0 dropped by the repeater: no group frame',
             'wpa: group key msg 1 dropped: invalid EAPOL length (client -1)'):
    assert not re.search(ug_noise, line), line
# the unit can switch the recovery off: the router tells the driver at start, and the driver then
# neither probes nor connects again. The router function, the command and the check as written
ug_lan = source_of('init/lan_start.c')
assert c_function(ug_lan, 'int Wireless_start()').count('wlan_uplink_rejoin();') == 1
assert re.search(r'\{"UplinkRejoin",\s*Set_UplinkRejoin_Proc\}', drv_source('ap/ap_cfg.c'))
ug_off = c_function(up_apcli, 'INT Set_UplinkRejoin_Proc(')
ug_gate = cut_between(ug_monitor, '\t\t\tif ((bForceBrocken == FALSE)\n\t\t\t\t&& !lvwr_upgroup_off', '\t\t\trssi = pMacEntry', 'group frames check')
with tempfile.TemporaryDirectory(prefix='tomada-uplink-rejoin-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_text(r"""
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "os/lvwr_uplink_group.h"
#define TRUE 1
#define FALSE 0
#define INT int
#define BOOLEAN unsigned char
#define RTMP_STRING char
#define OS_HZ 100
#define WPA 4
#define SECURED 1
#define Ndis802_11AuthModeWPA WPA
#define WPA_802_1X_PORT_SECURED SECURED
#define simple_strtol strtol
#define CFG_STR_MAX_SZ 255
#define CFG_WAN_UPLINK_REJOIN 27
typedef struct { struct { unsigned int Now32; } Mlme; } RTMP_ADAPTER;
static BOOLEAN lvwr_upgroup_off;
static const char *saved;
static char sent[64];
static void CFG_get_str(int id, char *v) { assert(id == CFG_WAN_UPLINK_REJOIN); strcpy(v, saved); }
static int ApScanRunning(RTMP_ADAPTER *pAd) { return 0; }
static struct lvwr_uplink_group lvwr_upgroup[1];
static int probes, rejoins;
static void apcli_group_probe(void) { probes++; }
#define apcli_group_probe(a, b, c) apcli_group_probe()
""" + ug_off + r"""
static int wlan_drv_set(const char *ifn, const char *cmd)
{
	assert(!strcmp(ifn, "ra0") && !strncmp(cmd, "UplinkRejoin=", 13));
	strcpy(sent, cmd);
	return Set_UplinkRejoin_Proc(NULL, (char *)cmd + 13) == TRUE ? 0 : -1;
}
""" + c_function(ug_lan, 'static void wlan_uplink_rejoin(void)') + r"""
static void check(RTMP_ADAPTER *pAd)
{
	struct { int AuthMode; } mac = {WPA}, *pMacEntry = &mac;
	struct { int PortSecured; } tr = {SECURED}, *tr_entry = &tr;
	struct { unsigned int ApCliLinkUpTime; struct { unsigned char if_addr[6]; } wdev; } apcli = {0}, *pApCliEntry = &apcli;
	BOOLEAN bForceBrocken = FALSE;
	int why = 0, index = 0;
""" + ug_gate + r"""
	if (bForceBrocken) { assert(why == 3); rejoins++; }
}
/* 20 minutes of a main router that answers in unicast and never sends a group frame back */
static void run(const char *value, const char *want, int on)
{
	RTMP_ADAPTER ad = {{0}};
	unsigned int s;

	saved = value;
	wlan_uplink_rejoin();
	assert(!strcmp(sent, want));
	memset(lvwr_upgroup, 0, sizeof(lvwr_upgroup));
	probes = rejoins = 0;
	for (s = 1; s <= 1200; s++) {
		ad.Mlme.Now32 = s * OS_HZ;
		lvwr_uplink_group_rx(&lvwr_upgroup[0], 0);
		check(&ad);
	}
	assert(on ? probes >= 6 && rejoins == 1 : !probes && !rejoins);
}
int main(void)
{
	run("", "UplinkRejoin=1", 1);
	run("0", "UplinkRejoin=0", 0);
	run("1", "UplinkRejoin=1", 1);
	return 0;
}
""")
    run('uplink_group', ['gcc', '-std=gnu99', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                         '-I', str(repo / 'ra305x_drivers/Jedi_7628/embedded/include'), str(cfile), '-o', str(binary)], check=True)
    run('uplink_group', [str(binary)], check=True)
print('PASS: uplink reconnection switched off: no probe, no new connection')
# the fault simulator is compiled only on request: nothing of it is left in the normal build
def without_grp_sim(text):
    return re.sub(r'^#if(?:def LVWR_GRP_SIM| defined\(LVWR_GRP_SIM\)[^\n]*)\n.*?^#endif /\* LVWR_GRP_SIM[^\n]*\n', '', text, flags=re.M | re.S)
for ug_file in ('hw_ctrl/cmm_asic_mt.c', 'embedded/os/ecos/ap_ioctl.c'):
    ug_text = (repo / 'ra305x_drivers/Jedi_7628' / ug_file).read_bytes().decode('latin1')
    assert 'grp_sim' in ug_text and 'grp_sim' not in without_grp_sim(ug_text), ug_file
ug_sim = (repo / 'ra305x_drivers/Jedi_7628/hw_ctrl/cmm_asic_mt.c').read_bytes().decode('latin1')
ug_sim = ug_sim[ug_sim.index('VOID lvwr_grp_sim('):]
assert ug_sim.index('CmdProcAddRemoveKey(') < ug_sim.index('lvwr_upkey_forget(APCLI_MCAST_WCID);'), 'the right key is written again'
assert re.findall(r'diag_printf\("[^\n]*', ug_sim) and 'Key[' not in ''.join(re.findall(r'diag_printf\([^;]*;', ug_sim)), 'no key printed'
ug_make = drv_source('os/ecos/Makefile')
assert re.findall(r'^.*-DLVWR_GRP_SIM.*$', ug_make, re.M) == ['EXTRA_CFLAGS += -DLVWR_GRP_SIM'] and 'ifeq ($(LVWR_GRP_SIM),1)\nEXTRA_CFLAGS += -DLVWR_GRP_SIM\nendif' in ug_make
ug_root = repo / 'ra305x_drivers/Jedi_7628'
for f in [*ug_root.rglob('*.h'), *ug_root.rglob('*.mk'), *ug_root.rglob('Makefile*'), repo / '_misc/tools/build.sh']:
    if f.is_file():
        assert not re.search(r'#\s*define\s+LVWR_GRP_SIM\b|^\s*(export\s+)?LVWR_GRP_SIM\s*[:?+]?=', f.read_text(encoding='latin1'), re.M), f'simulator switched on in {f}'
print('PASS: group frames of the main router (probes, new connection with brake, key install result and log lines, simulator off)')

# repeated (re)association requests (include/os/lvwr_assoc_dup.h)
with tempfile.TemporaryDirectory(prefix='tomada-assoc-dup-') as temp:
    binary = Path(temp) / 'assoc_dup_test'
    run('assoc_dup', ['gcc', '-std=gnu99', '-Wall', '-Wextra', '-fsanitize=address,undefined',
                      '-I', str(repo / 'ra305x_drivers/Jedi_7628/embedded/include'),
                      '-o', str(binary), str(repo / 'tools/assoc_dup_test.c')], check=True)
    run('assoc_dup', [str(binary)], check=True)
dup_assoc = drv_src('ap/ap_assoc.c')
# the function has braces in the first column: cut at the next one
dup_req = cut_between(dup_assoc, 'VOID ap_cmm_peer_assoc_req_action(', '\nVOID APPeerAssocReqAction(RTMP_ADAPTER', 'association request')
# the decision comes before every change of state, and a copy leaves without any
dup_at = dup_req.index('lvwr_assoc_dup_check(')
for change in ('pEntry->GTKState = ', 'AsicRemovePairwiseKeyEntry(', 'tr_entry->ps_state = ',
               'pEntry->RateLen = ', 'RTMPSetSupportMCS(', 'APBuildAssociation(', 'MiniportMMRequest('):
    assert dup_at < dup_req.index(change), change
assert 'if (Verdict == LVWR_ASSOC_DUP)\n\t\tgoto LabelOK;' in dup_req
# the driver guards that the host test sets by hand, compared without the layout
def squeezed(text):
    return ' '.join(text.split())

dup_joined = squeezed(c_function(dup_assoc, 'static int lvwr_assoc_joined('))
for guard in ('if (!IS_ENTRY_CLIENT(pEntry) || (pEntry->Sst != SST_ASSOC) || (ie_list->RSNIE_Len == 0)) return 0;',
              'if ((pEntry->AuthMode != Ndis802_11AuthModeWPAPSK) && (pEntry->AuthMode != Ndis802_11AuthModeWPA2PSK)) return 0;',
              'if (wdev->IEEE8021X) return 0;',
              'if (pEntry->bWscCapable || ie_list->bWscCapable) return 0;',
              'return MAC_ADDR_EQUAL(pHdr->Addr1, wdev->bssid); }'):
    assert guard in dup_joined, guard
assert ('lvwr_assoc_joined(pEntry, wdev, pHdr, ie_list), '
        '(tr_entry->PortSecured != WPA_802_1X_PORT_SECURED) && '
        '(pEntry->WpaState >= AS_INITPSK) && '
        '(pEntry->WpaState <= AS_PTKSTART));') in squeezed(dup_req), 'waiting for message 2'
# a repeated response leaves the WPS state of the full request
assert 'if (Verdict == LVWR_ASSOC_FULL) { /* since sta has been left' in squeezed(dup_req)
assert 'if((Verdict == LVWR_ASSOC_FULL) && pEntry->Aid != 0 &&' in dup_req
assert dup_req.index('lvwr_assoc_msg1_again(pEntry, Verdict);\n\t\tgoto LabelOK;') \
    < dup_req.index('lvwr_assoc_dup_full(') < dup_req.index('IAPP_L2_Update_Frame_Send(')
# every Authentication forgets the request; a reused entry is zeroed with the whole structure
dup_auth = drv_src('ap/ap_auth.c')
for name in ('static VOID APPeerAuthReqAtIdleAction(', 'static VOID APPeerAuthConfirmAction('):
    assert 'lvwr_assoc_dup_forget(&pEntry->AssocDup);' in c_function(dup_auth, name), name
dup_reset = c_function(drv_src('mgmt/mgmt_entrytb.c'), 'static INT mac_entry_reset(')
assert 'NdisZeroMemory(pEntry, sizeof(MAC_TABLE_ENTRY));' in dup_reset
# message 1 after a repeated response: same handshake, the retry counter is not touched
dup_wpa = drv_src('common/cmm_wpa.c')
dup_exec = c_function(dup_wpa, 'VOID EnqueueStartForPSKExec(')
assert 'ReTryCounter++' not in dup_exec and 'ReTryCounter =' not in dup_exec
assert ('if ((pEntry) && IS_ENTRY_CLIENT(pEntry) && (pEntry->WpaState == AS_PTKSTART) && '
        '(pEntry->EnqueueEapolStartTimerRunning == LVWR_EAPOL_START_AGAIN)) { '
        'PRTMP_ADAPTER pAd = (PRTMP_ADAPTER)pEntry->pAd; '
        'if (pAd->MacTab.tr_entry[pEntry->wcid].PortSecured != WPA_802_1X_PORT_SECURED) '
        'WPAStart4WayHS(pAd, pEntry, (pEntry->ReTryCounter >= PEER_MSG1_RETRY_TIMER_CTR + 3) ? '
        'PEER_MSG3_RETRY_EXEC_INTV : PEER_MSG1_RETRY_EXEC_INTV); } '
        'else if ((pEntry) && IS_ENTRY_CLIENT(pEntry) && (pEntry->WpaState < AS_PTKSTART))') in squeezed(dup_exec), 'message 1 again'
# the handshake restarted meanwhile: the pending repetition starts it
assert re.search(r'case LVWR_EAPOL_START_AGAIN:[^\n]*\n\s*case EAPOL_START_PSK:', dup_exec)
assert '(pEntry->EnqueueEapolStartTimerRunning == LVWR_EAPOL_START_AGAIN)) &&' in c_function(dup_wpa, 'VOID WPAStart4WayHS(')
dup_values = re.findall(r'#define EAPOL_START_\w+\s+(\d+)', drv_src('include/wpa_cmm.h'))
dup_again = re.search(r'#define LVWR_EAPOL_START_AGAIN\s+(\d+)', drv_src('include/os/lvwr_assoc_dup.h')).group(1)
assert dup_values and dup_again not in dup_values
print('PASS: repeated association requests do not restart a running handshake')

# switches: each overridable, defaults = release behaviour (F1 on, diagnostics off, injector off)
txd_h = drv_src('include/os/lvwr_txd_diag.h')
for name, value in (('LVWR_CLUSTER_INVALIDATE', 1), ('LVWR_TXD_DIAG', 0), ('LVWR_STALE_INJECT', 0)):
    assert f'#ifndef {name}\n#define {name} {value}\n#endif' in txd_h, name
rt_config_h = drv_src('include/rt_config.h')
assert rt_config_h.index('#include "os/lvwr_txd_diag.h"') > rt_config_h.index('#include "rt_os_net.h"')

pool_src = drv_src('os/ecos/rt_rbus_pci_util.c')
# F1: the whole cluster, through the cached alias, after MCLGET succeeded, invalidate only, then sync
alloc = c_function(pool_src, 'static PUCHAR RTMP_MemPool_AllocEx (')
assert alloc.index('MCLGET(pMBuf, M_DONTWAIT);') < alloc.index('m_freem(pMBuf);') < alloc.index('#if LVWR_CLUSTER_INVALIDATE') < alloc.index('HAL_DCACHE_INVALIDATE(pMBuf->m_ext.ext_buf, pMBuf->m_ext.ext_size);') < alloc.index('asm volatile ("sync"') < alloc.rindex('pMBuf->m_len = 0;')
assert 'HAL_DCACHE_FLUSH' not in alloc and 'HAL_DCACHE_STORE' not in alloc, 'F1 invalidates, it never writes back'
# D2 and D4 run before F1 (so they see the cluster as the previous owner left it)
assert alloc.index('lvwr_cluster_diag(pMBuf, Length, Alloc2);') < alloc.index('HAL_DCACHE_INVALIDATE(')
assert 'return RTMP_MemPool_AllocEx(pAd, Length, Type, FALSE);' in c_function(pool_src, 'PUCHAR RTMP_MemPool_Alloc (')
alloc2 = c_function(pool_src, 'NDIS_STATUS RTMPAllocateNdisPacket2(')
assert 'MemPool_TYPE_MBUF, TRUE);' in alloc2 and 'lvwr_count_mm(pData, DataLen);' in alloc2 and alloc2.index('LVWR_STAT_MMFAIL();') < alloc2.rindex('return NDIS_STATUS_FAILURE;')
assert pool_src.count('RTMP_MemPool_AllocEx(') == 2 and 'RTMP_MemPool_Alloc(pAd, (HeaderLen + DataLen  + LEN_CCMP_HDR + LEN_CCMP_MIC), MemPool_TYPE_MBUF)' in pool_src, 'other allocators keep calling the wrapper'
# the old narrow invalidates are still there (redundant with F1, harmless without it)
assert pool_src.count('HAL_DCACHE_INVALIDATE(mtod(pPacket->pDataMBuf, PUCHAR)') == 4
# D1: both hit operations tried with the uncached address, interrupts off, whole lines of an aligned buffer
selftest = c_function(pool_src, 'static void lvwr_cache_selftest(void)')
assert 'HAL_DCACHE_FLUSH(u, 32);' in selftest and 'HAL_DCACHE_INVALIDATE(u + 8, 32);' in selftest
assert selftest.index('HAL_DISABLE_INTERRUPTS(irq);') < selftest.index('HAL_DCACHE_FLUSH(u, 32);') < selftest.index('HAL_RESTORE_INTERRUPTS(irq);')
assert 'static UINT32 lvwr_selftest_buf[16] __attribute__((aligned(32)));' in pool_src
assert 'selftest' not in c_function(pool_src, 'static void lvwr_cluster_diag(')
summary_fn = c_function(pool_src, 'static void lvwr_summary(UINT32 now)')
assert 'static int selftest_done;' in summary_fn and summary_fn.index('if (!lvwr_summary_due(level, now, last))') < summary_fn.index('last = now;') < summary_fn.index('!selftest_done') < summary_fn.index('lvwr_cache_selftest();') < summary_fn.index('diag_printf("lvwr: txd diag: bar='), 'D1 selftest printed once, before the first summary at level trace, not at boot'
# D3: 32-byte entries, aligned table; snapshot after the frame is complete, check before the driver check
assert 'typedef char lvwr_txd_snap_size_check[(sizeof(struct lvwr_snap_ent) == 32) ? 1 : -1];' in pool_src
assert 'static struct lvwr_snap_ent lvwr_snap[NUM_OF_TX_RING + 1][LVWR_CELLS] __attribute__((aligned(32)));' in pool_src
pci_src = drv_src('common/cmm_data_pci.c')
tx_ring = c_function(pci_src, 'NDIS_STATUS MlmeHardTransmitTxRing(')
assert tx_ring.index('write_tmac_info(pAd, tmac_info, &mac_info, transmit);') < tx_ring.index('PCI_MAP_SINGLE(pAd, frm_buf, frm_len, 0') < tx_ring.index('LVWR_TXD_SNAP(QueIdx, SwIdx, frm_buf, tx_hw_hdr_len, ') < tx_ring.index('pTxD->LastSec0 = 1;')
assert tx_ring.count('LVWR_STAT_MMFAIL();') == 2
kick = c_function(pci_src, 'int RtmpPCIMgmtKickOut(')
assert kick.index('PCI_MAP_SINGLE(pAd, frm_buf, pkt_len, 0') < kick.index('if (QueIdx != Q_IDX_BCN)') < kick.index('LVWR_TXD_SNAP(LVWR_RING_MGMT, SwIdx, frm_buf, pAd->chipCap.tx_hw_hdr_len, ')
done = c_function(pci_src, 'BOOLEAN RTMPFreeTXDUponTxDmaDone(')
assert done.count('LVWR_TXD_DONE(') == 1 and 'if (QueIdx < NUM_OF_TX_RING)\n\t\t\tLVWR_TXD_DONE(QueIdx, pTxRing->TxSwFreeIdx, pTxD->SDPtr0);' in done
assert done.index('NICUpdateFifoStaCounters') < done.index('LVWR_TXD_DONE(') < done.index('RTMPFreeTXDUponTxDmaDone <4>')
mgmt_done = c_function(pci_src, 'VOID RTMPHandleMgmtRingDmaDoneInterrupt(')
assert mgmt_done.index('LVWR_TXD_DONE(LVWR_RING_MGMT, pMgmtRing->TxSwFreeIdx, pTxD->SDPtr0);') < mgmt_done.index('RTMPHandleMgmtRingDmaDoneInterrupt <4>')
# D5: BAR sources, one call each
for rel, call in (('mcu/andes_mt.c', 'LVWR_STAT_BAR(0);\n   SendRefreshBAR(ad, pEntry);'),
                  ('common/ral_ps.c', 'LVWR_STAT_BAR(1);\n\t\t\tSendRefreshBAR(pAd, pEntry);'),
                  ('common/ba_action.c', 'LVWR_STAT_BAR(2);\n        SendRefreshBAR(pAd, pEntry);')):
    assert drv_src(rel).count(call) == 1, rel
# D4 and D6: when a frame of RTMPAllocateNdisPacket2 is freed (frame at offset 2000 of its cluster), before the cluster goes back
free_pkt = c_function(pool_src, 'VOID RTMPFreeNdisPacket(')
assert free_pkt.index('lvwr_mm_free(pPkt);') < free_pkt.index('RTMP_MemPool_Free(pAd, (PUCHAR) pPkt->pDataMBuf')
mmfree = c_function(pool_src, 'static void lvwr_mm_free(PECOS_PKT_BUFFER pPkt)')
assert 'LVWR_MM_OFF' in mmfree and mmfree.index('lvwr_poison_set(m);') < mmfree.index('lvwr_stale_inject(m);')
assert '#define LVWR_MM_OFF\t\t2000' in pool_src and 'pPacket->pDataPtr += 2000;' in alloc2
inject = c_function(pool_src, 'static void lvwr_stale_inject(struct mbuf *m)')
assert 'm->m_ext.ext_buf + LVWR_LINE0_OFF' in inject and 'CYGARC_UNCACHED' not in inject and 'HAL_DCACHE' not in inject, 'the injected line is dirty in the cache and never written back'
poison = c_function(pool_src, 'static void lvwr_poison_set(struct mbuf *m)')
assert 'CYGARC_UNCACHED_ADDRESS' in poison and 'HAL_DCACHE' not in poison
# every message is rate limited (or printed once / once in 5 minutes), in English, and not hidden by the page's noise filter
for sig in ('static void lvwr_stale_probe(', 'static void lvwr_poison_check(', 'void lvwr_txd_done('):
    fn = c_function(pool_src, sig)
    assert fn.index('lvwr_rl_ok(') < fn.index('diag_printf("lvwr: '), sig
assert 'if (!lvwr_summary_due(level, now, last))\n\t\treturn;' in c_function(pool_src, 'static void lvwr_summary(UINT32 now)')
maint_js = source_of('websrc/web/maint.js')
noise = re.compile(re.search(r'var logNoise = /(.*)/;', maint_js).group(1))
block = pool_src[pool_src.index('LV-WR01M 3.6.20: cache coherency'):pool_src.index('static PUCHAR RTMP_MemPool_AllocEx (')]
msgs = re.findall(r'diag_printf\("((?:[^"\\]|\\.)*)"', block)
assert len(msgs) == 12 and all(m.startswith('lvwr: ') for m in msgs), msgs
assert not any(noise.search(m) for m in msgs), 'the page must not hide the lvwr: lines'
assert all(len(m) < 200 for m in msgs)
print('PASS: 3.6.20 TX buffer cache coherency (F1 whole-cluster invalidate after MCLGET, D1 KSEG1 self-test, D2 stale probe, D3 TXD guard, D4 poison, D5 counters, D1-D5 compiled only with LVWR_TXD_DIAG, D6 injector off; helpers tested on the host)')

# the diagnostics stay available behind the switch, turned on by the diagnostic build
assert '#if LVWR_TXD_DIAG\nextern volatile unsigned int lvwr_txd_log;' in txd_h and '\n#if LVWR_TXD_DIAG\n#define LVWR_PAGES' in pool_src
build_sh = (repo / '_misc/tools/build.sh').read_text()
assert "sed -i 's/^#define LVWR_TXD_DIAG 0$/#define LVWR_TXD_DIAG 1/'" in build_sh and "grep -q '^#define LVWR_TXD_DIAG 1$'" in build_sh
assert build_sh.index('python3 tools/test_wifi_ui.py') < build_sh.index("sed -i 's/^#define LVWR_TXD_DIAG 0$") < build_sh.index('make kernel'), 'tests run on the committed tree, then the switch'
assert 'SUFFIX=_diag' in build_sh and '"$RUN_OUT/xrouter_$SHORT$SUFFIX.elf"' in build_sh

# 3.6.21: runtime log level of the diagnostics ("iwpriv ra0 set TxdLog=N"), default info, D2 and D4 only at trace
# (parser, gating of each output and the summary interval are tested on the host above, in tools/txd_diag_test.c)
for name, value in (('LVWR_LOG_OFF', 0), ('LVWR_LOG_ERROR', 1), ('LVWR_LOG_INFO', 2), ('LVWR_LOG_TRACE', 3)):
    assert f'#define {name}\t\t{value}\t' in txd_h, name
assert '#define LVWR_LOG_DEFAULT\tLVWR_LOG_INFO\n' in txd_h
for name, level in (('CLOBBER', 'ERROR'), ('SUMMARY', 'INFO'), ('TYPES', 'TRACE'), ('SELFTEST', 'TRACE'), ('PROBE', 'TRACE')):
    assert re.search(r'#define LVWR_LOG_NEED_%s\s+LVWR_LOG_%s\t' % (name, level), txd_h), name
assert '#define LVWR_SUMMARY_TICKS_INFO\t\t360000\t' in txd_h and '#define LVWR_SUMMARY_TICKS_TRACE\t30000\t' in txd_h
assert 'LVWR_SUMMARY_TICKS\t' not in pool_src, 'the 5 minute constant moved to the header'
assert 'volatile unsigned int lvwr_txd_log = LVWR_LOG_DEFAULT;' in pool_src and 'extern volatile unsigned int lvwr_txd_log;' in txd_h
assert 'INT Set_TxdLog_Proc(RTMP_ADAPTER *pAd, RTMP_STRING *arg);' in txd_h
# the setting is not saved: no configuration key
assert not re.search(r'TxdLog|txd_log', source_of('include/cfg_id.h') + source_of('cfg/cfg_data.c') + source_of('config/ap_router/outline/profile.txt'))
# private set parameter of the driver, next to "Debug" (not tied to RTDebugLevel), only when the diagnostics are compiled
ap_cfg = drv_src('ap/ap_cfg.c')
assert '#if LVWR_TXD_DIAG\n\t{"TxdLog",\t\t\t\t\tSet_TxdLog_Proc},\n#endif /* LVWR_TXD_DIAG */\n#ifdef DBG\n\t{"Debug",' in ap_cfg
assert ap_cfg.count('Set_TxdLog_Proc') == 1
setproc = c_function(pool_src, 'INT Set_TxdLog_Proc(RTMP_ADAPTER *pAd, RTMP_STRING *arg)')
assert 'RTDebugLevel' not in setproc
assert setproc.index('lvwr_log_parse(arg, &level)') < setproc.index('return FALSE;') < setproc.index('memset(lvwr_poison_map, 0, sizeof(lvwr_poison_map));') < setproc.index('lvwr_txd_log = level;') < setproc.index('return TRUE;'), 'invalid value: level unchanged; poison map cleared when entering trace, before the level changes'
assert 'if (lvwr_log_enters_probe(lvwr_txd_log, level))\n\t\t\tmemset(lvwr_poison_map' in setproc
assert setproc.index('if (!lvwr_log_is_show(arg)) {') < setproc.index('lvwr_log_parse(arg, &level)') < setproc.index('diag_printf("lvwr: txd log level %u (%s)'), 'empty value: no parse, no change, same answer line, returns TRUE'
assert setproc.count('return FALSE;') == 1 and 'unsigned int level = lvwr_txd_log;' in setproc
assert setproc.count('diag_printf(') == 2 and 'RTDebugLevel' not in pool_src
# D2 and D4 do not run at all below trace: no probe, no check, no poison written
cdiag = c_function(pool_src, 'static void lvwr_cluster_diag(struct mbuf *m, ULONG Length, BOOLEAN Alloc2)')
assert cdiag.index('if (!lvwr_log_at(lvwr_txd_log, LVWR_LOG_NEED_PROBE))\n\t\treturn;') < cdiag.index('lvwr_stale_probe(') < cdiag.index('lvwr_poison_check(')
assert 'lvwr_log_at(lvwr_txd_log, LVWR_LOG_NEED_PROBE)' not in c_function(pool_src, 'static void lvwr_stale_probe(')
assert '#if LVWR_TXD_DIAG\n\tif (lvwr_log_at(lvwr_txd_log, LVWR_LOG_NEED_PROBE))\n\t\tlvwr_poison_set(m);\n#endif' in mmfree
assert mmfree.index('lvwr_poison_set(m);') < mmfree.index('lvwr_stale_inject(m);'), 'the injector (compile switch) does not depend on the level'
# D3 snapshot, compare and counters at every level; the message from level error, rate limited as before
done_fn = c_function(pool_src, 'void lvwr_txd_done(unsigned int ring, unsigned int cell, unsigned int sdptr0)')
assert done_fn.index('lvwr_st_late++;') < done_fn.index('lvwr_word_mask(') < done_fn.index('lvwr_st_clobber++;') < done_fn.index('if (!lvwr_log_at(lvwr_txd_log, LVWR_LOG_NEED_CLOBBER))\n\t\treturn;') < done_fn.index('lvwr_rl_ok(&lvwr_rl_clobber') < done_fn.index('diag_printf("lvwr: TXD clobbered')
snapfn = c_function(pool_src, 'void lvwr_txd_snap(')
assert 'lvwr_txd_log' not in snapfn and 'lvwr_st_snaps++;' in snapfn
# summary: gated by the interval of the level, types line only at trace, selftest only at trace and once
summary_fn = c_function(pool_src, 'static void lvwr_summary(UINT32 now)')
assert 'if (lvwr_log_at(level, LVWR_LOG_NEED_SELFTEST) && !selftest_done) {' in summary_fn
assert summary_fn.index('diag_printf("lvwr: txd diag: bar=') < summary_fn.index('if (!lvwr_log_at(level, LVWR_LOG_NEED_TYPES))\n\t\treturn;') < summary_fn.index('diag_printf("lvwr: txd diag: frames by type/subtype')
assert 'snaps=%u level=%u inv=%d inj=%d\\n",' in summary_fn and 'stale=%s clobber=%u late=%u poison=%s' in summary_fn
assert summary_fn.index('if (lvwr_log_at(level, LVWR_LOG_NEED_PROBE)) {') < summary_fn.index('strcpy(st, "off");') < summary_fn.index('strcpy(po, "off");') < summary_fn.index('diag_printf("lvwr: txd diag: bar='), 'stale and poison print off when D2/D4 do not run'
assert 'LVWR_CLUSTER_INVALIDATE, LVWR_STALE_INJECT);' in summary_fn, 'compile switches in the summary'
# every message (including the two of the set command) stays visible in the page log
block = pool_src[pool_src.index('LV-WR01M 3.6.20: cache coherency'):pool_src.index('static PUCHAR RTMP_MemPool_AllocEx (')]
assert any(m.startswith('lvwr: txd log level ') for m in re.findall(r'diag_printf\("((?:[^"\\]|\\.)*)"', block))
assert re.search(r'SYS_INTERNEL_VER_STR\s+"3\.\d+\.\d+"', source_of('include/version.h'))
print('PASS: 3.6.21 TX diagnostics log level (TxdLog 0 off, 1 error, 2 info default, 3 trace; D2/D4 only at trace, D3 counts at every level, summary hourly at info and every 5 minutes at trace, parser and gating tested on the host)')
# BSP configuration (B82, B81): ethernet driver debug off, timeslice of 5 ticks
ecc = (repo / 'ra305x_ap_adv/ra305x_bsp/ra7628_bsp.ecc').read_text()
assert re.search(r'cdl_component CYGDBG_IO_ETH_DRIVERS_DEBUG \{[^}]*?\n    user_value 0\n', ecc), 'ethernet driver debug off'
assert re.search(r'cdl_option CYGNUM_KERNEL_SCHED_TIMESLICE_TICKS \{[^}]*?\n    user_value 5\n', ecc), 'timeslice 5 ticks'
print('PASS: BSP configuration (ethernet driver debug off, timeslice 5 ticks)')

# sockets and radio resets (init/health.c): supervision logic on the host, then where it is hooked
diag_src = source_of('init/health.c')
with tempfile.TemporaryDirectory(prefix='tomada-health-diag-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    impl = diag_src[diag_src.index('#define GROW_QUIET'):diag_src.index('/* time for log lines')]
    cfile.write_text((repo / 'tools/health_diag_test.c').read_text().replace('/* IMPLEMENTATION */', impl))
    run('health_diag', ['gcc', '-std=gnu99', '-Wall', f'-I{router}/include', str(cfile), '-o', str(binary)], check=True)
    run('health_diag', [str(binary)], check=True)
tick = c_function(diag_src, 'void health_tick(void)')
assert 'health_sockets(up);' in tick and 'health_radio(up);' in tick and 'health_nat();' in tick
# a RAM trial returns to the flash firmware (init/health.c) and the NAT counters it logs
with tempfile.TemporaryDirectory(prefix='tomada-health-trial-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    impl = (diag_src[diag_src.index('#define RAM_TRIAL_S'):diag_src.index('static void health_uplink(')]
            + c_function(diag_src, 'static void health_uplink(') + '\n'
            + c_function(source_of('ipfilter/ip_nat.c'), 'void nat_usage('))
    cfile.write_text((repo / 'tools/health_trial_test.c').read_text().replace('/* IMPLEMENTATION */', impl))
    run('health_trial', ['gcc', '-std=gnu99', '-Wall', f'-I{router}/include', str(cfile), '-o', str(binary)], check=True)
    run('health_trial', [str(binary)], check=True)
# the registers of a crash are stored before anything that can fault again, and shown
var_misc = (repo / 'packages/hal/mips/mips32/v3_0/src/var_misc.c').read_text(encoding='latin1')
dump = var_misc[var_misc.index('void hal_mips_exception_dump('):]
assert dump.index('restart_crash_save(except_num, preg->pc, preg->d[31], preg->cause, preg->badvr);') < dump.index('diag_printf('), 'crash record written first'
assert 'restart_crash_last(&c)' in source_of('init/main.c') and source_of('websrc/cgi/cgi_v2/cgi_api.c').count('wifi_ui_crash_json(req);') == 2, 'crash record in the log and in both state answers'
assert 'crashText(state.crash)' in source_of('websrc/web/index.js'), 'the page shows the crash next to the last restart'
# the new log lines are not hidden by the page filter
noise = re.search(r'var logNoise = /(.*)/;', source_of('websrc/web/maint.js')).group(1)
for line in ('health: NAT sessions 1 in use, 2 max, 3 refused', 'health: beacon flushes +2 (net1 0, net2 2, total 2)', 'event: NAT sessions refused: 1 (1 since start), 2 in use', 'crash record: except 4 pc 80001234 ra 80001234 cause 00000010 badvaddr 00000001'):
    assert not re.search(noise, line), 'hidden by logNoise: ' + line
print('PASS: crash record hooks and new log lines visible on the page')
assert 'health_radio_json(radio, sizeof(radio));' in source_of('websrc/cgi/cgi_v2/cgi_api.c')
assert 'cyg_thread_delay(5);' in source_of('httpd/src/httpd.c').split('if (conn_fd  == -1) {')[1][:250], 'a failing accept does not spin'
drv = repo / 'ra305x_drivers/Jedi_7628/embedded'
pse = (drv / 'common/cmm_mac_pci.c').read_text(encoding='latin1')
assert pse.count('PSEResetRunCount++;') == 1 and pse.index('VOID PSEResetAndRecovery(') < pse.index('PSEResetRunCount++;'), 'every PSE reset is counted'
getter = c_function((drv / 'os/ecos/ap_ioctl.c').read_text(encoding='latin1'), 'int wifi_ui_get_radio(void *dev, struct wifi_ui_radio *r)')
assert 'printf' not in getter and 'bcn_recovery_num' in getter
print('PASS: socket and radio diagnostics hooked (health round, status JSON, PSE reset counter, accept failure delay)')

dma_reset = c_function(pse, 'static VOID RadioResetAndRecovery(RTMP_ADAPTER *pAd, BOOLEAN PseReset)\n{')
bcn_loop = dma_reset[dma_reset.index('for (apidx = 0; apidx < pAd->ApCfg.BssidNum && apidx < HW_BEACON_MAX_NUM; apidx++)'):dma_reset.index('RTMP_IRQ_UNLOCK(&pAd->BcnRingLock')]
assert dma_reset.index('RTMP_IRQ_LOCK(&pAd->BcnRingLock') < dma_reset.index('for (apidx') < dma_reset.index('RTMPRingCleanUp(pAd, QID_BCN)')
assert re.findall(r'bcn_state == (\w+)', bcn_loop) == ['BCN_TX_WRITE_TO_DMA', 'BCN_TX_DMA_DONE'], 'stopped and unused BSS stay as they are'
assert 'apidx == MAIN_MBSSID ||' in bcn_loop and 'bcn_state = BCN_TX_IDLE;' in bcn_loop and 'bcn_not_idle_time = 0;' in bcn_loop

# blocked beacons (BW095): arbiter, rate of the flushes, order of the reset, log line
with tempfile.TemporaryDirectory(prefix='tomada-bcn-stall-') as temp:
    binary = Path(temp) / 'test'
    run('bcn_stall', ['gcc', '-std=gnu99', '-Wall', '-Wextra', f'-I{drv}/include/os', '-o', str(binary), str(repo / 'tools/bcn_stall_test.c')], check=True)
    run('bcn_stall', [str(binary)], check=True)
bs_hw = drv.parent / 'hw_ctrl'
bs_sync = c_function((bs_hw / 'cmm_asic_mt.c').read_text(encoding='latin1'), 'VOID MtAsicEnableBssSync(')
assert re.search(r'if\(BssSync\.BssOpMode==MT_BSS_MODE_AP\)\s*\{\s*Value &= \(~\(BIT30\)\);[^\n]*\n\s*Value \|= BIT31;', bs_sync), 'beacons contend with the other queues'
assert 'BssOpMode==BCNQ_OP_MODE_AP' not in bs_sync, 'BssOpMode is a MT_BSS_MODE_*'
bs_chip = (bs_hw / 'cmm_chip_mt.c').read_text(encoding='latin1')
bs_handler = c_function(bs_chip, 'VOID APCheckBcnQHandler(')
assert 'PSEResetAndRecovery' not in bs_handler and bs_handler.count('APBcnQAskReset(pAd);') == 2 and 'static int' not in bs_handler, 'the beacon handler only asks'
bs_healthy = c_function(bs_chip, 'VOID APBcnQHealthy(VOID)')
assert all(f'{name} = 0;' in bs_healthy for name in ('check_point_num', 'bcn0_dma_stuck', 'bcn0_txs_stuck'))
assert re.search(r'if \(bss_idx == MAIN_MBSSID\)\s+APBcnQHealthy\(\);', c_function((drv / 'tx_rx/txs.c').read_text(encoding='latin1'), 'INT32 BcnTxSHandler(')), 'counters of network 1 cleared when a beacon went out'
bs_monitor = c_function(bs_chip, 'static BOOLEAN MonitorBcnStall(')
assert 'return lvwr_bcn_stall_blocked(&bcn_stall, (UINT32)cyg_current_time());' in c_function(bs_chip, 'INT lvwr_bcn_stall_state('), 'a stall nobody measures any more is not reported'
assert 'apidx < pAd->ApCfg.BssidNum' in bs_monitor and 'lvwr_bcn_stall_tick(&bcn_stall, Flushes, Asked,' in bs_monitor
assert all(name in bs_monitor for name in ('SCH_DBG_1', 'ARB_SCR', 'TxErrTimes', 'TxRxErrTimes', 'TxRxErrButNotRecTimes'))
assert 'MonitorBcnStall(pAd)' in c_function(bs_chip, 'VOID PSEWatchDog(')
bs_steps = ('NdisAcquireSpinLock(&pAd->IndirectUpdateLock)', 'RTMP_ASIC_INTERRUPT_DISABLE(pAd)', 'AsicDisableSync(pAd)', 'AsicSetMacTxRx(pAd, ASIC_MAC_TXRX, FALSE)',
         'RT28XXDMADisable(pAd)', 'AsicWaitPDMAIdle(pAd, 10, 1000)', '~(TX_R_E_1 | TX_R_E_2 | TX_R_E_1_S | TX_R_E_2_S)', 'Value |= TX_R_E_1;',
         'Value |= SW_RST;', 'RTMPRingCleanUp(pAd, QID_RX)', 'Value | SCH_REG4_RESET', 'Value & ~SCH_REG4_RESET', 'PSECoreReset(pAd)', 'AsicSetMacTxRx(pAd, ASIC_MAC_TXRX, TRUE)',
         'AsicEnableBssSync(pAd', 'mbss_cr_restore(pAd)', 'RT28XXDMAEnable(pAd)', 'RTMP_ASIC_INTERRUPT_ENABLE(pAd)', 'NdisReleaseSpinLock(&pAd->IndirectUpdateLock)')
bs_at = [dma_reset.index(step) for step in bs_steps]
assert bs_at == sorted(bs_at) and 'return' not in dma_reset, 'order of the radio reset, always up to the restart'
bs_core = c_function(pse, 'static VOID PSECoreReset(RTMP_ADAPTER *pAd)\n{')
assert bs_core.index('Value &= ~(1 << 1);') < bs_core.index('Value |= (1 << 0);') < bs_core.index('PSEResetFailCount++;') < bs_core.index('Value &= ~(1 << 0);'), 'stale done bit cleared, failed request withdrawn'
bs_mbss = (drv / 'ap/ap_mbss.c').read_text(encoding='latin1')
assert 'bBcnSntReq == TRUE' in c_function(bs_mbss, 'VOID mbss_cr_restore(') and bs_mbss.count('mbss_cr_write(pAd, BssId);') == 2
assert 'r->bcn_stall = lvwr_bcn_stall_state(&r->stall_resets);' in getter
assert not re.search(noise, 'beacon stall: 31 flushes, PSE pages used 202, ARB_SCR b0000001, TxErr 1, TxRxErr 2, NotRec 3, resets 1 (0 without effect)'), 'hidden by logNoise'
# second log line: read only, and the clear-on-read beacon counter has one reader
bs_data = c_function(bs_chip, 'static VOID DumpBcnStallData(')
assert 'IO_WRITE32' not in bs_data and 'DumpBcnStallData(pAd, Sent - mark.old_tx, Now - mark.old_at, Nets);' in bs_monitor
assert all(name in bs_data for name in ('bcn_recovery_num', 'ed_stat[Last]', 'ed_silent_cnt', 'ed_trigger_cnt', '0x0618', '0x0634', 'MtAsicGetThemalSensor(pAd, 0)', 'TMAC_DBGR0', 'ARB_BCNQCR0', 'MT_WPDMA_GLO_CFG', 'FC_FFC'))
assert not re.search(noise, 'beacon stall data: flushes 36/900, beacons 600 of 1172 in 60 s, ed_chk 1 time 1 rssi -60 silent 3 trigger 0, 10618 d7c87d0f, 10634 00000001, temp 55, TMAC 00020000, BCNQ 00000003, DMA 000052f5, FFC 00ca01be'), 'hidden by logNoise'
drv_root = drv.parent
msdr0 = [str(f.relative_to(drv_root)) for f in drv_root.rglob('*.c') if 'Copy of' not in f.name and re.search(r'IO_READ32\(pAd, MIB_MSDR0\b', f.read_text(encoding='latin1'))]
assert [Path(f).name for f in msdr0] == ['cmm_chip_mt.c'], msdr0
assert 'mac_val = lvwr_bcn_tx_count(pAd);' in (drv / 'common/cmm_info.c').read_text(encoding='latin1')
assert all(flag in bs_monitor for flag in ('bBcnSntReq', 'fRTMP_ADAPTER_BSS_SCAN_IN_PROGRESS', 'lvwr_bcn_stall_pause(&bcn_stall, Flushes, Now);'))
assert bs_monitor.index('Scan = lvwr_bcn_stall_scan(&bcn_stall,') < bs_monitor.index('if (!pAd->bcn_reset_en || !Nets || Scan)'), 'every round sees the scan flag'
assert 'lvwr_bcn_mark_reset(&mark, Sent, Now);' in bs_monitor and 'lvwr_bcn_mark_round(&mark, Sent, Now);' in bs_monitor
# the simulator is compiled only on request: nothing of it is left in the normal build
def without_sim(text):
    return re.sub(r'^#ifdef LVWR_BCN_SIM\n.*?^#endif /\* LVWR_BCN_SIM \*/\n', '', text, flags=re.M | re.S)
for bs_src in (bs_chip, (drv / 'os/ecos/ap_ioctl.c').read_text(encoding='latin1')):
    assert 'bcn_sim' in bs_src and 'bcn_sim' not in without_sim(bs_src) and 'BcnSim' not in without_sim(bs_src)
bs_make = (drv / 'os/ecos/Makefile').read_text(encoding='latin1')
assert re.findall(r'^.*-DLVWR_BCN_SIM.*$', bs_make, re.M) == ['EXTRA_CFLAGS += -DLVWR_BCN_SIM'] and 'ifeq ($(LVWR_BCN_SIM),1)\nEXTRA_CFLAGS += -DLVWR_BCN_SIM\nendif' in bs_make
for f in [*drv_root.rglob('*.h'), *drv_root.rglob('*.mk'), *drv_root.rglob('Makefile*'), *router.rglob('*.h'), *router.rglob('Makefile*'), *router.rglob('.config'), repo / '_misc/tools/build.sh']:
    if f.is_file():
        bs_text = f.read_text(encoding='latin1')
        assert not re.search(r'#\s*define\s+LVWR_BCN_SIM\b|^\s*(export\s+)?LVWR_BCN_SIM\s*[:?+]?=', bs_text, re.M), f'simulator switched on in {f}'
        assert f.parent == drv / 'os/ecos' or 'LVWR_BCN_SIM' not in bs_text, f
print('PASS: blocked beacons (arbiter, every network watched, order of the radio reset, log lines, one reader of the beacon counter, simulator off)')
print('PASS: a DMA reset frees the beacon of every BSS')

# the device smoke script (_misc/tools/smoke.py) against a fake device
run('smoke', [sys.executable, str(repo / 'tools/smoke_test.py')], check=True, timeout=120)
# device proxy of the tests, flash backup, image size check (BS119, BS120, BS122)
run('devproxy', [sys.executable, str(repo / 'tools/devproxy_test.py')], check=True, timeout=120)
run('dump', [sys.executable, str(repo / 'tools/dump_test.py')], check=True, timeout=120)
run('image_check', [sys.executable, str(repo / 'tools/image_check_test.py')], check=True, timeout=120)
# forced colours: the selected choice of the Type control is told apart (IU099)
assert '@media (forced-colors:active){.seg input:checked+span{forced-color-adjust:none;background:Highlight;color:HighlightText;' in parts['index.css']

# "one MAC per client" uplink: the repeater entry of the unit's own address is not aged out (BW134)
with tempfile.TemporaryDirectory() as temp:
    binary = Path(temp) / 'rept_age_test'
    run('rept_age', ['gcc', '-std=gnu99', '-Wall', '-Wextra', f'-I{repo}/ra305x_drivers/Jedi_7628/embedded/include/os', '-o', str(binary), str(repo / 'tools/rept_age_test.c')], check=True)
    run('rept_age', [str(binary)], check=True)
rept_ap = (repo / 'ra305x_drivers/Jedi_7628/embedded/ap/ap.c').read_bytes().decode('latin1')
rept_apcli = (repo / 'ra305x_drivers/Jedi_7628/embedded/ap/ap_apcli.c').read_bytes().decode('latin1')
assert 'lvwr_rept_aged_out(pEntry->bReptEthCli, pEntry->ReptCliIdleCount, MAC_TABLE_AGEOUT_TIME,' in rept_ap
assert 'RepeaterCli[pEntry->MatchReptCliIdx].OriginalAddress,' in rept_ap and 'pAd->ApCfg.BridgeAddress))' in rept_ap
assert '>= MAC_TABLE_AGEOUT_TIME' not in rept_ap.split('if (pEntry->bReptCli)', 1)[1].split('ApCliRTMPSendNullFrame', 1)[0]
# the address compared is the LAN MAC of the unit, read at run time
assert re.search(r'CFG_get_mac\(0, mac\);\s*COPY_MAC_ADDR\(pAd->ApCfg\.BridgeAddress, mac\);', rept_apcli)
print('PASS: the age-out of the repeater entries spares the unit own address')

# "one MAC per client" uplink: an entry that did not connect to the main router is tried again
rept_retry_parts = ''.join(c_function(drv_source(f), s) for f, s in (
    ('ap/ap_repeater.c', 'REPEATER_CLIENT_ENTRY *RTMPLookupRepeaterCliEntry('), ('ap/ap_repeater.c', 'VOID RTMPInsertRepeaterEntry('),
    ('ap/ap_repeater.c', 'VOID RTMPRemoveRepeaterEntry('), ('ap/ap_repeater.c', 'VOID RTMPRepeaterRetryCheck('),
    ('ap/ap_repeater.c', 'VOID RTMPRepeaterRefused(')))
rept_ctrl = drv_source('ap/apcli_ctrl.c')
for name in ('ApCliCtrlProbeRspAction', 'ApCliCtrlAuthReqTimeoutAction', 'ApCliCtrlPeerDeAssocReqAction'):
    rept_retry_parts += c_function(rept_ctrl[rept_ctrl.rindex(f'static VOID {name}('):], f'static VOID {name}(')
# the part of ApCliLinkUp that marks an entry connected
rept_link_from = 'tr_tb_set_mcast_entry(pAd, APCLI_MCAST_WCID(ifIndex), pMacEntry->wdev);\n#endif /* MULTI_APCLI_SUPPORT */\n#ifdef MAC_REPEATER_SUPPORT\n'
rept_link_up = cut_between(drv_source('ap/ap_apcli.c'), rept_link_from, '\t\t\t\tpMacEntry->bReptCli = TRUE;', 'repeater entry marked connected')[len(rept_link_from):]
with tempfile.TemporaryDirectory(prefix='tomada-rept-retry-') as temp:
    cfile = Path(temp) / 'rept_retry_test.c'
    binary = Path(temp) / 'rept_retry_test'
    cfile.write_bytes((repo / 'tools/rept_retry_test.c').read_text().replace('/* IMPLEMENTATION */', rept_retry_parts)
                      .replace('/* LINK_UP */', rept_link_up).encode('latin1'))
    run('rept_retry', ['gcc', '-std=gnu99', '-Wall', '-Wno-pointer-sign', '-Wno-unused-but-set-variable', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', f'-I{drv}/include', str(cfile), '-o', str(binary)], check=True)
    run('rept_retry', [str(binary)], check=True)
# called every second, for an uplink that is switched on; the new attempts do not repeat the timeout lines
assert re.search(r'if \(\(pAd->ApCfg\.bMACRepeaterEn\) && \(pApCliEntry->Enable\)\)\s*\{(?:(?!#endif).)*\n\t\t\tRTMPRepeaterRetryCheck\(pAd, index\);\n\t\t\}\n#endif', monitor, re.S), 'new attempts of the repeater entries'
for rel in ('ap/apcli_auth.c', 'ap/apcli_assoc.c'):
    assert '(pRepeaterCliEntry->CliRetry ? DBG_LVL_TRACE : DBG_LVL_ERROR)' in drv_source(rel)

# "one MAC per client" uplink: 24 entries, their index never leaves the two tables
def drv_function(rel, signature):
    text = drv_source(rel)
    return c_function(text[text.rindex(signature):], signature)

rept_asic = (repo / 'ra305x_drivers/Jedi_7628/hw_ctrl/cmm_asic_mt.c').read_bytes().decode('latin1')
rept_asic = c_function(rept_asic, 'VOID MtAsicRemoveRepeaterEntry(') + c_function(rept_asic, 'void insert_repeater_root_entry(')
rept_index_parts = drv_function('ap/apcli_auth.c', 'static VOID ApCliAuthTimeoutExt(') + drv_function('ap/apcli_assoc.c', 'static VOID ApCliAssocTimeoutExt(')
for name in ('RTMPInsertRepeaterEntry', 'RTMPRemoveRepeaterEntry'):
    rept_index_parts += drv_function('ap/ap_repeater.c', f'VOID {name}(')
for name in ('ProbeRsp', 'AssocRsp', 'DisconnectReq', 'PeerDeAssocReq', 'DeAssoc', 'DeAuth'):
    rept_index_parts += drv_function('ap/apcli_ctrl.c', f'static VOID ApCliCtrl{name}Action(')
rept_wpa = re.findall(r'\n(\t+if \(CliIdx != 0xFF\)\n\t+\{\n\t+ifIndex = [^\n]+\n(?:[^\n{}]*\n)*?[^\n]*CliConnectState = 2;\n\t+\}\n)', drv_source('common/cmm_wpa.c'))
assert len(rept_wpa) == 2, 'the two places of cmm_wpa.c that mark a repeater entry connected, update the cut in tools/test_wifi_ui.py'
rept_frame = cut_between(drv_source('common/mlme.c'), '\tif (pAd->ApCfg.bMACRepeaterEn)\n\t{\n\t\tfor (CliIdx = 0; CliIdx < MAX_EXT_MAC_ADDR_SIZE; CliIdx++)',
                         '#endif /* MAC_REPEATER_SUPPORT */', 'repeater index of a received frame')
with tempfile.TemporaryDirectory(prefix='tomada-rept-index-') as temp:
    cfile = Path(temp) / 'rept_index_test.c'
    binary = Path(temp) / 'rept_index_test'
    code = (repo / 'tools/rept_index_test.c').read_text()
    for mark, part in (('ASIC', rept_asic), ('IMPLEMENTATION', rept_index_parts), ('WPA_PAIR', rept_wpa[0]), ('WPA_GROUP', rept_wpa[1]), ('FRAME', rept_frame)):
        assert code.count(f'\n/* {mark} */\n') == 1, mark
        code = code.replace(f'\n/* {mark} */\n', f'\n{part}\n')
    cfile.write_bytes(code.encode('latin1'))
    run('rept_index', ['gcc', '-std=gnu99', '-Wall', '-Wno-pointer-sign', '-Wno-unused-but-set-variable', '-Wno-unused-variable', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', f'-I{drv}/include', str(cfile), '-o', str(binary)], check=True)
    run('rept_index', [str(binary)], check=True)
# no file of the driver computes that index with another size (the "Copy of" files are not built)
rept_coded = 0
for path in sorted((repo / 'ra305x_drivers/Jedi_7628').rglob('*.c')):
    if path.name.startswith('Copy of'):
        continue
    for line in path.read_bytes().decode('latin1').split('\n'):
        decode = re.findall(r'-\s*64\s*\)\s*[/%]\s*(\w+)', line)
        encode = re.search(r'\b64\s*\+[^;]*(CliIdx|LinkIdx|\bindex\b)', line)
        if decode or encode:
            assert set(decode) <= {'MAX_EXT_MAC_ADDR_SIZE'} and (not encode or 'MAX_EXT_MAC_ADDR_SIZE' in line), f'{path.name}: {line.strip()}'
            rept_coded += 1
assert rept_coded > 80
print('PASS: every repeater index is computed with MAX_EXT_MAC_ADDR_SIZE')

# cable on the network of the Wi-Fi uplink, muted ports, phones that change port: bridge.c built whole
bridge_src = source_of('tcpip/sys/net/bridge.c')
with tempfile.TemporaryDirectory(prefix='tomada-bridge-') as temp:
    binary = Path(temp) / 'bridge_loop_test'
    # -w: the unused parts of the BSD file; -idirafter: its headers must not hide the host ones
    run('bridge_loop', ['gcc', '-std=gnu99', '-w', '-fcommon', '-DBRIDGE_HOST_TEST', f'-I{router}/tcpip/sys/net', '-idirafter', f'{router}/tcpip/include',
                        '-idirafter', f'{router}/include', '-o', str(binary), str(repo / 'tools/bridge_loop_test.c')], check=True)
    run('bridge_loop', [str(binary)], check=True)
bridge_in = c_function(bridge_src, 'bridge_in(struct ifnet *ifp, struct ether_header *eh)\n{')
assert '(eh->ether_dhost[0] & 1) &&' in bridge_in and bridge_in.count('bdg_own_echo(') == 1, 'unicast frames never reach the search for own addresses'
assert source_of('init/lan_start.c').count('net_extra_upstream_check();') == 1 and source_of('init/wan_start.c').count('net_extra_upstream_check();') == 1, 'network ranges compared at each address from the main router'

# 3.6.46: limit to the repeated group frames, on the received frames before the loop over the ports
assert ('if (src != NULL && (dst == BDG_BCAST || dst == BDG_MCAST) && bdg_mc_held(m0, &save_eh))'
        in bridge_src[bridge_src.index('\nforward:'):bridge_src.index('for (;;) {', bridge_src.index('\nforward:'))])
with tempfile.TemporaryDirectory(prefix='tomada-mcgate-') as temp:
    binary = Path(temp) / 'lvwr_mcgate_test'
    run('mcgate', ['gcc', '-std=gnu99', '-Wall', '-Wextra', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', f"-I{router / 'include'}", '-o', str(binary), str(repo / 'tools/lvwr_mcgate_test.c')], check=True)
    run('mcgate', [str(binary)], check=True)
assert '\\"net_mc_held\\":%lu' in source_of('websrc/cgi/cgi_v2/cgi_api.c')

# 3.6.47: who holds the clusters when the pool is nearly full, read inside the allocation
mbuf_h = source_of('tcpip/include/sys/mbuf.h')
alloc = mbuf_h[mbuf_h.index('#define\tMCLALLOC(p, how)'):mbuf_h.index('#define\tMCLGET(m, how)')]
assert re.search(r'm_clfree >= lvwr_bufsnap_trip\) \\\n\t+lvwr_bufsnap_alloc\(\);', alloc), 'cluster allocation trips the reading'
free = mbuf_h[mbuf_h.rindex('#define\tMCLFREE1(p)'):mbuf_h.rindex('#define\tMCLFREE(p)')]
assert re.search(r'm_clfree < lvwr_bufsnap_rearm\) \\\n\t+lvwr_bufsnap_release\(\);', free), 'cluster release ends the episode'
health_c = source_of('init/health.c')
assert 'health_bufsnap(dev, up);' in c_function(health_c, 'void health_tick(void)'), 'holders line printed by the supervision'
assert 'lvwr_bufsnap_start(health_bufsnap_take);' in health_c
take = c_function(health_c, 'static void health_bufsnap_take(')
assert 'diag_printf' not in take and 'wifi_ui_get_bufhold(snap_dev, &w)' in take, 'no printing inside an allocation'
with tempfile.TemporaryDirectory(prefix='tomada-bufsnap-') as temp:
    binary = Path(temp) / 'lvwr_bufsnap_test'
    # the real driver, Ethernet and supervision code, run over reduced structures
    for name, code in (
            ('struct', cut_between(source_of('include/wifi_clients.h'), 'struct wifi_ui_bufhold {', '\n};\n', 'bufsnap') + '\n};\n'),
            ('drv', c_function((repo / 'ra305x_drivers/Jedi_7628/embedded/os/ecos/ap_ioctl.c').read_text(errors='replace'), 'int wifi_ui_get_bufhold(')),
            ('eth', c_function((repo / 'ra305x_drivers/eth_ra305x/if_ra305x.c').read_text(errors='replace'), 'void lvwr_eth_get_bufhold(')),
            ('health', cut_between(health_c, 'extern void lvwr_bufsnap_start(', '/* network buffer peaks', 'bufsnap'))):
        (Path(temp) / f'bufsnap_{name}.inc').write_text(code)
    run('bufsnap', ['gcc', '-std=gnu99', '-Wall', '-Wextra', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', f"-I{router / 'include'}", f'-I{temp}', '-o', str(binary), str(repo / 'tools/lvwr_bufsnap_test.c')], check=True)
    run('bufsnap', [str(binary)], check=True)

# DNS relay: answers over 512 bytes
relay_lib = source_of('dnsmasq/src/dnsmasq_lib.c')
relay_loop = source_of('dnsmasq/src/dnsmasq.c')
with tempfile.TemporaryDirectory(prefix='tomada-dns-relay-') as temp:
    binary = Path(temp) / 'dnsmasq_reply_test'
    (Path(temp) / 'dnsmasq_parts.h').write_text('\n'.join(c_function(relay_lib, s) for s in (
        'static int msgParsename(', 'static unsigned char *msgFindanswerposition(', 'int dnsMasqtruncate(', 'DNSSERVER *dnsMasqprocessreply(')))
    (Path(temp) / 'dnsmasq_recv.h').write_text(cut_between(relay_loop, 'recv_len = recvfrom(dns_servers[i].fd', 'if (new_active_srv != NULL)', 'DNS relay answer'))
    (Path(temp) / 'dnsmasq_domain.h').write_text(c_function(relay_lib, 'static void get_localdomain('))
    run('dns_relay', ['gcc', '-std=gnu99', '-Wall', f'-I{temp}', '-o', str(binary), str(repo / 'tools/dnsmasq_reply_test.c')], check=True)
    run('dns_relay', [str(binary)], check=True)

# NAT application proxies (ipfilter/ip_*_pxy.c) with the real mbuf functions
alg_proxy = source_of('ipfilter/ip_proxy.c')
alg_mbuf = source_of('tcpip/sys/kern/uipc_mbuf.c')
with tempfile.TemporaryDirectory(prefix='tomada-nat-alg-') as temp:
    binary = Path(temp) / 'nat_alg_test'
    (Path(temp) / 'nat_alg_mbuf.h').write_text('\n'.join(c_function(alg_mbuf, s) for s in (
        'void\nm_adj(mp, req_len)', 'void\nm_copydata(m, off, len, cp)', 'void\nm_copyback(m0, off, len, cp)')))
    (Path(temp) / 'nat_alg_lib.h').write_text(c_function(source_of('lib/lib_util.c'), 'char *strnstr(const char *haystack')
        + c_function(source_of('ipfilter/urlfilter.c'), 'inline char* get_line(char *data, int *len)').replace('inline char*', 'uint8_t *').replace('char *data', 'uint8_t *data'))
    (Path(temp) / 'nat_alg_proxy.h').write_text('\n'.join(c_function(alg_proxy, s) for s in (
        'void aps_free(aps)', 'static int appr_fixseqack(fin, ip, aps, inc)', 'static int appr_slack(mb_t *m, ip_t *ip)', 'int appr_check(ip, fin, nat)', 'int appr_new(fin, nat, apr)')))
    (Path(temp) / 'nat_alg_frag.h').write_text(c_function(source_of('ipfilter/ip_frag.c'), 'void ipfr_forget(nat)'))
    run('nat_alg', ['gcc', '-std=gnu99', '-w', '-O1', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', f'-I{temp}', f'-I{router}/ipfilter',
                    '-o', str(binary), str(repo / 'tools/nat_alg_test.c')], check=True)
    run('nat_alg', [str(binary)], check=True)
assert 'if (IPL_EXTERN(ioctl)(IPL_LOGIPF, SIOCINAFR, &fr, O_RDWR, NULL) == ENOMEM)' in c_function(source_of('ipfilter/filcmd.c'), 'void FW_setrule('), 'a filter rule lost for lack of memory leaves a message'
assert 'char	packet[PACKETSZ+MAXDNAME+RRFIXEDSZ];' in relay_loop, 'size of the relay buffer, as in the test'

# console lists (ipnat -l, fw rule) with sessions and rules removed while they are printed
with tempfile.TemporaryDirectory(prefix='tomada-console-list-') as temp:
    binary = Path(temp) / 'console_list_test'
    ipnat_c, printnat_c, filcmd_c = (source_of('ipfilter/' + f) for f in ('ipnat.c', 'printnat.c', 'filcmd.c'))
    (Path(temp) / 'console_list_parts.h').write_text(c_function(printnat_c, 'char *getnattype(redir)') + c_function(printnat_c, 'void printactivenat(nat, redir, opts)')
        + cut_between(ipnat_c, 'extern\tipnat_t\t*nat_list;', '/*\n * Issue an ioctl to flush', 'NAT lists')
        + cut_between(ipnat_c, 'typedef struct nat_sessinfo_s {', '\n\n\n\n', 'NAT sessions of the page')
        + c_function(filcmd_c, 'static frentry_t *rule_at(') + c_function(filcmd_c, 'static void printlist(int out)'))
    run('console_list', ['gcc', '-std=gnu99', '-w', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', f'-I{temp}', '-o', str(binary), str(repo / 'tools/console_list_test.c')], check=True)
    run('console_list', [str(binary)], check=True)
# nat_ioctl does not lock: whoever changes the lists does, or the copies above would follow a rule being freed
for text, name in ((source_of('ipfilter/natcmd.c'), 'int NAT_setrule('), (source_of('ipfilter/natcmd.c'), 'int NAT_delrule('), (source_of('ipfilter/ipnat.c'), 'void flushtable(mode, opts)')):
    body = c_function(text, name)
    assert body.count('nat_ioctl(&') == len(re.findall(r's = splnet\(\);[^;]*;\s*splx\(s\);', re.sub(r'/\*.*?\*/', '', body))) > 0, f'{name}: change of the NAT lists without the lock'

assert 'nat->nat_flags |= IPN_REFLECT;' in c_function(source_of('ipfilter/ip_nat.c'), 'nat_t * nat_reflect_rule(fr_info_t *fin, nat_t *onat, int flags)\n{'), 'reflected sessions are marked'
reflect_bit = re.search(r'#define IPN_REFLECT\t(0x[0-9a-f]+)\n', source_of('ipfilter/include/ip_nat.h')).group(1)
assert len(re.findall(rf'define\s+(?:IPN|FI)_\w+\s+0x0*{int(reflect_bit, 16):x}\b', source_of('ipfilter/include/ip_nat.h') + source_of('ipfilter/include/ip_fil.h'), re.I)) == 1, 'the flag of the reflected sessions is its own'

# rescue address in the range of a NAT network
assert re.search(r'devRescue = d\.rescue_ip;\s+rescueNow\(\);', parts['index.js']), 'the rescue address shown follows each device state'
with tempfile.TemporaryDirectory(prefix='tomada-lan-rescue-') as temp:
    binary = Path(temp) / 'lan_rescue_test'
    lan_c, extra_c = source_of('init/lan_start.c'), source_of('init/net_extra.c')
    ids = re.search(r'static const int ip_ids\[.*?;\n', extra_c).group(0)
    (Path(temp) / 'lan_rescue_parts.h').write_text(ids + '\n'.join(c_function(extra_c, s) for s in (
        'int net_extra_parse(', 'int net_extra_wg_parse(', 'int net_extra_bridge_base(void)', 'int net_extra_routed(', 'int net_extra_ifnames(', 'int net_extra_same_range(', 'int net_extra_rescue_net_in(', 'int net_extra_rescue_net('))
        + cut_between(lan_c, '/* Rescue address: SYS_RESCUE_IP', '/* health thread, every 30 s', 'rescue address') + c_function(lan_c, 'int lan_set_ip(void)'))
    run('lan_rescue', ['gcc', '-std=gnu99', '-w', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', f'-I{temp}', f'-I{router}/include', '-o', str(binary), str(repo / 'tools/lan_rescue_test.c')], check=True)
    run('lan_rescue', [str(binary)], check=True)

# Ethernet port left without link after a restart
eth_dir = repo / 'ra305x_drivers/eth_ra305x'
with tempfile.TemporaryDirectory(prefix='tomada-phy-') as temp:
    binary = Path(temp) / 'phy_recover_test'
    run('phy_recover', ['gcc', '-std=gnu99', '-Wall', '-Wextra', f'-I{eth_dir}', '-o', str(binary), str(repo / 'tools/phy_recover_test.c')], check=True)
    run('phy_recover', [str(binary)], check=True)
eth_c = (eth_dir / 'if_ra305x.c').read_bytes().decode('latin1')
phy_watch = c_function(eth_c, 'static void ra305x_phy_watch(')
# the driver init runs again at every ra305x_restart(): an alarm created while still queued breaks
# the clock's list, and the timers behind it never expire (the watchdog's: a reset every 10 s)
alarm_block = '\t{\n\t\tstatic cyg_alarm phy_alarm;' + eth_c.split('\t{\n\t\tstatic cyg_alarm phy_alarm;')[1].split('#endif', 1)[0]
with tempfile.TemporaryDirectory(prefix='tomada-phy-alarm-') as temp:
    source = Path(temp) / 'phy_alarm_test.c'
    source.write_text("""#include <assert.h>
#include <stdio.h>
typedef int cyg_alarm; typedef unsigned cyg_handle_t;
static int created, started, phy_watch_on;
static cyg_handle_t cyg_real_time_clock(void) { return 1; }
static void cyg_clock_to_counter(cyg_handle_t c, cyg_handle_t *n) { *n = c; }
static unsigned long cyg_current_time(void) { return 0; }
static void ra305x_phy_watch(cyg_handle_t a, unsigned long d) { (void)a; (void)d; }
static void cyg_alarm_create(cyg_handle_t c, void (*f)(cyg_handle_t, unsigned long), unsigned long d, cyg_handle_t *h, cyg_alarm *a)
{ (void)c; (void)f; (void)d; (void)a; *h = 7; created++; }
static void cyg_alarm_initialize(cyg_handle_t h, unsigned long t, unsigned long i) { assert(h == 7 && t == 100 && i == 100); started++; }
static void init(void)
{
""" + alarm_block + """}
int main(void)
{
	int i;
	for (i = 0; i < 3; i++) {
		phy_watch_on = 0;
		init();
		assert(phy_watch_on == 1);
	}
	assert(created == 1 && started == 1);
	puts("PASS: Ethernet port alarm created once, whatever the restarts of the driver");
	return 0;
}
""")
    binary = Path(temp) / 'phy_alarm_test'
    run('phy_recover', ['gcc', '-std=gnu99', '-Wall', '-o', str(binary), str(source)], check=True)
    run('phy_recover', [str(binary)], check=True)
assert 'if (!phy_watch_on)\n\t\treturn;' in phy_watch
assert all('phy_watch_on = 0;' in c_function(eth_c, f) for f in ('void ra305x_close(', 'static int ra305x_init(')), 'the watch stops while the driver restarts'
assert 'page = up ? 0 : mii_read_register(' in phy_watch, 'a port with link costs no MDIO access'
assert 'ra305x_mii_' not in phy_watch and 'ra305x_mii_' not in c_function(eth_c, 'static int ra305x_esw_setphymode('), 'MDIO shared with the alarm: only with the interrupts off'
assert 'mii_write_register(i, 0, 0x3300);' in eth_c.split('//100Base AOI setting')[-1].split('#endif', 1)[0], 'negotiation started again after the PHY settings'

# MDIO wait of the Ethernet driver with a limit; a failed access is not a port without link
mdio_parts = re.search(r'^#define MDIO_TIMEOUT_US.*\n', eth_c, re.M).group(0) + ''.join(c_function(eth_c, s) for s in (
    'static int ra305x_mdio_wait(', 'static void ra305x_mdio_failed(', 'static int ra305x_mii_readreg(',
    'static int ra305x_mii_writereg(', 'int mii_read_register(int phyaddr, int regnum)\n{', 'static int ra305x_mii_write(',
    'void mii_write_register(int phyaddr, int regnum, int val)\n{', 'static int ra305x_esw_setphymode(',
    'static int ra305x_phy_control(', 'static void ra305x_phy_watch('))
mdio_parts += c_function(eth_c[eth_c.rindex('void mt7628_ephy_init(void)\n{'):], 'void mt7628_ephy_init(void)')
with tempfile.TemporaryDirectory(prefix='tomada-mdio-') as temp:
    binary = Path(temp) / 'mdio_test'
    (Path(temp) / 'mdio_parts.h').write_text(mdio_parts, encoding='latin1')
    run('phy_recover', ['gcc', '-std=gnu99', '-Wall', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', f'-I{temp}', f'-I{eth_dir}', '-o', str(binary), str(repo / 'tools/mdio_test.c')], check=True)
    run('phy_recover', [str(binary)], check=True)

# PS clear: a repeated or late command moves no client and does not reach a new retrieve; no nested resend
ps_clear_c = drv_src('mcu/andes_mt.c')
with tempfile.TemporaryDirectory(prefix='tomada-ps-clear-') as temp:
    cfile = Path(temp) / 'ps_clear_test.c'
    binary = Path(temp) / 'ps_clear_test'
    cfile.write_bytes((repo / 'tools/ps_clear_test.c').read_text().replace('/* IMPLEMENTATION */',
        c_function(drv_src('mcu/andes_core.c'), 'INT32 AndesSendCmdMsg(') + c_function(ps_clear_c, 'static VOID CmdPsClearRsp(')
        + c_function(ps_clear_c, 'INT32 CmdPsClearReq(')).encode('latin1'))
    run('ps_fifo', ['gcc', '-std=gnu99', '-Wall', '-Wno-pointer-sign', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('ps_fifo', [str(binary)], check=True)

# commands to the radio processor from two threads: none lost, none freed under a waiting caller
mcu_core_c = drv_src('mcu/andes_core.c')
# the wait of the MCU answer is the one of rt_ecos.c: its result must reach andes_core.c
mcu_parts = c_function(drv_src('os/ecos/rt_ecos.c'), 'cyg_bool_t wait_for_completion_timeout(') + ''.join(c_function(mcu_core_c, s) for s in (
    'VOID AndesFreeCmdMsg(', 'VOID AndesForceFreeCmdMsg(', 'VOID AndesIncErrorCount(', 'static NDIS_SPIN_LOCK *AndesGetSpinLock(',
    'static inline UCHAR AndesGetCmdMsgSeq(', 'static VOID _AndesQueueTailCmdMsg(', 'VOID AndesQueueTailCmdMsg(',
    'static VOID _AndesQueueHeadCmdMsg(', 'VOID AndesQueueHeadCmdMsg(', 'UINT32 AndesQueueLen(', 'VOID _AndesUnlinkCmdMsg(',
    'VOID AndesUnlinkCmdMsg(', 'static struct cmd_msg *_AndesDequeueCmdMsg(', 'struct cmd_msg *AndesDequeueCmdMsg(',
    'INT32 AndesDequeueAndKickOutCmdMsgs(', 'static INT32 AndesWaitForCompleteTimeout(', 'INT32 AndesSendCmdMsg('))
mcu_parts += c_function(drv_src('mcu/andes_mt.c'), 'static VOID AndesMTRxProcessEvent(')
with tempfile.TemporaryDirectory(prefix='tomada-mcu-send-') as temp:
    cfile = Path(temp) / 'mcu_send_test.c'
    binary = Path(temp) / 'mcu_send_test'
    cfile.write_bytes((repo / 'tools/mcu_send_test.c').read_text().replace('/* IMPLEMENTATION */', mcu_parts).encode('latin1'))
    run('ps_fifo', ['gcc', '-std=gnu99', '-Wall', '-Wno-pointer-sign', '-pthread', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', f'-I{drv}/include', str(cfile), '-o', str(binary)], check=True)
    run('ps_fifo', [str(binary)], check=True)

# checks of the Wi-Fi driver that sit in functions too large to build here
assert drv_src('os/ecos/rbus_main_end.c').count('lvwr_mcu_rx_thread = cyg_thread_self();') == 2, 'both delivery functions record the MCU answer thread'
assert 'cyg_bool_t wait_for_completion_timeout(struct completion *comp, ULONG abstime);' in drv_src('include/os/rt_ecos.h')
assert 'RTMPGetKeyParameter("IEEE80211H"' not in drv_src('common/cmm_profile.c'), '802.11h stays off'
assert 'if (lvwr_is_wep(wdev))' in c_function(drv_src('ap/ap_auth.c'), 'static VOID APPeerAuthReqAtIdleAction('), 'no client joins a WEP network'
checks_join = drv_src('ap/apcli_ctrl.c')
checks_join = checks_join[checks_join.rindex('static VOID ApCliCtrlJoinReqAction('):]
assert 'if (lvwr_is_wep(&pApCliEntry->wdev))' in checks_join[:checks_join.index('\n}\n')], 'no WEP uplink'
checks_rx = drv_src('tx_rx/wdev_rx.c')
assert checks_rx.index('if (mgmt_len < LENGTH_802_11)') < checks_rx.index('mgmt_len -= LENGTH_802_11;'), 'WEP body length must not wrap'
assert 'lvwr_amsdu_refused(&pEntry->AmsduBad, pHeader->Sequence, UserPriority,' in c_function(checks_rx, 'VOID dev_rx_data_frm('), 'A-MSDU injection'
print('PASS: MCU wait, 802.11h, WEP and A-MSDU checks are in place')

# Wi-Fi scan list (common/cmm_info.c): 64 networks with long names, also with the WPS columns; caller in cgi_api.c
survey_c = drv_src('common/cmm_info.c')
survey_c = survey_c[survey_c.index('RTMP_STRING *GetEncryptType(CHAR enc)'):survey_c.index('VOID RTMPIoctlGetMacTableStaInfo(')]
with tempfile.TemporaryDirectory(prefix='tomada-survey-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_bytes((repo / 'tools/site_survey_test.c').read_text().replace('/* IMPLEMENTATION */', survey_c).encode('utf-8', 'replace'))
    for flags in ([], ['-DWSC_INCLUDED']):
        run('site_survey', ['gcc', '-std=gnu99', '-Wall', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', *flags, str(cfile), '-o', str(binary)], check=True)
        run('site_survey', [str(binary)], check=True)
scan_c = c_function(source_of('websrc/cgi/cgi_v2/cgi_api.c'), 'void CGI_wifi_scan(http_req *req)')
assert 'text = malloc(10240);' in scan_c and 'param.u.data.length = 10239;' in scan_c, 'the scan has room for the whole table'

# WebSocket control frames (crypto/ws.c) and a web server reload asked for during a reload (httpd/src/httpd.c)
with tempfile.TemporaryDirectory(prefix='tomada-ws-') as temp:
    binary = Path(temp) / 'test'
    run('ws_frame', ['gcc', '-std=gnu99', '-Wall', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', f'-I{router}/crypto', str(repo / 'tools/ws_frame_test.c'), str(router / 'crypto/ws.c'), '-o', str(binary)], check=True)
    run('ws_frame', [str(binary)], check=True)
    cfile = Path(temp) / 'reconf.c'
    reconf = re.search(r'^\t\tif\(HTTPD_reconf\) \{\n.*?^\t\t\}\n', source_of('httpd/src/httpd.c'), re.S | re.M).group(0)
    cfile.write_text((repo / 'tools/httpd_reconf_test.c').read_text().replace('/* IMPLEMENTATION */', reconf))
    run('httpd_reconf', ['gcc', '-std=gnu99', '-Wall', str(cfile), '-o', str(binary)], check=True)
    run('httpd_reconf', [str(binary)], check=True)

# buffers with an owner and a limit: last U-APSD frame with a full queue (common/uapsd.c), packets held for ARP
# (netinet/if_ether.c), fragments held for reassembly (netinet/ip_input.c)
uapsd_c, arp_c, ipin_c = drv_src('common/uapsd.c'), source_of('tcpip/sys/netinet/if_ether.c'), source_of('tcpip/sys/netinet/ip_input.c')
uapsd_gen = '\n'.join(c_function(uapsd_c, 'VOID ' + f) for f in (
    'UAPSD_SP_Close(', 'UAPSD_AllPacketDeliver(', 'UAPSD_QoSNullTxMgmtTxDoneHandle(', 'UAPSD_SP_PacketCheck(', 'UAPSD_SP_AUE_Handle(')) + cut_between(uapsd_c, 'VOID UAPSD_TriggerFrameHandle(', '#endif /* UAPSD_SUPPORT */', 'uapsd_eosp')
uapsd_gen = 'VOID UAPSD_QoSNullTxMgmtTxDoneHandle(RTMP_ADAPTER *, PNDIS_PACKET, UCHAR *, BOOLEAN);\n' + uapsd_gen
arp_gen = (cut_between(arp_c, 'struct llinfo_arp {', 'static int\tarp_maxtries', 'arp_hold')
           + cut_between(arp_c, 'static void\tin_arpinput __P((struct mbuf *));\n#endif\n', '/*\n * Timeout routine.', 'arp_hold').split('#endif\n', 1)[1]
           + c_function(arp_c, 'int\narpresolve('))
arp_answer = cut_between(arp_c, '\t\tla->la_asked = 0;\n\t\tif (la->la_hold)', '\t}\nreply:', 'arp_hold')
arp_delete = cut_between(arp_c, '\t\trt->rt_flags &= ~RTF_LLINFO;\n', '\t}\n}\n', 'arp_hold').split('\n', 1)[1]
ipq_struct = cut_between(source_of('tcpip/include/netinet/ip_var.h'), 'struct ipq {', '/*\n * Structure stored in mbuf', 'ip_reass')
ipin_gen = (cut_between(ipin_c, 'static int    nipq = 0;', '/*\n * XXX - Setting ip_checkinterface', 'ip_reass')
            + cut_between(ipin_c, 'static void\tip_freef __P(', '#ifdef IPDIVERT', 'ip_reass')
            + c_function(ipin_c, 'static struct mbuf *\n#ifdef IPDIVERT\nip_reass(')
            + cut_between(ipin_c, 'static void\nip_freef(fp)', '/*\n * IP timer processing;', 'ip_reass'))
with tempfile.TemporaryDirectory(prefix='tomada-buffers-') as temp:
    temp = Path(temp)
    (temp / 'uapsd_gen.h').write_text(uapsd_gen)
    (temp / 'arp_hold.c').write_text((repo / 'tools/arp_hold_test.c').read_text().replace('/* IMPLEMENTATION */', arp_gen).replace('/* ANSWER */', arp_answer).replace('/* DELETE */', arp_delete))
    (temp / 'ip_reass.c').write_text((repo / 'tools/ip_reass_test.c').read_text().replace('/* STRUCT_IPQ */', ipq_struct).replace('/* IMPLEMENTATION */', ipin_gen))
    for group, cfile in (('uapsd_eosp', repo / 'tools/uapsd_eosp_test.c'), ('arp_hold', temp / 'arp_hold.c'), ('ip_reass', temp / 'ip_reass.c')):
        run(group, ['gcc', '-std=gnu99', '-Wall', '-Wno-unused', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', f'-I{temp}', str(cfile), '-o', str(temp / group)], check=True)
        run(group, [str(temp / group)], check=True)
assert 'char stack[6144];' in drv_src('include/rtmp_os.h') and 'sizeof(pTask->stack)' in drv_src('os/ecos/rt_ecos.c'), 'driver threads: room for a print with Telnet open'
assert 'dhcpd_stack[6144]' in source_of('dhcpd/src/dhcpd.c')

# >>> dev27-core
# the NAT rules of the routed networks of a bridge setup after NAT_flush and when wg0 appears
mon_nat = cfg_cut(source_of('init/mon_task.c'), 'NAT_flush(wancmd);', '#if (MODULE_FW == 1)')
assert mon_nat.index('net_extra_nat_restore();') < mon_nat.index('pf_nat_resync();'), 'mon_task: after NAT_flush, the map rules then the port forwarding'
nat_flush = c_function(source_of('ipfilter/natcmd.c'), 'void NAT_flush(int cmd)')
assert nat_flush.index('flushtable(') < nat_flush.index('net_extra_nat_forget();') < nat_flush.index('else {'), 'NAT_flush forgets the loaded rules with the rules'
assert 'net_extra_nat_restore();' in c_function(source_of('wg/wg_ecos.c'), 'static int if_setup('), 'wg0 gets the NAT rules of the networks through it'
assert 'strcmp(policy_ro.ro_rt->rt_ifp->if_name, "wg")) {' in source_of('tcpip/sys/netinet/ip_input.c') and 'drop rather than leak */' in source_of('tcpip/sys/netinet/ip_input.c'), 'without the tunnel their Internet traffic is dropped'
# TCP through wg0 is clamped to the tunnel MTU less the IP and TCP headers, in both modes
wg_mss = int(re.search(r'#define WG_MTU (\d+)', source_of('wg/wg_if.c')).group(1)) - 40
assert f'" mssclamp {wg_mss}"' in source_of('init/net_extra.c'), 'bridge setup: mssclamp of the wg0 rules'
assert f'"map wg0 fromif %s 0/0 -> 0/32 portmap tcp/udp %d:%d mssclamp {wg_mss}\\n"' in source_of('ipfilter/natcmd.c'), 'router modes: mssclamp of the wg0 rules'
# the parser takes it after the port range
natparse = source_of('ipfilter/natparse.c')
assert natparse.rindex('if (!strcasecmp(*cpp, "auto")) {') < natparse.rindex('!strcasecmp(*cpp, "mssclamp")') < natparse.rindex('!strcasecmp(*cpp, "default")')

# DNS relay: no more sockets than the table holds
dns_lib = source_of('dnsmasq/src/dnsmasq_lib.c')
with tempfile.TemporaryDirectory(prefix='tomada-dns-iface-') as temp:
    cfile, binary = Path(temp) / 'test.c', Path(temp) / 'test'
    cfile.write_text((repo / 'tools/dnsmasq_iface_test.c').read_text()
        .replace('/* LIMIT */', cfg_define('include/dnsmasq.h', 'MAXRECVINFACE'))
        .replace('/* IMPLEMENTATION */', c_function(dns_lib, 'static int interfaceGet(int port)')))
    run('dns_relay', ['gcc', '-std=gnu99', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('dns_relay', [str(binary)], check=True)

# DHCP client: one deadline for each transmission
with tempfile.TemporaryDirectory(prefix='tomada-dhcpc-rcv-') as temp:
    cfile, binary = Path(temp) / 'test.c', Path(temp) / 'test'
    cfile.write_text((repo / 'tools/dhcpc_rcv_test.c').read_text()
        .replace('/* IMPLEMENTATION */', c_function(source_of('dhcpc/src/dhcpc.c'), 'static int receive_packet(dhcpc_if *difp)')))
    run('dhcpc_lease', ['gcc', '-std=gnu99', '-Wall', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('dhcpc_lease', [str(binary)], check=True)

# NAT session hash chains with appended (ESP) sessions
chain_src = source_of('ipfilter/ip_nat.c')
with tempfile.TemporaryDirectory(prefix='tomada-nat-chain-') as temp:
    cfile, binary = Path(temp) / 'test.c', Path(temp) / 'test'
    cfile.write_text((repo / 'tools/nat_chain_test.c').read_text()
        .replace('/* IMPLEMENTATION */', c_function(chain_src, 'void\tnat_insert(nat, append)'))
        .replace('/* UNLINK */', cut_between(chain_src, '\tif (natd->nat_hnext[0])\n', '\t//if (natd->nat_me', 'nat_delete unlink')))
    run('nat_rl', ['gcc', '-std=gnu99', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('nat_rl', [str(binary)], check=True)

# failed cluster allocations are counted apart from the mbuf ones, once per attempt, and reach log, CLI and page
mbuf_h = source_of('tcpip/include/sys/mbuf.h')
uipc_c = source_of('tcpip/sys/kern/uipc_mbuf.c')
support_src = source_of('tcpip/os/support.c')
with tempfile.TemporaryDirectory(prefix='tomada-mbuf-cluster-') as temp:
    cfile, binary = Path(temp) / 'test.c', Path(temp) / 'test'
    mclalloc = mbuf_h[mbuf_h.index('#define\tMCLALLOC(p, how)'):mbuf_h.index('#define\tMCLGET(m, how)', mbuf_h.index('#define\tMCLALLOC(p, how)'))]
    cfile.write_text((repo / 'tools/mbuf_cluster_test.c').read_text()
        .replace('/* MCLALLOC */', mclalloc)
        .replace('/* IMPLEMENTATION */', c_function(uipc_c, 'int\nm_clalloc(ncl, how)') + c_function(uipc_c, 'caddr_t\nm_clalloc_wait(void)')))
    run('mbuf_cluster', ['gcc', '-std=gnu99', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('mbuf_cluster', [str(binary)], check=True)
assert '*cl_drops = mbstat.m_cldrops;' in c_function(support_src, 'void net_buf_stats(')
assert 'Failed to get a cluster %ld times' in support_src and re.search(r'mbstat\.m_drain,[^\n]*\n\s+mbstat\.m_cldrops\n', support_src)
assert '\\"net_cluster_drops\\":%lu' in source_of('websrc/cgi/cgi_v2/cgi_api.c')
assert "d.net_cluster_drops ? ' \u00b7 packets full '" in (router / 'websrc/web/index.js').read_text(encoding='utf-8')
print('PASS: failed cluster allocations counted once per attempt, shown in the log line, the mbuf command and the status page')

# m_pullup2 without a free cluster
with tempfile.TemporaryDirectory(prefix='tomada-mbuf-pullup-') as temp:
    cfile, binary = Path(temp) / 'test.c', Path(temp) / 'test'
    cfile.write_text((repo / 'tools/mbuf_pullup_test.c').read_text()
        .replace('/* IMPLEMENTATION */', c_function(source_of('tcpip/sys/kern/uipc_mbuf.c'), 'm_pullup2(n, len)')))
    run('ip_reass', ['gcc', '-std=gnu99', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('ip_reass', [str(binary)], check=True)
# <<< dev27-core

# >>> integra-27
# ip_output: the error exit frees the head of the chain as it is then
ipo_src = source_of('tcpip/sys/netinet/ip_output.c')
with tempfile.TemporaryDirectory(prefix='tomada-ip-output-') as temp:
    cfile, binary = Path(temp) / 'test.c', Path(temp) / 'test'
    cfile.write_text((repo / 'tools/ip_output_test.c').read_text()
        .replace('/* IMPLEMENTATION */', c_function(ipo_src, 'int\nip_output(m0, opt, ro, flags, imo)')))
    run('ip_output', ['gcc', '-std=gnu99', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('ip_output', [str(binary)], check=True)
assert 'm0 = m = NULL;' in ipo_src, 'after ipsec4_output() took the packet, the error exit has nothing to free'

# "ifconfig" and the route tree name the interfaces if_indextoname() does not know (wg0)
support_c = source_of('tcpip/os/support.c')
with tempfile.TemporaryDirectory(prefix='tomada-ifp-name-') as temp:
    cfile, binary = Path(temp) / 'test.c', Path(temp) / 'test'
    cfile.write_text((repo / 'tools/ifp_name_test.c').read_text()
        .replace('/* IMPLEMENTATION */', c_function(support_c, 'static void\n_ifp_name(')))
    run('ifp_name', ['gcc', '-std=gnu99', '-Wall', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('ifp_name', [str(binary)], check=True)
assert len(re.findall(r'^\s+if_indextoname\(', support_c, re.M)) == 1 and support_c.count('_ifp_name(') == 4, 'every printed interface name goes through _ifp_name'

# TLS: a close by the server is not a read error; the messages of the page and the log are English
tls_c = source_of('crypto/tls13.c')
with tempfile.TemporaryDirectory(prefix='tomada-tls-close-') as temp:
    binary = Path(temp) / 'test'
    run('tls_close', ['gcc', '-std=gnu99', '-ffunction-sections', '-Wl,--gc-sections', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                      f'-I{router}/crypto', '-o', str(binary), str(repo / 'tools/tls_close_test.c'), str(router / 'crypto/aead.c'), str(router / 'crypto/sha2.c'),
                      str(router / 'crypto/c25519.c'), str(router / 'crypto/util.c')], check=True)
    run('tls_close', [str(binary)], check=True)
assert 'wss_why = r == TLS_CLOSED ? "server closed the connection" : "TLS read failed";' in source_of('wg/wg_ecos.c')
tls_errors = set(re.findall(r'return "([^"]*)";', c_function(tls_c, 'const char *tls_handshake(')))
assert tls_errors == {'no random data', 'server name too long', 'write failed', 'no ServerHello', 'wrong version', 'HelloRetryRequest',
    'session id', 'wrong cipher suite', 'truncated ServerHello', 'ServerHello without TLS 1.3/x25519', 'x25519', 'handshake out of order',
    'bad certificate', 'certificate is not the pinned one', 'certificate key is not the pinned one', 'signature is not Ed25519',
    'CertificateVerify', 'bad server Finished', 'extra data in the handshake'}, f'TLS messages in English: {sorted(tls_errors)}'
# <<< integra-27

# >>> fix-27-3
# DHCP client: the UDP header inside the packet, the options inside their fields
with tempfile.TemporaryDirectory(prefix='tomada-dhcpc-msg-') as temp:
    cfile, binary = Path(temp) / 'test.c', Path(temp) / 'test'
    cfile.write_text((repo / 'tools/dhcpc_msg_test.c').read_text()
        .replace('/* RCV */', c_function(source_of('dhcpc/src/packet.c'), 'int dhcpc_rcv(int fd, struct timeval *tv)'))
        .replace('/* OPTIONS */', c_function(source_of('dhcpc/src/options.c'), 'unsigned char *dhcpc_get_option(')))
    run('dhcpc_lease', ['gcc', '-m32', '-std=gnu99', '-w', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('dhcpc_lease', [str(binary)], check=True)

# upload: the file data lies inside the request body
with tempfile.TemporaryDirectory(prefix='tomada-upload-file-') as temp:
    cfile, binary = Path(temp) / 'test.c', Path(temp) / 'test'
    cfile.write_text((repo / 'tools/upload_file_test.c').read_text()
        .replace('/* IMPLEMENTATION */', c_function(source_of('httpd/src/http_api.c'), 'char *check_pattern(char *sp, int len, char *pattern)')
                 + c_function(source_of('init/httpd_config.c'), 'char *WEB_upload_file(http_req *req, char *filename, int *len)')))
    run('http_post', ['gcc', '-std=gnu99', '-w', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('http_post', [str(binary)], check=True)

# saved leases: a limit on their share of the settings list
with tempfile.TemporaryDirectory(prefix='tomada-dhcpd-save-') as temp:
    cfile, binary = Path(temp) / 'test.c', Path(temp) / 'test'
    saved_src = source_of('dhcpd/src/dynamic_leases.c')
    cfile.write_text((repo / 'tools/dhcpd_save_test.c').read_text()
        .replace('/* LIMIT */', re.search(r'^#define DHCPD_SAVED_BYTES .*$', source_of('dhcpd/include/leases.h'), re.M)[0])
        .replace('/* IMPLEMENTATION */', re.search(r'^struct saved_leases \{[^\n]*\n', saved_src, re.M)[0]
                 + c_function(saved_src, 'static void dleases2cfg(') + c_function(saved_src, 'void DHCPD_WriteDynLeases(void)')))
    run('dhcpd_msg', ['gcc', '-std=gnu99', '-Wall', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    run('dhcpd_msg', [str(binary)], check=True)
saved_limit = int(re.search(r'^#define DHCPD_SAVED_BYTES\s+(\d+)$', source_of('dhcpd/include/leases.h'), re.M)[1])
list_size = int(re.search(r'^#define\s+CFG_OBJ_SIZE\s+(0x\w+)', source_of('include/cfg_id.h'), re.M)[1], 16)
assert all(saved_limit + 512 <= list_size - int(v, 16) for v in re.findall(r'^#define\s+CFG_FLSH_CONF_SZ\w*\s+(0x\w+)', source_of('include/flash.h'), re.M)), 'saved leases fit in what the flash window leaves of the list'

# every line of profile.txt names a setting (the others were ignored by CFG_read_prof)
profile_keys = set(re.findall(r'CFG_STR_ENTRY_\(\s*(\w+)\s*\)', source_of('cfg/cfg_data.c')))
profile_unknown = [n for n in re.findall(r'^\s*([^#=\s][^=\n]*)=', source_of('config/ap_router/outline/profile.txt'), re.M) if n not in profile_keys]
assert not profile_unknown, f'profile.txt: lines that match no key: {profile_unknown}'
# <<< fix-27-3

# Wi-Fi keys and nonces come from the random pool, keyed before the networks start (crypto/sys_ecos.c, GenRandom)
pool_src = source_of('crypto/sys_ecos.c')
pool_src = pool_src[pool_src.index('/* ---------------------------------------------------------------- entropy'):]
gen_rnd = c_function((repo / 'ra305x_drivers/Jedi_7628/embedded/common/cmm_wpa.c').read_bytes().decode('latin1'), 'VOID\tGenRandom(')
assert gen_rnd.index('if (x_getrandom(random, 32) == 32)') < gen_rnd.index('PRF(')
main_src = source_of('init/main.c')
assert main_src.index('\tentropy_boot();') < main_src.index('    WLAN_start(1);') < main_src.index('\twg_ecos_start();')
harness = (repo / 'tools/entropy_test.c').read_text()
assert harness.count('/* ENTROPY_POOL */\n') == 1 and harness.count('/* GENRANDOM */\n') == 1
with tempfile.TemporaryDirectory() as temp:
    cfile, binary = Path(temp) / 'entropy.c', Path(temp) / 'entropy'
    cfile.write_text(harness.replace('/* ENTROPY_POOL */\n', pool_src).replace('/* GENRANDOM */\n', gen_rnd), encoding='latin1')
    run('entropy', ['gcc', '-std=gnu99', '-Wall', '-DENTROPY_HOST_TEST', f'-I{router}/crypto', '-o', str(binary), str(cfile), str(router / 'crypto/blake2s.c')], check=True)
    run('entropy', [str(binary)], check=True)

# the entropy seed is renewed inside a save that a page request makes anyway (wg_seed_for_save)
seed_api = source_of('websrc/cgi/cgi_v2/cgi_api.c')
seed_wg = source_of('wg/wg_ecos.c')
seed_commit = c_function(seed_api, 'static int cfg_commit_save(void)')
assert seed_commit.index('!cfg_user_unsaved') < seed_commit.index('wg_seed_for_save();') < seed_commit.index('CFG_save_user()')
seed_worker = c_function(seed_api, 'static void wifi_ui_save(void)')
assert seed_worker.index('group_cfg_lock();') < seed_worker.index('wg_seed_for_save();') < seed_worker.index('CFG_save_user()')
assert seed_api.count('wg_seed_for_save();') == 3 and seed_api.count('CFG_save_user()') == 3, 'every page save takes a new seed'
assert 'p->cid == CFG_SYS_RND_SEED' in c_function(source_of('cfg/cfg_prof.c'), 'unsigned int CFG_revision(void)'), 'a new seed is not a change of the settings'
harness = (repo / 'tools/seed_save_test.c').read_text()
parts = {'SEED_HELPERS': c_function(seed_wg, 'static void seed_make(char val[48])') + c_function(seed_wg, 'void wg_seed_for_save(void)'),
         'COMMIT_SAVE': 'static int cfg_save_failed;\n' + seed_commit, 'WIFI_SAVE': seed_worker}
for mark, body in parts.items():
    assert harness.count(f'/* {mark} */\n') == 1
    harness = harness.replace(f'/* {mark} */\n', body)
with tempfile.TemporaryDirectory() as temp:
    cfile, binary = Path(temp) / 'seed_save.c', Path(temp) / 'seed_save'
    cfile.write_text(harness, encoding='latin1')
    run('seed_save', ['gcc', '-std=gnu99', '-Wall', str(cfile), '-o', str(binary)], check=True)
    run('seed_save', [str(binary)], check=True)

# Factory radio test (ATE/QA) left out of the build: one switch for the daemon and the driver
assert '\n# CONFIG_ATE_DAEMON is not set\n' in (router / '.config').read_text(encoding='latin-1')
ate_mk = (repo / 'ra305x_drivers/Jedi_7628/embedded/os/ecos/config.mk').read_text(encoding='latin-1')
assert "ifeq ($(shell grep -s '^CONFIG_ATE_DAEMON=y' $(TOPDIR)/.config),CONFIG_ATE_DAEMON=y)\nHAS_ATE=y\nelse\nHAS_ATE=n\nendif\n" in ate_mk
assert re.findall(r'^HAS_(?:ATE|QA_SUPPORT)=.*$', ate_mk, re.M) == ['HAS_ATE=y', 'HAS_ATE=n', 'HAS_QA_SUPPORT=$(HAS_ATE)']

# 802.1X/RADIUS left out of the build: one switch, sources kept, Enterprise modes never open
assert '\n# CONFIG_80211X_DAEMON is not set\n' in (router / '.config').read_text(encoding='latin-1')
config_mk = (repo / 'ra305x_drivers/Jedi_7628/embedded/os/ecos/config.mk').read_text(encoding='latin-1')
assert config_mk.count('-DDOT1X_SUPPORT') == 1
assert "ifeq ($(shell grep -s '^CONFIG_80211X_DAEMON=y' $(TOPDIR)/.config),CONFIG_80211X_DAEMON=y)\nWFLAGS += -DDOT1X_SUPPORT\nendif" in config_mk
auth_proc = drv_src('ap/ap_cfg.c').split('INT	ApCfg_Set_AuthMode_Proc(', 1)[1].split('return TRUE;', 1)[0]
assert 'DOT1X_SUPPORT */' not in auth_proc and '#ifdef DOT1X_SUPPORT' not in auth_proc
assert 'Ndis802_11AuthModeWPA2;' in auth_proc
assert drv_src('ap/ap_assoc.c').count('no authenticator in this build') == 2
print('PASS: 802.1X left out of the build, Enterprise modes stay closed')

# 802.1X daemon (ra305x_drivers/wireless_rtdot1x): tested also when the build leaves it out
dot1x = repo / 'ra305x_drivers/wireless_rtdot1x'
with tempfile.TemporaryDirectory(prefix='tomada-dot1x-') as temp:
    binary = Path(temp) / 'dot1x_test'
    run('dot1x', ['gcc', '-std=gnu99', '-Wall', '-fsanitize=address,undefined', '-D_HOST_TEST', f'-I{dot1x}', '-o', str(binary), str(repo / 'tools/dot1x_test.c')], check=True)
    run('dot1x', [str(binary)], check=True)
dot1x_src = {p.name: p.read_text(encoding='latin-1') for p in dot1x.glob('*.c')}
# no secret, key or packet in the log
assert 'Radius key:' not in dot1x_src['config.c']
assert 'secret= %s' not in dot1x_src['radius.c']
assert 'PMK = ' not in dot1x_src['ieee802_1x.c'] and 'PMK[16]' not in dot1x_src['ieee802_1x.c']
assert 'r_dump' not in dot1x_src['radius_client.c']
assert 'DOT1X_RTDebugLevel = RT_DEBUG_ERROR;' in dot1x_src['rtdot1x.c']
print('PASS: 802.1X daemon (frames, RADIUS replies, pending requests, client table)')

# 802.1X driver and stack side: compiled only with CONFIG_80211X_DAEMON, checked on the sources
def lvwr_src(rel):
    return (repo / rel).read_text(encoding='latin-1')
drv_rel = 'ra305x_drivers/Jedi_7628/embedded/'
wpa = lvwr_src(drv_rel + 'common/cmm_wpa.c')
assert 'if (!pEntry->PmkValid)\n\t\t\t\treturn;\n\t\t\tpmk_ptr = pEntry->PMK;' in wpa, 'WPA2 Enterprise: message 2 with the key of the client'
assert 'RTMPAddPMKIDCache(pAd, pEntry->func_tb_idx, pEntry->Addr, digest, pEntry->PMK);' in wpa
assert 'NdisMoveMemory(pEntry->PMK, pKey->KeyMaterial + k_offset, 32);' in lvwr_src(drv_rel + 'ap/ap_cfg.c')
assert 'to_daemon = NdisEqualMemory(pRxBlk->pHeader->Addr3,' in lvwr_src(drv_rel + 'tx_rx/wdev_rx.c'), 'unauthenticated EAPOL for others stays off the LAN'
prof = lvwr_src(drv_rel + 'common/cmm_profile.c')
assert '#else\n\t\t\t\t\trtmp_block_1x_networks(pAd, tmpbuf, pBuffer);' in prof, '802.1X over open or WEP blocked without authenticator'
ether = lvwr_src('ra305x_ap_adv/ra305x_router/tcpip/sys/net/if_ethersubr.c')
assert '(dot1x_bss_mask >> ifp->if_unit) & 1' in ether and 'm->m_pkthdr.rcvif = ifp;\n\t\tschednetisr(NETISR_1X);' in ether
assert 'ether_type=0x%4x' not in ether and 'ralink_1x_enable' not in ether
print('PASS: 802.1X driver side (key per client, EAPOL delivery, block without authenticator)')

assert reached == set(GROUPS), f'groups in GROUPS with no test: {sorted(set(GROUPS) - reached)}'
if only is not None:
    print(partial_run(only, len(skipped)))

# DHCP address range of the NAT networks (SYS_NETn_POOL): the same index in the three places, never in the group package
pool_ids_h = (router / 'include/cfg_id.h').read_text(errors='replace')
pool_cfg = (router / 'cfg/cfg_data.c').read_text(errors='replace')
pool_profile = (router / 'config/ap_router/outline/profile.txt').read_text(errors='replace')
for n in range(1, 8):
    assert re.search(rf'^#define CFG_SYS_NET{n}_POOL\s+CFG_SYS_\({229 + n},CFG_TYPE_STR\)', pool_ids_h, re.M), f'SYS_NET{n}_POOL index'
    assert len(re.findall(rf'CFG_SYS_\({229 + n},', pool_ids_h)) == 1, f'index {229 + n} used once'
    assert f'CFG_STR_ENTRY_( SYS_NET{n}_POOL ),' in pool_cfg and re.search(rf'^SYS_NET{n}_POOL=$', pool_profile, re.M)
assert '_POOL' not in (router / 'init/group.c').read_bytes().decode('latin1'), 'the address range is local to each unit'
# DNS servers of the NAT networks (SYS_NETn_DNS): new indexes 242-248 in the three places, empty by default, shared by the group
for n in range(1, 8):
    assert re.search(rf'^#define CFG_SYS_NET{n}_DNS\s+CFG_SYS_\({241 + n},CFG_TYPE_STR\)', pool_ids_h, re.M), f'SYS_NET{n}_DNS index'
    assert len(re.findall(rf'CFG_SYS_\({241 + n},', pool_ids_h)) == 1, f'index {241 + n} used once'
    assert f'CFG_STR_ENTRY_( SYS_NET{n}_DNS ),' in pool_cfg and re.search(rf'^SYS_NET{n}_DNS=$', pool_profile, re.M)
assert (router / 'init/group.c').read_bytes().decode('latin1').count('"SCHED", "VLAN", "DNS" };') == 2, 'the DNS servers are shared like the other network settings'

# NAT sessions are spread over a prime number of buckets; LARGE_NAT stays off (it also changes TCP ageing)
nat_h = source_of('ipfilter/include/ip_nat.h')
nat_sz = int(re.search(r'^# define\tNAT_TABLE_SZ\t(\d+)$', nat_h, re.M)[1])
assert nat_sz == 1021 and all(nat_sz % d for d in range(2, int(nat_sz ** .5) + 1)), 'NAT bucket count: a prime near 1021'
assert re.search(r'^#undef\tLARGE_NAT', nat_h, re.M) and 'u_int\tipf_nattable_sz = NAT_TABLE_SZ;' in source_of('ipfilter/ip_nat.c')
print('PASS NAT hash size')

# Console log: the firmware version at boot, the client in MIC errors; "Stack use" tile
boot_line = 'SysLog(LOG_USER|SYS_LOG_INFO|LOGM_SYSTEM, "Firmware " SYS_INTERNEL_VER_STR ", built%s", build);'
main_src = source_of('init/main.c')
assert main_src.count(boot_line) == 1 and 'STR_Ver' not in main_src, 'one boot line with the firmware version and build time'
assert main_src.index('logbuf_capture();') < main_src.index(boot_line), 'printed after the console capture is up'
noise = re.search(r'^var logNoise = /(.*)/;$', (web / 'maint.js').read_text(encoding='utf-8'), re.M)[1]
assert not re.search(noise, '12:00:00 [SYS] Firmware 3.0.0, built Fri Dec 25 07:30:33 2026'), 'the version line is not hidden as noise'
print('PASS: boot log line with the firmware version')
wpa_src = (repo / 'ra305x_drivers/Jedi_7628/embedded/common/cmm_wpa.c').read_text(encoding='latin1')
mac_fmt = r' (client %02x:%02x:%02x:%02x:%02x:%02x)\n", '
assert 'MIC Different in pairwise msg %d of 4-way handshake!' + mac_fmt + 'MsgType, PRINT_MAC(pEntry->Addr)));' in wpa_src, 'pairwise MIC error names the client'
assert 'MIC Different in group msg %d of 2-way handshake!' + mac_fmt + '(MsgType - EAPOL_PAIR_MSG_4), PRINT_MAC(pEntry->Addr)));' in wpa_src, 'group MIC error names the client'
assert 'MsgType, PRINT_MAC(pEntry->Addr), wf_accepted - 1));' in wpa_src, 'pairwise MIC error reports the lines left out'
print('PASS: MIC error lines name the client')
hs_start = c_function(wpa_src, 'VOID WPAStart4WayHS(')
assert 'if (!repeat)\n\t\tGenRandom(pAd, (UCHAR *)pBssid, pEntry->ANonce);' in hs_start, 'ANonce once for each handshake'
hs_msg2 = c_function(wpa_src, 'VOID PeerPairMsg2Action(')
assert hs_msg2.index('PeerWpaMessageSanity(') < hs_msg2.index('/* Store SNonce*/'), 'a refused message 2 leaves SNonce alone'
assert hs_msg2.count('NdisMoveMemory(pEntry->PTK, prev_ptk, sizeof(prev_ptk));') == 2, 'and the PTK'
assert hs_msg2.count('lvwr_wpa_hs_sent(') == 1 and c_function(wpa_src, 'VOID WPAPairMsg3Retry(').count('lvwr_wpa_hs_sent(') == 1
assert 'lvwr_wpa_hs_close(' in c_function(wpa_src, 'VOID PeerPairMsg4Action('), 'no counter left after message 4'
print('PASS: 4-way handshake replay counters wired into the driver')
page_src = (web / 'index.html').read_text(encoding='utf-8')
assert re.search(r'<span class="t-label">Stack use</span><span class="t-value" id="dev-stk-v">', page_src) and 'Stack headroom' not in page_src, 'the tile shows the stack used'
print('PASS: "Stack use" tile')

# The SDK mail sender (SMTP) is gone: not compiled, nothing calls it, its setting indexes stay unused
assert not (router / 'eventlog').exists() and not (router / 'cfg/cfg_eventlog.c').exists(), 'the SDK event log and its SMTP client are gone'
for rel in ('include/eventlog.h', 'cli/cmd_os.c', 'websrc/cgi/cgi_v2/cgi_api.c', 'init/config_options.c'):
    assert not re.search(r'EventSendMail|event_send_mail|smtp|mail_|_mail|MAIL', source_of(rel)), f'mail code left in {rel}'
for i in (2, 4, 5):
    assert f'CFG_LOG_({i},' not in source_of('include/cfg_id.h'), f'log setting index {i} is reserved'
assert not re.search(r'LOG_(RM_TYPE|MAIL_IP|E_MAIL)', source_of('cfg/cfg_data.c') + source_of('config/ap_router/outline/profile.txt'))
print('PASS: no mail sending code')

# One log: SysLog() prints with diag_printf (log page, syslog server), the old event log is not built
assert '#define SysLog(a,c...) syslog_line((a), ##c)' in source_of('include/eventlog.h'), 'SysLog() is the thin macro'
line_fn = c_function(source_of('init/logbuf.c'), 'void syslog_line(int flags, const char *fmt, ...)')
assert 'diag_printf("%s %s\\n", tag' in line_fn and 'malloc' not in line_fn, 'SysLog() ends in diag_printf'
for rel in ('Makefile', 'cfg/Makefile', 'config.in', '.config', 'include/config.h', 'init/main.c', 'init/mon_task.c', 'init/config_options.c', 'cli/cmd_os.c',
            'websrc/cgi/cgi_v2/cgi_api.c', 'include/cgi_api.h'):
    assert not re.search(r'CONFIG_SYSLOG|MODULE_SYSLOG|CONFIG_LOG_(BUF|MAX|SINGLE)|LogEventNow|InitEvent|eventlog_update|clear_system_log|CGI_print_log|\beventlog\b(?!\.h)', source_of(rel)), f'old event log left in {rel}'
for i in (1, 3):
    assert f'CFG_LOG_({i},' not in source_of('include/cfg_id.h'), f'log setting index {i} is reserved'
assert not re.search(r'\bLOG_(RM_EN|SYS_IP)', source_of('cfg/cfg_data.c') + source_of('config/ap_router/outline/profile.txt'))
assert "DDNS_DBG(\"\\n[DDNS]%s\",line)" not in source_of('ddns/ddns_main.c'), 'the DDNS setting line (user, password) is not logged'
print('PASS: one log, no SDK event log')

# Memory above the heap: the network pools follow it with no gap, and the generator agrees with target.ld
def heap_layout(text):
    end = re.search(r'__heap1_end = 0x80000000 \+ ([^;]+);', text)[1]
    areas = re.findall(r'^(\w+_area\w*) = ([^;]+);', text, re.M)
    return end, areas
ld = source_of('target.ld')
end, areas = heap_layout(ld)
assert end == '8*0x100000 - 300*1024 - 2400*1024 - 0*1024' and areas == [('net_mbufs_area', '__heap1_end'), ('net_clusters_area', 'net_mbufs_area + 300*1024'), ('net_clusters_area_4k', 'net_clusters_area + 2400*1024')]
with tempfile.TemporaryDirectory(prefix='tomada-ld-tests-') as temp:
    temp = Path(temp)
    for d in ('arch/mips', 'zload', 'init'):
        (temp / d).mkdir(parents=True, exist_ok=True)
    for rel in ('.config', 'arch/init_arch.sh', 'arch/mips/target.ld.tmp', 'arch/mips/zload.ld', 'arch/mips/start.S', 'arch/mips/load.S'):
        (temp / rel).write_bytes((router / rel).read_bytes())
    subprocess.run(['sh', str(temp / 'arch/init_arch.sh'), str(temp)], cwd=temp, check=True)
    for made, kept in (('target.ld', 'target.ld'), ('zload/zload.ld', 'zload/zload.ld'), ('init/start.S', 'init/start.S'), ('zload/load.S', 'zload/load.S')):
        assert (temp / made).read_bytes() == (router / kept).read_bytes(), f'arch/init_arch.sh would change {kept}'
print('PASS: memory layout and its generator')

# An IPv4 address as text takes up to 15 characters plus the terminator
for rel in ('ipfilter/ip_def.c', 'ipfilter/urlfilter.c', 'cli/io_util.c'):
    assert not re.search(r'\b(srcip|dstip|ipstr)\[15\]', source_of(rel)), f'{rel}: address buffer without room for the terminator'
print('PASS: IPv4 text buffers hold the terminator')
