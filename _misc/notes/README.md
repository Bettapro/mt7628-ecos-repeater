# Version diary: index

One file per version, moved unchanged from `NOTE.md` (owner request of 10/12/2026; backlog item B62). 
Each file is the work diary of that release: what changed, build data, what was and was not tried on the device. 
The current material (hardware, flash layout, procedures, lessons learned) stays in [`NOTE.md`](../../NOTE.md); the open items are in [`_misc/backlog/`](../backlog/README.md).

Publishing a version adds `_misc/notes/<version>.md` and one row here.

Not a version: [changes-from-sdk.md](changes-from-sdk.md), low-level changes not described elsewhere.

## Versions

| Version | Date | Title |
|---|---|---|
| [v5](v5.md) | 18/11/2026 | Version v5 (18/11/2026, not installed) |
| [v6](v6.md) | 18/11/2026 | Version v6 (18/11/2026, not installed) |
| [v7](v7.md) | 18/11/2026 | v7: crash and fix (v9, 18/11/2026) |
| [v14](v14.md) | 18/11/2026 | Version v14 (18/11/2026, under test in RAM) |
| [v18](v18.md) | 18/11/2026 | v18 installed in flash (18/11/2026) |
| [v19](v19.md) | 18/11/2026 | page update |
| [v20](v20.md) | 18/11/2026 | Production: observations and v20 (18/11/2026) |
| [v21](v21.md) | 18/11/2026 | review fixes, clients with fixed IP, rescue address |
| [v23](v23.md) | 18/11/2026 | reliability |
| [v24](v24.md) | 18/11/2026 | v24 (18/11/2026) |
| [v25](v25.md) | 18/11/2026 | faster time sync |
| [v26](v26.md) | 18/11/2026 | comments in English |
| [v27](v27.md) | 18/11/2026 | review fixes |
| [v28](v28.md) | 18/11/2026 | logging options, quieter driver, larger log |
| [v28.1](v28.1.md) | 18/11/2026 | diagnostics (memory corruption, uplink drops) |
| [v28.2](v28.2.md) | 18/11/2026 | group key handshake diagnostics |
| [v28.3](v28.3.md) | 18/11/2026 | main link group rekey, send diagnostics and adaptive fix |
| [v28.4](v28.4.md) | 18/11/2026 | hardware table dumps of the main link |
| [v28.5](v28.5.md) | 18/11/2026 | clean release candidate; known limitation of the MAC repeater |
| [v29](v29.md) | 18/11/2026 | radio options, client limits, blocking, button rule |
| [3.2.0](3.2.0.md) | 18/11/2026 | version number, build time, page redesign |
| [3.2.1](3.2.1.md) | 18/11/2026 | Wi-Fi client list in the style of OpenWrt |
| [3.2.2](3.2.2.md) | 18/11/2026 | wider page on desktop |
| [3.3.0](3.3.0.md) | 19/11/2026 | single-MAC uplink (MAT) |
| [3.3.1](3.3.1.md) | 19/11/2026 | save from the Internet card too |
| [3.3.2](3.3.2.md) | 19/11/2026 | more details in the Overview, uplink mode names |
| [3.3.3](3.3.3.md) | 19/11/2026 | connection card in two columns, interface table |
| [3.3.4](3.3.4.md) | 19/11/2026 | interface table headings |
| [3.3.5](3.3.5.md) | 19/11/2026 | cause of the "memory corruption" found (Wi-Fi driver, TCP send) |
| [3.4.0](3.4.0.md) | 19/11/2026 | traffic history charts, kept in the browser |
| [3.4.1](3.4.1.md) | 19/11/2026 | 3.4.0 page did not open (500) |
| [3.4.2](3.4.2.md) | 19/11/2026 | client chart shows download + upload by default |
| [3.4.3](3.4.3.md) | 19/11/2026 | same controls in both traffic charts |
| [3.4.4](3.4.4.md) | 19/11/2026 | disconnection reason codes that match the operation |
| [3.4.5](3.4.5.md) | 20/11/2026 | log messages in English |
| [3.5.0](3.5.0.md) | 20/11/2026 | rescue address at once, DHCP reservations, traceroute, receive counters |
| [3.5.1](3.5.1.md) | 23/11/2026 | Wi-Fi networks on/off, 64-bit traffic totals |
| [3.5.2](3.5.2.md) | 24/11/2026 | fixes and optimizations (overflows, flash wear, RAM, web page load) |
| [3.5.3](3.5.3.md) | 24/11/2026 | traffic rules (Firewall tab), log fix, lighter packet path |
| [3.5.4](3.5.4.md) | 24/11/2026 | security fixes, traffic rules for bridged networks, VLAN per Wi-Fi network |
| [3.5.5](3.5.5.md) | 25/11/2026 | replies into routed networks, about 620 KB more RAM, web server hardening, new tab layout |
| [3.5.6](3.5.6.md) | 25/11/2026 | page reorganized (five tabs, collapsible cards, mode shown) |
| [3.5.7](3.5.7.md) | 25/11/2026 | dedicated interrupt stack, idle thread 4 KB, CPU sleeps when idle; cards closed by default |
| [3.5.8](3.5.8.md) | 25/11/2026 | CPU load from the idle time, averages over 1, 5 and 15 minutes |
| [3.5.9](3.5.9.md) | 25/11/2026 | CPU load fixed (one WAIT in the idle loop), idle diagnostics |
| [3.5.10](3.5.10.md) | 25/11/2026 | channel occupancy, port forwarding, static routes, LEDs off at night |
| [3.5.11](3.5.11.md) | 25/11/2026 | LED functions and `led test`, Access and Telnet cards |
| [3.5.12](3.5.12.md) | 26/11/2026 | Wi-Fi hang under load fixed, buttons, five LEDs |
| [3.5.13](3.5.13.md) | 26/11/2026 | Wi-Fi access lists per network |
| [3.5.14](3.5.14.md) | 26/11/2026 | Maintenance split into three panes |
| [3.5.15](3.5.15.md) | 26/11/2026 | crash on a ping reply fixed |
| [3.5.16](3.5.16.md) | 26/11/2026 | ping and traceroute no longer restart the device |
| [3.5.17](3.5.17.md) | 27/11/2026 | httpd hardening and reliable restart handling in the page |
| [3.6.4](3.6.4.md) | 07/12/2026 | group of devices with shared settings |
| [3.6.5](3.6.5.md) | 07/12/2026 | Overview and main-router connection collapsible |
| [3.6.6](3.6.6.md) | 07/12/2026 | Group tab, passphrase Generate and Show |
| [3.6.7](3.6.7.md) | 07/12/2026 | group protocol v2, what a member accepts, commands |
| [3.6.8](3.6.8.md) | 07/12/2026 | group device actions like the Wi-Fi client buttons |
| [3.6.9](3.6.9.md) | 07/12/2026 | stability and efficiency fixes (code review) |
| [3.6.10](3.6.10.md) | 07/12/2026 | flash safety and packet filter fixes (code review, high priority) |
| [3.6.11](3.6.11.md) | 07/12/2026 | remaining review fixes (packet path, web, group, system, flash) |
| [3.6.12](3.6.12.md) | 07/12/2026 | light fixes, WPS button pin, compact group table |
| [3.6.13](3.6.13.md) | 07/12/2026 | light backlog items, critical review fixes (restart guard, saves, SPI driver, login) |
| [3.6.14](3.6.14.md) | 08/12/2026 | fixes from the first device tests of 3.6.13 (HTTP headers, DNS in repeater mode, restore, group key) |
| [3.6.15](3.6.15.md) | 08/12/2026 | diag fix, clock to 2106, group protocol v3, reason of the last restart |
| [3.6.16](3.6.16.md) | 08/12/2026 | DNS in NAT networks, "Wrong Wi-Fi password" event, secrets masked in the CLI, collapsible network boxes |
| [3.6.17](3.6.17.md) | 10/12/2026 | unified Devices list, Network tab redesign, driver log noise, uplink monitor every second |
| [3.6.19](3.6.19.md) | 15/12/2026 | event limits, guest button, uplink follow-ups (3.6.18, patch 0037) and `index.js` split into one file per tab (patch 0038) |
| [3.6.20](3.6.20.md) | 16/12/2026 | cache-coherency fix for frames built by the Wi-Fi driver (TX descriptor overwritten by stale web-page text), TX diagnostics (patch 0042) |
| [3.6.21](3.6.21.md) | 16/12/2026 | runtime log level `TxdLog` for the TX descriptor diagnostics, quieter default output (patch 0043) |
| [3.6.22](3.6.22.md) | 18/12/2026 | client join/leave events from the driver, minimum signal per network, single device name, desktop sidebar, reboot saves only explicit changes, devices list limit 48 (open: TCP hang seen on the test unit, do not install on production) |
| [3.6.23](3.6.23.md) | 18/12/2026 | power-save queue hardening in the Wi-Fi driver, per-client speed limit on the NAT networks (built, not tried on the device) |
| [3.6.24](3.6.24.md) | 23/12/2026 | variable power-save queue, web server and Telnet hardening, checked settings restore, DHCP address ranges |
| [3.6.25](3.6.25.md) | 24/12/2026 | 3.6.25 (24/12/2026): uplink fixes, devices list per network, WireGuard, DHCP and power-save recovery, group restarts |
| [3.6.26](3.6.26.md) | 24/12/2026 | 3.6.26 (24/12/2026): NAT, bridge and Wi-Fi driver fixes, port forwarding from WireGuard and other NAT networks, forms on demand |
| [3.6.27](3.6.27.md) | 25/12/2026 | 3.6.27 (25/12/2026): security fix, repeater entry recovery, WireGuard networks, DNS per NAT network |
| [3.6.29](3.6.29.md) | 26/12/2026 | 3.6.29: saved Wi-Fi password and QR code of the networks, dates in the events, rx dropped counter, backlog closed |
| [3.6.30](3.6.30.md) | 26/12/2026 | 3.6.30: Wi-Fi clients of the whole group, read-only API tokens, QR code button in the header |
| [3.6.31](3.6.31.md) | 26/12/2026 | 3.6.31: interfaces table on a phone, refresh on return to the Status tab |
| [3.6.32](3.6.32.md) | 26/12/2026 | blocked Wi-Fi transmission, checks on received frames, watchdog during an install |
| [3.6.33](3.6.33.md) | 28/12/2026 | group page, Wi-Fi stall data and recovery, a single log, mail removed |
| [3.6.34](3.6.34.md) | 28/12/2026 | group cards with the same height |
| [3.6.35](3.6.35.md) | 28/12/2026 | data not decrypted by the Wi-Fi hardware is dropped |
| [3.6.36](3.6.36.md) | 28/12/2026 | new versions found and downloaded from the web page |
| [3.6.37](3.6.37.md) | 28/12/2026 | web pages stored once, about 100 KB less |
| [3.6.38](3.6.38.md) | 28/12/2026 | no LAN DHCP server in repeater mode, safer Wi-Fi task queue |
| [3.6.40](3.6.40.md) | 29/12/2026 | one Uplink and Wi-Fi card, saving without a restart, fixes |
| [3.6.41](3.6.41.md) | 29/12/2026 | password attempt limit, settings backup |
| [3.6.42](3.6.42.md) | 29/12/2026 | 3.6.42: unpredictable Wi-Fi keys, connection fixes, frame checks |
| [3.6.49](3.6.49.md) | 31/12/2026 | network memory, multicast limit, deaf uplink recovery, calibration backup |

## Sections not tied to a version

| File | Date | Title |
|---|---|---|
| [commissioning](commissioning.md) | 17/11/2026 | Commissioning as a repeater (17/11/2026) |
| [assessment-drivers-hardware](assessment-drivers-hardware.md) |  | Assessment: newer drivers and hardware modifications |
| [documentation-renames](documentation-renames.md) | 18/11/2026 | Documentation and patch names in English (18/11/2026) |
| [patch-0010](patch-0010.md) | 19/11/2026 | README of the repository |
