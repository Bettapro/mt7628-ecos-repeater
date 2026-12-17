#!/usr/bin/env python3
"""Validate Wi-Fi API behavior and browser form logic without hardware."""
from pathlib import Path
from html.parser import HTMLParser
import re
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
web = repo / 'ra305x_ap_adv/ra305x_router/websrc/web'
source = (repo / 'ra305x_ap_adv/ra305x_router/websrc/cgi/cgi_v2/cgi_api.c').read_bytes().decode('latin1')
start = source.index('/* English AP/repeater UI.')
end = source.index('\nstatic int wifi_ui_restart(void)\n{', start)
implementation = source[start:end]
admin_start = source.index('/* Printable ASCII, no spaces or colons')
admin_end = source.index('/* Site survey as JSON', admin_start)
implementation += '\n' + source[admin_start:admin_end]
constants = sorted(set(re.findall(r'\bCFG_[A-Za-z0-9_]+', implementation)) - {'CFG_get_str', 'CFG_get_strn', 'CFG_set_str', 'CFG_commit', 'CFG_NO_EVENT', 'CFG_save_user', 'CFG_telnet_allowed'})
defines = '#define CFG_NO_EVENT 999\n' + ''.join(f'#define {name} {i+1}\n' for i, name in enumerate(constants))
harness = (repo / 'tools/wifi_ui_test.c').read_text()
harness = defines + harness.replace('/* IMPLEMENTATION */', implementation)
with tempfile.TemporaryDirectory(prefix='tomada-wifi-tests-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_text(harness)
    subprocess.run(['gcc', '-std=gnu99', '-Werror=implicit-function-declaration', f'-I{repo}/ra305x_ap_adv/ra305x_router/init', f'-I{repo}/ra305x_ap_adv/ra305x_router/include', str(cfile), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
subprocess.run(['node', str(repo / 'tools/wifi_ui_test.js'), str(web / 'index.html')], check=True)
subprocess.run(['node', str(repo / 'tools/firewall_ui_test.js'), str(web / 'index.html')], check=True)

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
# firewall.js and group.js loaded by index.js on the first opening of the Traffic rules pane
# and of the Group tab)
parts = {name: (web / name).read_text(encoding='utf-8') for name in ('index.html', 'index.css', 'index.js', 'firewall.js', 'group.js')}
assert '<script' not in page.replace('<script src="/index.js"></script>', ''), 'no inline script in index.html'
assert '<style' not in page and '<link rel="stylesheet" href="/index.css">' in page
assert re.search(r'<script src="/index.js"></script>\s*</body>\s*</html>\s*$', page), 'index.js runs at the end of body, after the markup'
assert "s.src = '/firewall.js'" in parts['index.js'] and 'firewall.js' not in page, 'firewall.js is loaded only by the Traffic rules pane'
assert "s.src = '/group.js'" in parts['index.js'] and 'group.js' not in page, 'group.js is loaded only by the Group tab'
assert not (web / 'firewall.html').exists(), 'the traffic rules are a pane of the Network tab of the main page'
# tabs and cards: no Security or Wireless tab; every card a collapsible pane titled by its h2;
# Access first in System; Internet and Wi-Fi networks one form with a single submit
assert re.findall(r'data-tab="([^"]+)"', page) == ['status', 'network', 'vpn', 'group', 'maintenance', 'system']
assert page.count('<details class="pane"') == page.count('<summary><h2 id="h-')
assert '<section' not in page and re.findall(r'<details class="pane" open aria-labelledby="([^"]+)"', page) == ['h-status', 'h-uplink'], 'Overview and connection: panes open in the markup, first in Status'
tab_system = page[page.index('id="tab-system"'):]
assert re.findall(r'<h2 id="([^"]+)"', tab_system) == ['h-admin', 'h-telnet', 'h-name', 'h-led', 'h-btn', 'h-startup']
tab_group = page[page.index('id="tab-group"'):page.index('id="tab-maint"')]
assert re.findall(r'<h2 id="([^"]+)"', tab_group) == ['h-group', 'h-grp-share', 'h-grp-state', 'h-grp-peers'], 'Group tab: role, shared settings, state, devices'
form = page[page.index('<form id="setup-form"'):]
form = form[:form.index('</form>')]
assert 'id="h-internet"' in form and 'id="h-networks"' in form and form.count('type="submit"') == 1
assert 'form="setup-form"' not in page and 'wifi-form' not in page + parts['index.js']
assert 'details.pane>summary' in parts['index.css'] and 'prefers-color-scheme:dark' in parts['index.css']
script = parts['index.js'] + parts['firewall.js'] + parts['group.js']
js_ids = {i for i in re.findall(r"\$\('([^']+)'\)", script) if not i.endswith('-') and not re.match(r'net\d-', i)}  # netN-* are built by the script
assert js_ids <= parser.ids, js_ids - parser.ids
assert parser.modes == {'cable', 'wifi'}
assert 'lang="en"' in page and not re.search('[\u3400-\u9fff]', page)
assert 'href="/llms.txt"' in page and (web / 'llms.txt').is_file() and not (web / 'agent_api.txt').exists()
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
    cfile.write_text(scaffold.replace('/* IMPLEMENTATION */', policy + '\n' + fragment))
    subprocess.run(['gcc', '-std=gnu99', '-Werror=implicit-function-declaration', str(cfile), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True)

# Reproduce the cold-boot regression with a legacy static-IP profile.
lan_source = (repo / 'ra305x_ap_adv/ra305x_router/init/lan_start.c').read_bytes().decode('latin1')
start = lan_source.index('static int lan_ip_mode(int ipmode)')
end = lan_source.index('\n}', start) + 2
fragment = lan_source[start:end]
harness = '#include <assert.h>\n#define CFG_SYS_OPMODE 1\n#define CFG_WLN_ApCliEnable 2\nstatic int test_opmode, test_apcli;\nstatic int CFG_get(int id,int *out){*out=id==CFG_SYS_OPMODE?test_opmode:test_apcli;return 0;}\n' + fragment + '\nint main(void){test_apcli=0;test_opmode=2;assert(lan_ip_mode(1)==0);test_opmode=3;assert(lan_ip_mode(1)==0);assert(lan_ip_mode(0)==0);test_opmode=1;assert(lan_ip_mode(1)==1);test_apcli=1;test_opmode=2;assert(lan_ip_mode(1)==1);assert(lan_ip_mode(0)==0);test_opmode=3;assert(lan_ip_mode(1)==0);return 0;}\n'
with tempfile.TemporaryDirectory(prefix='tomada-dhcp-tests-') as temp:
    cfile=Path(temp)/'test.c';binary=Path(temp)/'test'
    cfile.write_text(harness)
    subprocess.run(['gcc',str(cfile),'-o',str(binary)],check=True)
    subprocess.run([str(binary)],check=True)
print('PASS: bridged AP/repeater cold boot uses DHCP despite a legacy static-IP setting; WISP router keeps a static LAN')

# WireGuard protocol core (wg/wg_proto.c): keyed BLAKE2s KAT and TAI64N.
# Interop with a real wg0: wg_host_test <priv> <pub> <ip> <port> <tunnel-src> <ping-dst>
router = repo / 'ra305x_ap_adv/ra305x_router'
with tempfile.TemporaryDirectory(prefix='tomada-wg-tests-') as temp:
    binary = Path(temp) / 'wg_host_test'
    sources = [repo / 'tools/wg_host_test.c', router / 'wg/wg_proto.c'] + [router / 'crypto' / f for f in ('blake2s.c', 'c25519.c', 'aead.c', 'sha2.c')]
    subprocess.run(['gcc', '-O2', '-std=gnu99', '-Wall', f'-I{router}/crypto', f'-I{router}/wg', '-o', str(binary)] + [str(f) for f in sources], check=True)
    subprocess.run([str(binary), '--selftest'], check=True)

# mDNS responder parsing and answers (init/mdns.c)
with tempfile.TemporaryDirectory(prefix='tomada-mdns-tests-') as temp:
    binary = Path(temp) / 'mdns_test'
    subprocess.run(['gcc', '-std=gnu99', '-Wall', '-DMDNS_HOST_TEST', f'-I{router}/init', '-o', str(binary), str(repo / 'tools/mdns_test.c')], check=True)
    subprocess.run([str(binary)], check=True)

# Console log ring and syslog server parsing (init/logbuf.c)
with tempfile.TemporaryDirectory(prefix='tomada-log-tests-') as temp:
    binary = Path(temp) / 'logbuf_test'
    subprocess.run(['gcc', '-std=gnu99', '-Wall', '-DLOGBUF_HOST_TEST', f'-I{router}/init', '-o', str(binary), str(repo / 'tools/logbuf_test.c')], check=True)
    subprocess.run([str(binary)], check=True)

# Network schedule (init/sched.c)
with tempfile.TemporaryDirectory(prefix='tomada-sched-tests-') as temp:
    binary = Path(temp) / 'sched_test'
    subprocess.run(['gcc', '-std=gnu99', '-Wall', '-DSCHED_HOST_TEST', f'-I{router}/init', '-o', str(binary), str(repo / 'tools/sched_test.c')], check=True)
    subprocess.run([str(binary)], check=True)

# LED functions (init/led_func.c) and the LED night setting (init/sched.c)
with tempfile.TemporaryDirectory(prefix='tomada-led-tests-') as temp:
    binary = Path(temp) / 'led_func_test'
    subprocess.run(['gcc', '-std=gnu99', '-Wall', '-DSCHED_HOST_TEST', '-DLED_FUNC_HOST_TEST', f'-I{router}/init', f'-I{router}/include', '-o', str(binary), str(repo / 'tools/led_func_test.c')], check=True)
    subprocess.run([str(binary)], check=True)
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
    subprocess.run(['gcc', '-std=gnu99', '-Wall', '-DLED_FUNC_HOST_TEST', '-DBTN_FUNC_HOST_TEST', f'-I{router}/init', f'-I{router}/include', '-o', str(binary), str(repo / 'tools/btn_func_test.c')], check=True)
    subprocess.run([str(binary)], check=True)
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

# Wi-Fi access lists (init/wifi_acl.c): parsing, keys, lockout checks; keys, card, CGI, apply, docs
with tempfile.TemporaryDirectory(prefix='tomada-acl-tests-') as temp:
    binary = Path(temp) / 'wifi_acl_test'
    subprocess.run(['gcc', '-std=gnu99', '-Wall', '-DWIFI_ACL_HOST_TEST', f'-I{router}/include', '-o', str(binary), str(repo / 'tools/wifi_acl_test.c')], check=True)
    subprocess.run([str(binary)], check=True)
acl_keys = ['WIFI_BLOCK2', 'WIFI_BLOCK3', 'WIFI_BLOCK4', 'WIFI_BLOCK5', 'WIFI_ALLOW1', 'WIFI_ALLOW2', 'WIFI_ALLOW3', 'WIFI_ALLOW4', 'WIFI_ALLOW5', 'WIFI_ALLOWNET']
for idx, key in enumerate(acl_keys, 200):
    assert re.search(rf'#define CFG_SYS_{key}\s+CFG_SYS_\({idx},CFG_TYPE_STR\)', cfg_id), f'CFG_SYS_{key}'
    assert f'CFG_STR_ENTRY_( SYS_{key} )' in (router / 'cfg/cfg_data.c').read_text()
    assert re.search(rf'^SYS_{key}=$', (router / 'config/ap_router/outline/profile.txt').read_text(), re.M)
assert 'wifi_acl.o' in (router / 'init/Makefile').read_text()
acl_card = page[page.index('id="h-clacc"'):page.index('id="tab-vpn"')]
assert all(f'id="{i}"' in acl_card for i in ('acl-nets', 'acl-save', 'allowed-list', 'blocked-list', 'acl-mac', 'acl-name', 'acl-allow', 'acl-block', 'acl-add-msg'))
assert 'private Wi-Fi address' in acl_card and 'not someone determined' in acl_card
lan = (router / 'init/lan_start.c').read_text(errors='replace')
apply_acl = lan[lan.index('void wlan_apply_runtime(void)'):lan.index('extern void sched_net_reset(void);')]
assert apply_acl.index('"AccessPolicy=0"') < apply_acl.index('"ACLClearAll=1"') < apply_acl.index('"ACLAddEntry=%s"'), 'policy off while the list is rebuilt'
assert 'acl_allow_nets()' in apply_acl and 'CFG_SYS_WIFI_BLOCK' not in apply_acl
assert '!strcmp(action,"wifiaccess")' in cgi_src and 'acl_lockout(' in cgi_src and 'wifi_ui_requester(req, me)' in cgi_src
assert '"ERROR: OP must be disconnect, block, allow or remove"' in cgi_src and 'unblock' not in cgi_src[cgi_src.index('!strcmp(action,"client")'):cgi_src.index('!strcmp(action,"wifiaccess")')]
assert '### Wi-Fi access lists' in llms_txt and 'ALLOW_NETS' in llms_txt and 'OP=<disconnect|block|allow|remove>' in llms_txt and '"mac;mac"' not in llms_txt
print('PASS: Wi-Fi access lists (parsing, keys, lockout checks, card, CGI, apply order, docs)')

# ping reply: show_icmp gets the destination sockaddr, not the IP address as a pointer (crash on any reply)
ping_src = (router / 'lib/ping.c').read_text(errors='replace')
assert 'show_icmp(packet, cc, &from, to);' in ping_src and 'show_icmp(packet, packetlen, &from, dst)' not in ping_src
# the probe buffer aligned (an odd offset meant unaligned accesses: exception at every ping and traceroute)
assert 'char outpack[256] __attribute__((aligned(8)));' in ping_src and 'pinger_outpack_aligned' in ping_src
print('PASS: ping and traceroute probes (aligned packet buffer, reply handled without reading memory at the IP address)')

# this repository (patches, tools, .gitignore): next to the source tree, or /router in the build container
repo_dirs = [d for d in (repo.parent, Path('/router')) if (d / 'patches').is_dir()]

# Startup script executor (cli/cmd_boot.c) with a fake command tree
with tempfile.TemporaryDirectory(prefix='tomada-boot-tests-') as temp:
    binary = Path(temp) / 'cli_boot_test'
    subprocess.run(['gcc', '-std=gnu99', '-Wall', '-DCLI_BOOT_HOST_TEST', f'-I{router}/cli', '-o', str(binary), str(repo / 'tools/cli_boot_test.c')], check=True)
    subprocess.run([str(binary)], check=True, stdout=subprocess.PIPE)
    print('PASS: startup script command-tree walk, results and isolation from the config')

# Routed networks and isolation rules (init/net_extra.c)
with tempfile.TemporaryDirectory(prefix='tomada-net-tests-') as temp:
    binary = Path(temp) / 'net_extra_test'
    subprocess.run(['gcc', '-std=gnu99', '-DNET_EXTRA_HOST_TEST', f'-I{router}/init', f'-I{router}/include', '-o', str(binary), str(repo / 'tools/net_extra_test.c')], check=True)
    subprocess.run([str(binary)], check=True, stdout=subprocess.PIPE)
    print('PASS: routed networks, address parsing and isolation rules (reach list, Internet, device access, via WireGuard, network 1 in bridge setups)')

# Traffic rules (init/fw_rules.c): parsing, checks and the IPFilter lines
with tempfile.TemporaryDirectory(prefix='tomada-fw-rules-') as temp:
    binary = Path(temp) / 'fw_rules_test'
    subprocess.run(['gcc', '-std=gnu99', '-Wall', '-DFW_RULES_HOST_TEST', f'-I{router}/init', f'-I{router}/include', '-o', str(binary), str(repo / 'tools/fw_rules_test.c')], check=True)
    subprocess.run([str(binary)], check=True)

# Port forwarding (init/port_fwd.c): parsing, checks and the rdr and filter lines
with tempfile.TemporaryDirectory(prefix='tomada-port-fwd-') as temp:
    binary = Path(temp) / 'port_fwd_test'
    subprocess.run(['gcc', '-std=gnu99', '-Wall', '-DPORT_FWD_HOST_TEST', f'-I{router}/init', f'-I{router}/include', '-o', str(binary), str(repo / 'tools/port_fwd_test.c')], check=True)
    subprocess.run([str(binary)], check=True)

# Static routes (init/static_rt.c): parsing, checks and the RT_ENTRY values
with tempfile.TemporaryDirectory(prefix='tomada-static-rt-') as temp:
    binary = Path(temp) / 'static_rt_test'
    subprocess.run(['gcc', '-std=gnu99', '-Wall', '-DSTATIC_RT_HOST_TEST', f'-I{router}/init', f'-I{router}/include', '-o', str(binary), str(repo / 'tools/static_rt_test.c')], check=True)
    subprocess.run([str(binary)], check=True)

# Group of nodes (init/group.c): what is shared, how a member applies it, sealed messages
with tempfile.TemporaryDirectory(prefix='tomada-group-') as temp:
    binary = Path(temp) / 'group_test'
    subprocess.run(['gcc', '-std=gnu99', '-Wall', '-DGROUP_HOST_TEST', f'-I{router}/init', f'-I{router}/include', f'-I{router}/crypto', '-o', str(binary),
                    str(repo / 'tools/group_test.c'), str(router / 'crypto/aead.c'), str(router / 'crypto/blake2s.c')], check=True)
    subprocess.run([str(binary)], check=True, stdout=subprocess.PIPE)
    print('PASS: group of nodes (shared settings and networks, what a member accepts, uplink following the shared network, member writes only the manifest, networks without gaps, sealed announcements and transfer, replay, when to fetch, commands, LAN check)')
    # the PC tool (tools/group_peer.py of this repository, outside the upstream tree) and the
    # firmware make the same bytes from the same values and open each other's messages
    peer = next((d / 'tools/group_peer.py' for d in repo_dirs if (d / 'tools/group_peer.py').is_file()), None)
    if peer is None:
        print('SKIP: group interop with tools/group_peer.py (the repository is not next to the source tree)')
    else:
        import importlib.util
        spec = importlib.util.spec_from_file_location('group_peer', peer)
        gp = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(gp)
        sealed = subprocess.run([str(binary), 'seal'], check=True, stdout=subprocess.PIPE, text=True).stdout
        out = dict(line.split(' ', 1) for line in sealed.splitlines() if line)
        key = gp.derive_key('interop test passphrase')
        gid = gp.group_id(key)
        blob = b'#GROUP_SET=fw;time\nSYS_TZ_OFFSET=60\n'
        mac, nm = bytes.fromhex('021122334455'), b'\x22' * 16
        fields = dict(fw='3.6.7', uplink=2, uptime=3600, accept=(0x09, 0x05), flags=8, rssi=-61, rate=144, clients=3, channel=6, cpu=12, mem_kb=1234)
        assert gp.announce(key, gid, 2, 7, b'\xab' * 16, mac, 'node-b', nonce=b'\x11' * 12, **fields).hex() == out['ann'], 'same announcement'
        assert gp.reply(key, gid, nm, 42, blob, 3, nonce=b'\x33' * 12).hex() == out['reply'], 'same reply'
        assert gp.request(gid, nm, mac).hex() == out['req'], 'same request'
        d = gp.parse_announce(key, gid, bytes.fromhex(out['ann']))
        assert d['role'] == 'member' and d['accept'] == 'wifi:1,3;time' and d['rssi'] == -61 and d['mem_kb'] == 1234 and d['fw'] == '3.6.7'
        assert gp.open_reply(key, gid, nm, bytes.fromhex(out['reply'])) == (42, 3, blob)
        ann = gp.announce(key, gid, 2, 7, b'\xab' * 16, mac, 'node-b', **fields)
        subprocess.run([str(binary), 'open', ann.hex(), gp.reply(key, gid, nm, 42, blob, 3).hex()], check=True, stdout=subprocess.PIPE)
        print('PASS: group interop with tools/group_peer.py (same announcement, request and reply bytes; each side opens the other)')

# 3.6.14: CFG_restore_text starts from the defaults (a key missing from the file is not kept)
cfgp_text = (router / 'cfg/cfg_prof.c').read_bytes().decode('latin1')
rs_start = cfgp_text.index('static int cfg_private_line(const char *l)')
rs_end = cfgp_text.index('void CFG_reset_default()')
with tempfile.TemporaryDirectory(prefix='tomada-cfg-restore-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_text((repo / 'tools/cfg_restore_test.c').read_text().replace('/* IMPLEMENTATION */', cfgp_text[rs_start:rs_end]))
    subprocess.run(['gcc', '-std=gnu99', '-Wall', '-Werror=implicit-function-declaration', str(cfile), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True)

# Request query table (httpd/src/http_api.c): no write past NUM_QUERYVAR entries, with 300 or 10000 '&'
api = (router / 'httpd/src/http_api.c').read_bytes().decode('latin1').replace('\r\n', '\n')
api_start = api.index('void query_init(http_req *req)')
api_end = api.index('\n}\n', api.index('void query_set(')) + 3
with tempfile.TemporaryDirectory(prefix='tomada-http-api-') as temp:
    cfile = Path(temp) / 'test.c'
    binary = Path(temp) / 'test'
    cfile.write_text((repo / 'tools/http_api_test.c').read_text().replace('/* IMPLEMENTATION */', api[api_start:api_end]))
    subprocess.run(['gcc', '-std=gnu99', '-Wall', str(cfile), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True)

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
    subprocess.run(['gcc', '-std=gnu99', '-Wall', *sanitize, str(cfile), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True)

# Stability fixes of 3.5.17: assertions on the sources that no host test can build
def c_function(text, signature):
    begin = text.index(signature)
    return text[begin:text.index('\n}\n', begin) + 3]

def source_of(rel):
    return (router / rel).read_bytes().decode('latin1').replace('\r\n', '\n')

ping_src = source_of('lib/ping.c')
assert 'snprintf(SavePingResult, sizeof(SavePingResult),' in ping_src and 'sprintf(SavePingResult' not in ping_src, 'the ping result is bounded'
assert 'from.sin_addr.s_addr == to->sin_addr.s_addr' in c_function(ping_src, 'int icmp_ping ('), 'only the queried host answers a ping'
sched_src = source_of('init/sched.c')
assert re.search(r'void sched_net_reset\(void\) \{ memset\(off_now, 0, sizeof off_now\); \}', sched_src)
wstart = c_function(source_of('init/lan_start.c'), 'int Wireless_start()')
assert wstart.index('net_extra_apply();') < wstart.index('sched_net_reset();') < wstart.index('return 0;'), 'Wireless_start forgets the schedule state at its end'
policy = c_function(source_of('init/net_extra.c'), 'static void policy_setup(')
assert 'memset(src, 0, sizeof src)' in policy and 'memcpy(wg_src_ifp, src, sizeof wg_src_ifp)' in policy and 'wg_src_eth = eth_ifp;' in policy
assert 'ip_policy_nexthop = any ? policy_nexthop : NULL;' in policy and policy.count('ip_policy_nexthop = NULL;') == 1, 'policy routing off when no network goes via WireGuard'
lan_changed = c_function(source_of('init/net_extra.c'), 'void net_extra_lan_changed(void)')
assert lan_changed.count('splimp()') == 2 and lan_changed.count('flush_fcache();') == 2 and lan_changed.count('splx(s);') == 2 and 'CFG_get(CFG_FW_EN, &val);' in lan_changed, 'firewall reload as in fw_rules_reload'
assert 'static unsigned char btn_stack[8192];' in source_of('init/btn_func.c')
httpd_src = source_of('httpd/src/httpd.c')
assert 'SO_SNDTIMEO' in httpd_src and 'HTTPD_SEND_TIMEOUT_S' in httpd_src, 'send timeout on the client socket'
httpd_write = c_function(httpd_src, 'int httpd_write(http_req *req, char *buf, int len)')
assert httpd_write.index('if (ferror(req->conn_fp))') < httpd_write.index('fwrite(') and 'shutdown(req->conn_fd, SHUT_WR)' in httpd_write, 'after a write error the rest of the answer is dropped'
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
assert apply_cgi.index('CFG_SYS_ADMPASS') < apply_cgi.index('group_key_derive'), 'a role needs an admin password'
assert '\\"group_managed\\"' in diag and 'CGI_group_state' in source_of('include/cgi_api.h')
print('PASS: 3.6.4 group of nodes in the firmware (keys 210-214, start, never-shared settings, endpoints, admin password)')
print('PASS: 3.6.5 Overview and connection panes')
# 3.6.7: protocol LVG2, what a member accepts (key 215), commands, save lock
assert re.search(r'#define CFG_SYS_GROUP_ACCEPT\s+CFG_SYS_\(215,CFG_TYPE_STR\)', cfg_ids) and len(re.findall(r'CFG_SYS_\(215,', cfg_ids)) == 1
assert 'CFG_STR_ENTRY_( SYS_GROUP_ACCEPT )' in source_of('cfg/cfg_data.c') and '\nSYS_GROUP_ACCEPT=\n' in source_of('config/ap_router/outline/profile.txt')
assert "{ 'L', 'V', 'G', '2' }" in group_src, 'protocol v2 magic'
commit = c_function(diag, 'static int cfg_commit_save(void)')
assert commit.index('group_cfg_lock();') < commit.index('CFG_commit') and 'group_cfg_unlock();' in commit, 'page saves and group saves do not overlap'
assert 'group_reboot_minutes()' in sched_src, 'members restart some minutes after the shared time'
for d in repo_dirs:
    gi = (d / '.gitignore').read_text().splitlines()
    assert '*.grp' in gi and '/log/' in gi, 'group packages (passwords) stay out of git'
    break
else:
    print('SKIP: .gitignore check (the repository is not next to the source tree)')
print('PASS: 3.6.7 group: protocol LVG2, accept key 215, commands, save lock, restart offset, package files outside git')
css = parts['index.css']
assert 'a.mini-link{' in css, 'group actions: small buttons, as in the clients table (one row since 3.6.12)'
print('PASS: 3.6.8 group device actions styled as the Wi-Fi client buttons')
# 3.6.9: stability and efficiency fixes that no host test can build
auth = source_of('websrc/auth/auth_v2/auth_check.c')
uc = c_function(auth, 'void user_config(int lan_updated, int wan_updated)')
assert 'char username[sizeof(userinfo[0].username)], passwd[sizeof(userinfo[0].passwd)];' in uc and 'CFG_get(' not in uc, 'admin credentials read into buffers of their size'
assert 'ip = htonl(ip);' in c_function(auth, 'static void auth_failed(unsigned int ip)'), 'the login limiter logs the address in network order'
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
group_src_new = source_of('init/group.c')
glock = c_function(group_src_new, 'void group_cfg_lock(void)')
assert 'g_cfg_depth++' in glock, 'the group lock is recursive'
assert 'boundary = req->content_type ? strstr(req->content_type, "boundary=") : NULL;' in source_of('init/httpd_config.c')
scan = c_function(diag, 'void CGI_wifi_scan(http_req *req)')
assert 'req->method != METHOD_POST' in scan and "fetch('/wifi_scan.html', {method: 'POST'" in parts['index.js'], 'the scan is POST only'
assert 'CGI_get_scan_result' not in diag and 'WEB_long_printf' not in api, 'the unused 10 KB stack printf is gone'
assert 'strcpy(out, first)' not in diag and 'wifi_ui_cat(out, NET_LIST_SZ, val)' in diag, 'list helpers bounded'
wg = source_of('wg/wg_ecos.c')
assert 'seed_renew_pending = 1;' in wg and 'uptime() >= SEED_RENEW_AFTER' in wg and wg.count('CFG_save_user()') == 1, 'the seed is not written at every boot'
assert 'mon_reboot_lost = 1;' in source_of('init/mon_task.c'), 'a restart is never lost on a full mailbox'
assert 'sched_due(last_min, now, at)' in sched_src and 'at == now) {' not in sched_src, 'a skipped minute does not skip the restart'
assert 'grp_read_all(s, req, sizeof req, cyg_current_time() + 200)' in group_src_new and 'memset(ctl->a.cmd_mac, 0, 6);' in group_src_new and 'grp_undo_end(1);' in group_src_new
assert 'a.uptime < g_peers[i].a.uptime' in group_src_new, 'a replayed announcement does not move a device'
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
    subprocess.run(['gcc', '-std=gnu99', '-Wall', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
assert "return auth_host_is_local(req->host) ? 0 : HTTP_FORBIDDEN;" in c_function(auth_src, 'int auth_check( http_req *req)'), 'without a password only an address or a .local name opens the page'
mon_src = source_of('init/mon_task.c')
reboot = mon_src[mon_src.index('if (cmd & MON_CMD_REBOOT)\n'):]
reboot = reboot[:reboot.index('sys_reboot();')]
assert 'CFG_commit(CFG_COM_SAVE)' not in reboot and reboot.index('mon_reboot_allowed()') < reboot.index('CFG_save_before_reboot();') < reboot.index('0xb0000034'), 'a restart waits for the firmware install and the config save'
cfg_src = source_of('cfg/cfg_prof.c')
before = c_function(cfg_src, 'void CFG_save_before_reboot(void)')
assert before.index('cfg_save_lock();') < before.index('CFG_save(0)') and 'cfg_save_unlock' not in before, 'the save lock stays taken until the reset'
rb_src = source_of('cli/ramboot.c')
assert 'rb_flashing = rb_install;' in rb_src and rb_src.index('rb_flashing = rb_install;') < rb_src.index('rb_flash_install(image,size)') < rb_src.index('rb_flashing = 0;'), 'the install is marked while it writes'
os_src = source_of('cli/cmd_os.c')
spi = c_function(os_src, 'static int os_spi_cmd(int argc , char* argv[])')
assert 'cyg_flash_program' not in spi and 'cyg_flash_erase' not in spi, 'no raw flash write or erase from the console'
eth_src = source_of('tcpip/sys/net/if_ethersubr.c')
bcheck = c_function(eth_src, 'fw_bridged_check(struct ifnet *ifp, struct mbuf **mp)\n{')
assert bcheck.index('s = splnet();') < bcheck.index('(*fr_checkp)(ip, hl, ifp, 0, &m)') < bcheck.index('splx(s);'), 'the bridged filter runs under the network lock'
fnat_src = source_of('ipfilter/ip_fastnat.c')
assert 'nat->nat_flags |= IPN_FCRECHECK;' in c_function(fnat_src, 'void flush_fcache(void)'), 'a reload marks every session'
chk = c_function(fnat_src, 'void nat_check_fcache(nat_t *nat, tcphdr_t *tcp)')
assert chk.index('if (nat->nat_flags & IPN_FCRECHECK)') < chk.index('IPN_FASTCACHE'), 'no fast path before the rules are passed again'
nat_src = source_of('ipfilter/ip_nat.c')
outc = c_function(nat_src, 'int ip_natout_change(ip, fin)')
assert outc.index('nat->nat_flags &= ~IPN_FCRECHECK;') < outc.index('nat_check_fcache(nat, tcp);'), 'the fast path comes back after the in and out rules'
for name in ('int ip_natin(ip, fin)', 'int ip_natout(ip, fin)'):
    assert 'IPN_FCRECHECK' not in c_function(nat_src, name), name
assert re.search(r'#define\s+IPN_FCRECHECK\s+0x00800000', source_of('ipfilter/include/ip_nat.h'))
print('PASS: 3.6.10 restart waits for flash writes, console spi wr/er refused, Host check without a password (DNS rebinding), bridged filter under splnet, NAT fast path only after the reloaded rules')

# ---- 3.6.11 ----
# 3.6.11 packet path (fork A): paste into tools/test_wifi_ui.py (uses source_of, c_function, re)
lst_src = source_of('ipfilter/ip_state.c')
recheck = c_function(lst_src, 'static int lst_recheck(lstate_t *ls, int rev, ip_t *ip, fr_info_t *fin, mb_t *m)')
assert recheck.count('lst_scan(ls, rev, ') == 2 and 'lst_scan(ls, rev, !ls->ls_out, ip, fin, m)' in recheck, 'a reload re-checks both directions'
assert recheck.index('(FR_PASS|FR_KEEPSTATE)) != (FR_PASS|FR_KEEPSTATE)') < recheck.index('other == NULL || other == LST_LOCAL') < recheck.index('lst_scan(ls, rev, !ls->ls_out'), 'the other list only on a known interface'
assert 'f.fin_fr = ipfilter[out][fr_active];' in c_function(lst_src, 'static u_32_t lst_scan(')
reclaim = c_function(lst_src, 'static void lst_reclaim(void)')
assert 'LST_RECLAIM_SPAN' in reclaim and 'lst_reclaim_at = (lst_reclaim_at + n) & (LST_HSIZE - 1);' in reclaim, 'a full table is not walked whole for every new flow'
fr_src = c_function(source_of('ipfilter/ip_fastnat.c'), 'static int fcache_routes(nat_t *nat)')
assert fr_src.index('nat->nat_flags &= ~IPN_FASTCACHE;') < fr_src.index('rtalloc1') < fr_src.index('nat->nat_rt = rt;') < fr_src.index('rtfree(old_rt);'), 'off the fast path before the routes change, old routes released last'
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
    subprocess.run(['gcc', '-std=gnu99', '-w', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
assert 'if (req->method == METHOD_POST && !http_post_unlocked(req)) {\n\t\tgroup_cfg_lock();\n\t\tdo_file(req);\n\t\tgroup_cfg_unlock();' in httpd_b, 'slow read-only POSTs only run without the lock'
assert 'CMD_PAGE) && req->method' not in httpd_b and 'CGI_do_cmd(req);' not in c_function(diag, 'int\tcgiFileMiss(http_req *req)'), 'the legacy CMD page is gone'
cgifunc = c_function(diag, 'char *cgiFunc(webpage_entry* fileptr, http_req *req)')
assert 'CGI_do_cmd(req)' not in cgifunc and 'legacy CMD request ignored' in cgifunc, 'CMD= is ignored on every page'
worker = c_function(diag, 'static void wifi_ui_worker(cyg_addrword_t arg)')
assert worker.index('group_cfg_lock();') < worker.index('CFG_save_user()') < worker.index('group_cfg_unlock();'), 'the Wi-Fi worker saves under the settings lock'
assert 'static char trace_host[64];' in diag and 'now_t - trace_at < 6000' in diag, 'traceroute resolves the name once per run'
assert 'if (startp + 2 > req->content->buf + req->content->len)' in c_function(hcfg_b, 'void process_multipart(http_req *req)')
auth_b = source_of('websrc/auth/auth_v2/auth_check.c')
ac = c_function(auth_b, 'int auth_check( http_req *req)')
assert 'auth_table_full = k == AUTH_FAIL_SLOTS;' in ac and ac.count('return HTTP_FORBIDDEN;') >= 3, 'a full limiter table still lets the right password in'
assert ac.index('auth_failed(req->ip);') < ac.index('if (auth_table_full)'), 'a wrong password from an unknown address gets 403 when the table is full'
uc_b = c_function(auth_b, 'void user_config(int lan_updated, int wan_updated)')
assert 'bzero(&(userinfo[i])' not in uc_b and uc_b.index('cyg_scheduler_lock();') < uc_b.index('userinfo[i] = u;') < uc_b.index('cyg_scheduler_unlock();'), 'credentials replaced in one step'
grp_b = source_of('init/group.c')
assert 'g->cats = GROUP_C_DEFAULT_ACCEPT;' in c_function(grp_b, 'int group_accept_parse(const char *s, struct group_set *g)')
assert re.search(r'#define GROUP_C_DEFAULT_ACCEPT\s+\(GROUP_C_ALL & ~\(GROUP_C_ADMIN \| GROUP_C_MAINT\)\)', source_of('include/group.h'))
gs_b = c_function(grp_b, 'static int grp_save(void)')
assert '!g_save_failed' in gs_b and 'g_save_failed = rc != 0;' in gs_b, 'a failed group save is written again'
pull_b = c_function(grp_b, 'static void grp_pull(struct grp_peer *ctl, char *buf)')
assert 'g_unsaved |= r.changed;' in pull_b and 'r.changed |= g_unsaved;' in pull_b and 'HTTPD_reconf = 1;' in pull_b, 'what a failed save needed is kept; admin credentials reach the web server'
serve_b = c_function(grp_b, 'static void grp_serve(int ls, char *buf)')
assert 'grp_write_by(s, (unsigned char *)buf, n, cyg_current_time() + 500)' in serve_b and 'grp_cmd_take' not in grp_b, 'reply deadline; command removed once delivered'
assert 'g_peers[k].ip == ip' in c_function(grp_b, 'static int grp_cmd_find(const unsigned char mac[6], unsigned long ip)'), 'a command goes only to the address its member announces from'
assert 'ioctl(s, FIONBIO, &on);' in c_function(grp_b, 'static int grp_write_by(int s, const unsigned char *b, int n, cyg_tick_count_t deadline)')
gjs = (web / 'group.js').read_text(encoding='utf-8')
assert "var DEFAULT_ACCEPT = 'wifi:1,2,3,4,5,6,7;clients;fw;time;dhcp';" in gjs and "if (accept === DEFAULT_ACCEPT) accept = '';" in gjs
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
    subprocess.run(['gcc', '-std=gnu99', '-Wall', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(cfile), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
assert re.search(r'#define DHCPC_LEASE_MAX_S\s+\(0x7fffffffUL / 100\)', dhcpc_src) and 'if (tag > DHCPC_LEASE_MAX_S)' in dhcpc_src
new_lease = c_function(dhcpc_src, 'static void new_lease(dhcpc_if *difp)')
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
assert erase.count('retval = raspi_wait_ready(950) ? CYG_FLASH_ERR_ERASE : CYG_FLASH_ERR_OK;') == 2 and 'retval = CYG_FLASH_ERR_OK;' not in erase
flsh_src = source_of('drivers/flshdrv.c')
ferase = c_function(flsh_src, 'int flsh_erase(unsigned int addr, unsigned int len)')
assert ferase.count('flsh_verify(') == 2 and 'if (rc != CYG_FLASH_ERR_OK) {' in ferase, 'program-back verified, a failed erase stops'
assert 'static int flsh_verify(cyg_flashaddr_t a, const char *p, unsigned int len)' in flsh_src

# time after the 2036 NTP rollover, seed saved under the group lock, random pool locked
wg_src = source_of('wg/wg_ecos.c')
assert 'ref == 0 || ref > secs) return -1;' in wg_src and 'secs >= 61505152UL' in wg_src and 'if (secs < 3900000000UL) return -1;' not in wg_src
renew = c_function(wg_src, 'static void seed_renew(void)\n{')
assert renew.index('group_cfg_lock();') < renew.index('CFG_set_str(CFG_SYS_RND_SEED, val);') < renew.index('CFG_save_user()') < renew.index('group_cfg_unlock();')
assert 'CFG_get_strn(CFG_SYS_GROUP_ROLE, role, sizeof role);' in wg_src, 'a group node renews its seed too'
rnd = c_function(source_of('crypto/sys_ecos.c'), 'long x_getrandom(void *b, size_t n)')
assert rnd.index('cyg_scheduler_lock();') < rnd.index('pool_ctr++;') < rnd.index('cyg_scheduler_unlock();') and rnd.index('blake2s_final(&x, pool_key);') < rnd.index('cyg_scheduler_unlock();')
assert 'renewed every boot' not in source_of('crypto/sys_ecos.c')
print('PASS: 3.6.11 system: no config erase without a backup copy, cut backup refused, bounded seed copy, buttons held at load ignored and no button restart in the first 2 minutes, alarm watchdog with a full timeout table, LAN DHCP retries never lost, DHCP T1/T2 clamped, log store with interrupts off, SPI erase errors, program-back verified, NTP era 1, seed under the group lock and on group nodes, locked random pool')

# 3.6.11: backup and restore up to 32000 bytes, CLI profile bound, accept help text, version
api_b = source_of('websrc/cgi/cgi_v2/cgi_api.c')
assert 'CFG_backup_text(buf, 32768)' in c_function(api_b, 'void CGI_config_backup(http_req *req)'), 'backup buffer'
assert 'len > 32000)' in c_function(api_b, 'void CGI_config_restore(http_req *req)'), 'restore limit'
assert re.search(r'#define\s+HTTPD_BODY_CONFIG_MAX\s+\(40\*1024\)', source_of('httpd/src/httpd.c')), 'restore body limit'
assert 'f.size > 32000' in parts['index.js']
assert 'CFG_write_prof(fb, CFG_PROFILE_LEN_MAX - 1024)' in source_of('cli/cmd_cfg.c'), 'room for the last item'
assert 'are taken only when ticked here' in source_of('websrc/web/index.html')
print('PASS: 3.6.11 settings backup and restore up to 32000 bytes, CLI profile bound, admin and maintenance opt-in text')
# Review fixes of 3.6.11
sntp = c_function(source_of('wg/wg_ecos.c'), 'static int sntp_ask(')
assert '(pkt[0] >> 6) == 3 || pkt[1] == 0' in sntp and 'ref == 0 ||' in sntp, 'SNTP: no LI 3, stratum 0 or zero timestamp'
assert sntp.index('pkt[1] == 0') < sntp.index('clock_base_unix = nu;')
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
assert re.search(r'if \(auth_table_full\) \{[^}]*cyg_thread_delay\(\d+\);[^}]*return HTTP_FORBIDDEN;', auth_src), 'limiter table full: wrong guesses are delayed'
kick = c_function(source_of('init/lan_start.c'), 'static void lan_dhcp_kick(')
assert kick.index('lan_dhcp_queued = 1;') < kick.index('mon_snd_cmd(MON_CMD_LAN_DHCPC)') < kick.index('lan_dhcp_queued = 0;'), 'queued set before the send, reset on failure'
assert re.search(r'lan_dhcp_active = 0;\s*lan_dhcp_queued = 0;\s*untimeout\(', source_of('init/lan_start.c')), 'static LAN: no DHCP chain left'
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
assert '#define AUTH_FAIL_SLOTS\t32' in source_of('websrc/auth/auth_v2/auth_check.c')
assert 'Fuck' not in source_of('init/httpd_config.c')
assert '(cyg_thread_entry_t *)mon_main' in source_of('init/mon_task.c')
assert '"lstate_full\\":%lu", fr_lstate_full' in source_of('websrc/cgi/cgi_v2/cgi_api.c')
res = c_function(source_of('init/health.c'), 'static void health_resources(void)')
assert 'fr_lstate_full != lstate_seen' in res and 'lstate_quiet = 10;' in res and 'health_event("State table full:' in res, 'state table pressure event, rate limited'
assert 'lstate_full' in source_of('websrc/web/llms.txt')
print('PASS: 3.6.12 DHCP manual timeout in ticks, WPS pin group GPIO, group commands locked, button reconnect vs Wi-Fi worker, entropy lock, fast NAT prototypes and NULL check, 32 login slots, state table pressure')

# 3.6.12: compact "Devices in the group" table (source assertions)
grp_head = re.search(r'<table id="grp-table"[^>]*><thead><tr>(.*?)</tr></thead>', parts['index.html']).group(1)
assert re.findall(r'<th>([^<]*)</th>', grp_head) == ['Device', 'Address', 'Uplink', 'Clients', 'Load', 'Firmware', 'Accepts', 'State', 'Actions'], 'group table header: Role, Channel and Up columns merged'
assert "cell(tr, p.role)" not in parts['group.js'] and "p.channel ? String(p.channel)" not in parts['group.js'], 'no separate Role/Channel cells'
assert "cell(tr, p.name || p.mac, p.role)" in parts['group.js'], 'role under the device name'
assert "' \u00b7 ch ' + p.channel" in parts['group.js'], 'channel joined to the uplink text'
assert "function memText(kb)" in parts['group.js'] and "'up ' + uptime(p.uptime)" in parts['group.js'], 'compact load, uptime under the firmware'
assert "className = 'grp-acts'" in parts['group.js'], 'actions in one row container'
assert re.search(r'\.grp-acts\{display:flex;flex-wrap:wrap', parts['index.css']), 'actions side by side'
assert '#grp-table td.c-btn button' not in parts['index.css'], 'buttons no longer stacked full width'
print('PASS: 3.6.12 compact group devices table')

# 3.6.13: light backlog items (group command slot, memory text, idle deadline, peer default; empty state table, dead code, lan_start/net_rt warnings, SPI program errors, port range from 1)
# 3.6.13: group light fixes (source assertions)
serve_b = c_function(grp_src, 'static void grp_serve(int ls, char *buf)')
find_b = c_function(grp_src, 'static int grp_cmd_find(const unsigned char mac[6], unsigned long ip)')
assert 'cyg_current_time() + 200)' in serve_b and 'cyg_current_time() + 300)' not in serve_b, 'idle connection: 2 s read deadline'
assert 'listen(s, 4) < 0' in c_function(grp_src, 'static int grp_tcp_listen(void)'), 'listen backlog 4'
assert 'cmd = g_cmds[i].cmd;' in find_b and 'return cmd;' in find_b and 'slot' not in find_b, 'the command is copied under the lock'
assert 'slot' not in serve_b and 'cmd = grp_cmd_find(mac, from.sin_addr.s_addr);' in serve_b, 'no slot used after the unlock'
assert re.search(r'cyg_scheduler_lock\(\);\n\t+for \(i = 0; i < GROUP_PEERS; i\+\+\)\n\t+if \(g_cmds\[i\]\.cmd == cmd && !memcmp\(g_cmds\[i\]\.mac, mac, 6\)\)', serve_b), 'the delivered command is cleared by MAC under the lock'
assert "(p.mem_kb == null ? '' : ' · ' + memText(p.mem_kb) + ' free')" in parts['group.js'], 'no "undefined KB" for a peer without memory'

assert peer is None or 'accept=(0x2F, 0x7F)' in peer.read_text(), 'the PC peer announces the firmware default accept (all but admin and maintenance)'
# 3.6.13: light system fixes (source assertions)
ipst_src = source_of('ipfilter/ip_state.c')
assert 'if (fr_lstate_num == 0)' in c_function(ipst_src, 'void fr_lstate_expire(void)') and c_function(ipst_src, 'void fr_lstate_expire(void)').index('fr_lstate_num == 0') < c_function(ipst_src, 'void fr_lstate_expire(void)').index('SPL_NET(s)'), 'the idle expiry does not walk the buckets'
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
assert re.search(r'#define\s+SYS_INTERNEL_VER_STR\s+"3\.6\.14"', source_of('include/version.h'))
print('PASS: 3.6.13 group command copied under the lock, load without memory, 2 s idle deadline and backlog 4, peer default accept; dead code removed, lan_start and net_rt declarations, SPI program errors, port range from 1, version')

# 3.6.13: critical review fixes (incomplete install blocks restarts, failed saves keep the change count, factory reset saves, firewall reload under splimp, SPI wait by time and BP3 bit, login after a password change, 2 s group idle deadline, SNTP era 1 check, 32 timeouts)
# 3.6.13 flash and restart fixes (review findings 1, 2, 6, 9)
# firmware install that did not complete: sticky flag, restart refused, wait without a cap
rb_src = source_of('cli/ramboot.c')
geometry = c_function(rb_src, 'static int rb_flash_geometry(unsigned int size, int erase)')
install = c_function(rb_src, 'static int rb_flash_install(const unsigned char *image, unsigned int size)')
assert 'static volatile int rb_fw_incomplete;' in rb_src and rb_src.count('rb_fw_incomplete = 0;') == 1 and rb_src.count('rb_fw_incomplete = 1;') == 1, 'one place sets the flag, one clears it'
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
assert 'WEB_printf(req, ",\\"incomplete\\":%d}}", ramboot_fw_incomplete());' in api_src and 'extern int ramboot_fw_incomplete(void);' in api_src, 'wifi_state firmware.incomplete'
assert 'state.firmware && state.firmware.incomplete' in parts['index.js'] and 'The firmware install did not complete' in parts['index.js'] and "'bad')" in parts['index.js'][parts['index.js'].index('state.firmware.incomplete'):][:420], 'red message on the status page'
llms_src = source_of('websrc/web/llms.txt')
assert 'incomplete (1 when an installation started erasing' in llms_src and 'firmware.incomplete stays 1' in llms_src
# a refused or failed save keeps the pending changes; factory reset always writes
cfg_src = source_of('cfg/cfg_prof.c')
save_fn = c_function(cfg_src, 'int CFG_save(int id)')
assert re.search(r'\n    if \(!rc\)\n        cfg_update_cnt=0;\n', save_fn) and save_fn.count('cfg_update_cnt') == 1, 'the counter is cleared only by a save that wrote'
assert save_fn.index('if (rc) {') < save_fn.index('cfg_update_cnt=0;') and save_fn.index('free(snap);') < save_fn.index('cfg_update_cnt=0;')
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
assert 'raspi_wait_ready(950)' in spi_src and wait.index('raspi_read_sr(&sr)') < wait.index('return 0;') < wait.index('flash: not ready after')
# 3.6.13 review fixes: login limiter during a refusal, group read deadline, SNTP era 1, timeout table
auth_fx = source_of('websrc/auth/auth_v2/auth_check.c')
assert 'auth_refused = s >= 0 && auth_fail[s].until > now;' in auth_fx, 'a refused address is still checked'
_nocred = auth_fx.index('if (auth_refused && (req->authorization')
assert _nocred < auth_fx.index('goto send_auth') and 'cyg_thread_delay' not in auth_fx[_nocred:auth_fx.index('goto send_auth')], 'refused without credentials: 403 at once'
assert 'if (auth_refused)\n\t\t\treturn HTTP_FORBIDDEN;' in auth_fx, 'refused with a wrong password: 403 at once (one check a second)'
assert auth_fx.index('auth_failed(req->ip);') < auth_fx.index('if (auth_refused)\n\t\t\treturn HTTP_FORBIDDEN;'), 'a wrong password during a refusal still counts'
assert 'auth_fail[s].until = 0;' in auth_fx, 'right password clears the refusal'
group_fx = source_of('init/group.c')
assert 'grp_read_all(s, req, sizeof req, cyg_current_time() + 200)' in group_fx and 'cyg_current_time() + 100)' not in c_function(group_fx, 'static void grp_serve(int ls, char *buf)'), 'idle connection: 2 s read deadline'
wg_fx = source_of('wg/wg_ecos.c')
assert 'if (secs < 3900000000UL) {' in wg_fx and 'ref == 0 || ref > secs' in wg_fx and 'secs >= 61505152UL' in wg_fx, 'SNTP era 1 needs an era 1 reference timestamp'
assert re.search(r'#define NTIMEOUTS 32\b', source_of('tcpip/os/timeout.c')), 'timeout table: 32 slots'
print('PASS: 3.6.13 critical review fixes: restarts refused after an incomplete install and never cut an install, failed saves keep pending changes, factory reset always saves, firewall reload under splimp, SPI wait by time and no BP3 false error, login after a password change, 2 s idle group deadline, SNTP era 1 reference check, 32 timeout slots')
# 3.6.13: second review of patch 0032 (modules started again after a late refused restart, refused logins checked once a second without blocking)
assert final_reboot.index('mon_reboot_allowed()') < final_reboot.index('(cmd & ~0xff) | MON_CMD_INIT') < final_reboot.index('continue;'), 'a late refused restart starts the stopped modules again'
auth_r2 = source_of('websrc/auth/auth_v2/auth_check.c')
assert 'time_t tried;' in auth_r2 and 'if (auth_fail[s].tried == now)' in auth_r2 and 'auth_fail[s].tried = now;' in auth_r2, 'a refused address gets one password check a second'
print('PASS: 3.6.13 second review: modules restarted after a late refused restart, refused logins checked once a second without blocking the HTTP thread')
# 3.6.14: CGI and page improvements
api14 = source_of('websrc/cgi/cgi_v2/cgi_api.c')
scan14 = c_function(api14, 'void CGI_wifi_scan(http_req *req)')
assert 'if (req->method != METHOD_POST) { WEB_printf(req,"ERROR: POST required"); return; }' in scan14 and 'POST required\\",\\"raw' not in scan14, 'a GET of the scan answers as the other POST-only pages'
ds14 = api14[api14.index('wifi_ui_get_uplink(sc, &ul)'):]
ds14 = ds14[:ds14.index('else\n            WEB_printf(req, ",\\"uplink\\":null");')]
assert '\\"connected\\"' not in ds14 and 'ul.connected' not in ds14 and '\\"tx\\":%u,\\"rx\\":%u}' in ds14, 'device_state.uplink has no always-zero connected field'
assert 'd.uplink.connected' not in parts['index.js'], 'the page does not use uplink.connected'
rst14 = c_function(cfgp_text, 'int CFG_restore_text(char *buf, int n)')
assert rst14.index('CFG_init_prof();') < rst14.index('CFG_read_prof(buf, n)') and 'CFG_SYS_WG_KEY' in rst14 and 'CFG_SYS_RND_SEED' in rst14 and 'cfg_update_cnt = 1;' in rst14, 'restore: defaults first, device key and seed kept, save pending'
fw14 = c_function(api14, 'void CGI_fw_apply(http_req *req)')
assert fw14.index('CFG_get_strn(FW_RULE_CFG(i), line, sizeof line);') < fw14.index('if (!strcmp(line, want)) continue;') < fw14.index('CFG_set_str(FW_RULE_CFG(i), (char *)want)'), 'fw_apply writes only the rules that changed'
assert 'CFG_set_str(FW_RULE_CFG(i), i < n ? out[i] : "")' not in fw14, 'fw_apply no longer sets every rule key'
grp14 = c_function(api14, 'void CGI_group_apply(http_req *req)')
assert 'WEB_query(req,"FORGET")' in grp14 and 'FORGET=1 needs ROLE=off' in grp14 and 'CFG_SYS_GROUP_KEY, CFG_SYS_GROUP_SET' in grp14, 'group_apply: FORGET=1 with ROLE=off drops the passphrase and the shared set'
assert 'id="grp-forget"' in page and 'Forget key' in page and "body.set('FORGET', '1')" in parts['group.js'], 'Group tab: Forget key'
assert 'id="admin-open-warn"' in page and "$('admin-open-warn').hidden = !!state.admin_password_set;" in parts['index.js'] and 'download the settings backup' in page, 'Access: a clear warning without an admin password'
assert 'first 10 minutes after power-up' in page and 'happens the next day' in page, 'Automatic restart: the 10 minute rule and the next-day rule'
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
assert re.search(r"extra\[0\] = '\\0';\s*(?:/\*.*?\*/\s*)?snprintf\(extra,", httpd_src, re.S), 'do_file terminates extra[] before diag_snprintf'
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
