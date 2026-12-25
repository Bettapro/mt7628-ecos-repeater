# mt7628-ecos-repeater

Alternative eCos firmware for a generic MT7628KN Wi-Fi plug repeater
(board HX7628_L2, 8 MB RAM, 2 MB SPI flash, U-Boot 1.1.3 with menu 1-9).
Based on the MediaTek/Ralink eCos SDK published as `icplus/mtk7628_eCos`.

## What changed from the SDK
- Builds on a current Ubuntu runner (GitHub Actions, see `.github/workflows/build.yml`).
- Console at 57600 baud, correct UART TX address for MT7628.
- Telnet CLI (port 23) accepts LF, CR, CR+LF and CR+NUL as Enter.
- LAN uses DHCP in AP / repeater modes; DHCP retries until a lease arrives.
- **Rescue address**: `192.168.11.1/24` is added to the LAN unless a NAT network
  already uses its range (then another free address is used, or none: see the
  log). If no DHCP lease arrives it becomes the primary address at once (default;
  `SYS_RESCUE_WAIT` can set 30 s, 2 min or never), so a PC with a static
  `192.168.11.x` on the cable can reach the device.
- **Reset button** (GPIO45, active low): short press reboots; hold 5 s or more and
  release restores factory defaults *and saves them to flash*.
- Factory defaults: Ethernet router mode, open network `Extender-<Wi-Fi MAC>` at
  `192.168.11.1/24` with DHCP server, no admin password, Telnet off.
- English web UI for AP / repeater setup, `/llms.txt`.
- `ramboot` CLI command: download a uImage by TFTP and boot it from RAM, or
  install it to the firmware partition only (`ramboot install <tftp-ip> <file> CONFIRM-FLASH`).
  U-Boot, its environment, the config sector and the Wi-Fi calibration are never touched.
- Hardware watchdog kept alive; a test image that hangs falls back to the flash image.

## LV-WR01M support and improvements (since version 3.2.0)

Developed and tested on an **LV-WR01M-V1.1** repeater (MT7628KN, 8 MB RAM,
GigaDevice GD25Q16C 2 MB flash, reset button on GPIO38). The original HX7628_L2
board is still supported: `BOARD_LV_WR01M` in `include/board_profile.h`
(1 = LV-WR01M, 0 = HX7628_L2). Version numbers start at 3.2.0 (3.1.0.0 was this
repository); `SYS_INTERNEL_VER_STR` in `include/version.h`.

### Hardware
- GD25Q16C in the SPI flash table (the probe fell back to a 4 MB part and
  `ramboot install` refused the geometry).
- Reset button on GPIO38 for the LV-WR01M; fixed operator precedence in
  `~0x1<<n`, which cleared GPIO direction bits 0-13 instead of one bit.

### Stability
- **Thread stacks**: driver DSRs run on the interrupted thread's stack (no
  separate interrupt stack), and under load the 3 KB `sched` stack overflowed
  into its own thread object (`Except 2: TLBL`, then a watchdog reset).
  `sched`, `syslog` and `cpuload` 8 KB; DHCP client and network threads 6 KB;
  watchdog thread 4 KB.
- **Corrupted TCP data over Wi-Fi** (`os/ecos/rbus_main_end.c`): the driver
  wrote the Ethernet/IP/TCP headers into the free space in front of the data,
  inside a cluster shared with the socket send buffer, overwriting earlier
  unacknowledged data; pages, the log and the settings file sometimes arrived
  with pieces of headers in them. Shared clusters are now copied (`M_WRITABLE`).
- **Thread watchdog**: `httpd`, `mon`, `sched` and the network alarm thread
  report liveness; if one is silent for 300 s the hardware watchdog is no longer
  fed and the device restarts.
- **Uplink watchdog**: restart after N minutes without the main router
  (default 10, at most once an hour).
- **Configuration backup copy** in the last flash sector, used at boot when the
  main copy is missing or has a bad checksum.
- Resource warnings (memory, stacks, network buffers) as events and log lines;
  SNTP with fallback servers and retries; larger `CFG_get_str` buffers (it copies
  without a length limit).

### Wi-Fi uplink
- **One MAC address towards the main router** (Network > Internet > Advanced,
  `UPLINK_MAT=1`): the driver's MAT (MAC address translation, like relayd on
  OpenWrt) instead of MAC repeater, so the main router sees one station and runs
  one group key exchange. With MAC repeater the MT7628 can fail the main link's
  group key rekey after a client reconnects (reason 16 every rekey interval).
  The DHCP broadcast flag is forced again in MAT mode, so clients still get their
  address from the main router.
- Uplink drop reasons and group key exchanges in the log; PMK dumps removed;
  repetitive per-connection driver messages moved to TRACE.

### Network and security
- Fixed device address in bridged mode, with DNS loaded from the saved
  settings; configurable rescue address (`SYS_RESCUE_IP`), used as the
  device's address at once when no DHCP lease arrives (or after 30 s, 2 min,
  or never: `SYS_RESCUE_WAIT`); the original firmware had no address at all for
  the first 2 minutes.
- DHCP reservations (MAC to address, up to 16) for this device's DHCP servers:
  the main one (router and gateway modes, as static leases) and the NAT
  networks' one (`dhcps_net.c`).
- Traceroute from the page, one row per hop (`icmp_trace_hop()` in `lib/ping.c`).
- Interface counters: frames forwarded by the bridge are now counted as
  received (only frames for the device itself were); 64-bit totals that do not
  wrap at 4 GB, with a reset button.
- On/off switch for every Wi-Fi network: 2-7 stop broadcasting, network 1
  (needed by the Wi-Fi uplink) becomes hidden and closed; all off = Wi-Fi uplink
  to Ethernet port only.
- Wi-Fi region, time zone with automatic EU summer time, Telnet off switch,
  scheduled daily restart.
- Login rate limiting (web and Telnet), CSRF check on POST, settings no longer
  changed by `CMD=` on a GET, passwords not printed to the log.
- Wi-Fi clients: minimum signal, speed limit per client (download/upload),
  disconnect and block, each with the matching 802.11 reason code (weak
  signal 34, disconnect and block 2; the driver sent 3, 8 and 37); radio standards b/g/n, g/n or n with matching basic
  rates, protection and guard interval.

### Web page
- Redesigned page (Status, Network, VPN, System) with a wider desktop layout and
  phone layout.
- Status: connection to the main router (signal quality and one-hour signal
  history kept on the device), overview of the active options, device (CPU,
  memory, network buffers, connections, stack headroom, firmware space,
  interface traffic), Wi-Fi clients (name and IP from DHCP, ARP, mDNS and
  NetBIOS; rates and PHY both ways), recent events.
- **Traffic history** (last hour) for interfaces and for clients, recorded by
  the page at every refresh and kept in the browser (the device stores nothing):
  All/download/upload, all items (clients stacked) or one item (two lines).
- Logging options: quiet serial console after N minutes, Wi-Fi driver message
  level, 32 KB log ring, remote syslog.
- Largest page served raised to 192 KB (`init/config_options.c`); the build
  stops if a page is larger (build script that comes with the patches).

### Firmware update over HTTP
`/firmware_apply.html?ACTION=check|test|install` also works when the page does
not load. With curl, disable `Expect: 100-continue`, which this web server does
not answer (otherwise curl fails with error 26):

    curl -u admin -H "Expect:" -F "firmware=@image.img" "http://<device>/firmware_apply.html?ACTION=test"

`test` runs the image in RAM (a restart returns to the installed firmware);
`install` writes only the firmware partition. Always test before installing.

### Build fixes
- Build time stored as real UNIX time (the Makefile added 8 hours).
- Build on a pinned upstream commit; repository tests are blocking.

## Build
Push to any branch; the artifact `firmware` holds `eCos_runner.img` (uImage, load/entry 0x80500000).

## Test without flashing
From a running build: `python3 tools/ramboot_client.py <device-ip> <tftp-ip> eCos_runner.img --boot`.
Always test in RAM before installing.

## Default credentials
None: after a factory reset the web page has no password and the Wi-Fi network is
open. Set an admin password (user `admin`) and a Wi-Fi password at once. Telnet
stays closed until both are set.

No warranty. Keep a full flash backup before installing anything.
