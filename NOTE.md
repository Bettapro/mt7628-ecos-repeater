# LV-WR01M repeater: backup and alternative firmware

Work diary: flash backup, analysis and testing of the firmware
[eloirotava/mt7628-ecos-repeater](https://github.com/eloirotava/mt7628-ecos-repeater) on the WR01 repeater.

## Hardware

| Item | Value |
|---|---|
| Board | LV-WR01M-V1.1 (silkscreen 2016.03.22) |
| SoC | MediaTek MT7628KN, 580 MHz |
| RAM | 8 MB DDR |
| Flash | GigaDevice GD25Q16CSIG, 2 MB (JEDEC `c8 40 15`) |
| Bootloader | U-Boot 1.1.3 Ralink 4.3.0.0 (7 Aug 2016) |
| Original firmware | eCos "zxrouter" Ver 2.1.2.121 (24 Dec 2016) |
| Ethernet port | 1 (LAN MAC 00:e0:20:xx:xx:xx = Wi-Fi MAC + 1, Wi-Fi 00:e0:20:xx:xx:xx) |
| Serial | 4-pin pads under the flash, 57600 8N1 (on the PC: COM5) |
| Reset button | **GPIO38**, active low (not GPIO45 as on the repo's HX7628_L2) |
| WPS button | **GPIO45** (found with `button test`, 07/12/2026); GPIO45-46 are the UART1 group |

Wi-Fi radio (MCU) firmware: the E2 build in use is `20150625211422` (`ra305x_drivers/Jedi_7628/embedded/include/mcu/mt7628_e2_firmware.h`, 63536 bytes). A newer one, `20151201183641`, is `firmware/mt7628_e2.bin` in `openwrt/mt76` (binary redistribution allowed by its `firmware/LICENSE`): never tried, benefit unknown; try it only if Wi-Fi problems point at the radio, on the test unit with Test in RAM.

## Flash layout

| Offset | Size | Contents |
|---|---|---|
| 0x000000 | 0x30000 | U-Boot + environment |
| 0x030000 | 0x10000 | eCos configuration (CFG) |
| 0x040000 | 0x10000 | Wi-Fi calibration / factory (MAC, 7628 EEPROM) |
| 0x050000 | up to 0x200000 | Firmware (uImage `zxrouter`, load/entry 0x80500000) |

## Backup (local archive outside the repository)

- `flash_full.bin`: the whole flash (2 MB), SHA256 `96f8768602f5bada1a227f78c2122839fdc9c07227d88407054d954f51978b0f`.
- Read with the read-only command `spi rd <addr hex> <len dec>` of the eCos shell (`CMD>` → `os`), script `_misc/tools/dump.py`.
- Checks: header and data CRCs of the uImage at 0x50000 are correct; the 0x0–0x50000 area (no CRC) was read a second time, identical.
- Separate partitions: `part_uboot_0x00000.bin`, `part_config_0x30000.bin`, `part_factory_0x40000.bin`, `part_firmware_0x50000.img`.
- Note: the original configuration was rewritten by the new firmware during testing (see below); the original is in `part_config_0x30000.bin`.

## Vendor firmware (`vendor/`)

`WR01M_upgrade.img` from [alsar/wr01-firmware](https://github.com/alsar/wr01-firmware): uImage `zxrouter` dated 18/06/2016, CRC correct.
It is older than the installed one: useful only as a recovery image.

## Firmware changes (`patches/`)

1. `0001-gd25q16c.patch`: adds the GD25Q16C (2 MB) to the SPI driver table. Without it, the probe fell back to the GD25Q32B and saw 4 MB; `ramboot install` refused to write anyway ("unexpected flash geometry").
2. `0002-lv-wr01m-board-profile.patch`: new `include/board_profile.h` with the `BOARD_LV_WR01M` switch (1 = LV-WR01M, reset GPIO38; 0 = HX7628_L2, reset GPIO45), used by `swrst.c` and `boards.c`. Also fixed the precedence in `~(0x1<<n)` (it used to clear bits 0–13 of the GPIO direction). Verified: with v2 a short press prints `SW RESET -> reboot!` and reboots.
3. `0003-region-telnet-timezone-settings.patch`:
   - key `SYS_TELNET_OFF` (SYS index 128), honoured by `CFG_telnet_allowed()`;
   - time zone `SYS_TZ_OFFSET` also in the `EU:<minutes>` format with automatic EU daylight saving time (`sched_eu_dst()`, last Sunday of March/October at 01:00 UTC), with tests in `tools/sched_test.c`.
4. `0004-quieter-log-and-fixed-ip.patch`: `telnet bind failed` and `[HTTPD]: create LAN socket error` 1 time in 30, `LAN: DHCP de novo` first 3 then 1 in 10, `DHCPSTATE_INIT sending` 1 in 10, `zweb_location` only once.
5. `0005-web-ui-device-state-and-clients.patch` (web UI and CGI):
   - **Wi-Fi region**: menu (IT, DE, FR, ES, GB, BR, CN: channels 1–13; US, CA: 1–11; JP: 1–14), saves and reboots;
   - **Telnet**: Allowed/Off menu;
   - **Time zone**: menu with Europe on automatic DST (Lisbon/London, Rome/Berlin/Paris, Athens/Helsinki) and fixed offsets from UTC−12 to UTC+14;
   - **Device**: CPU load (1 s and 10 s), memory used, interface table with current speed and totals, refreshed every 2 s (`GET /device_state.html`, `cpuload_web()` in `cmd_cpuload.c`, `netif_counters()` in `lib/net_stat.c`);
   - **Log**: wrapped lines, fixed height with scrolling, filter, option to hide DHCP/802.1X, refresh every 5 s, download;
   - full-width startup script; factory reset text corrected to "about 3 seconds"; `llms.txt` updated.

Repo tests (`tools/test_wifi_ui.py`, including the UI) and `tools/sched_test.c`: all PASS with patches 1–5. Build v4: `build-out/eCos_root.img` (768948 bytes), booted in RAM with `ramboot boot`.

### LED

With the original firmware all GPIOs are inputs (`0x600/0x604` = 0) and `GPIO2_MODE` (`0xb0000064`) = 0: the Ethernet port and Wi-Fi LEDs are driven by hardware (switch and Wi-Fi chip), not by software. GPIO12 is the UART0 TX (the console), not an LED. **GPIO37 drives the WPS LED** (found with `led test`, 26/11/2026), **active low** (it lights in the low phase): with WPS off in the firmware it is free for an LED function (`SYS_LEDn` = `37;low;<function>`). **GPIO44 is probably the Wi-Fi LED** (seen with `led test`, not certain; it is the MT7628 `WLED_N` pin, active low by its name): to confirm with `led test 44`.

## Build (`_misc/tools/build.sh`)

Builds a commit of this repository (`HEAD` of the work branch `main` by default) in an `ubuntu:24.04` Docker container (named `ecosbuild`). The folder is not shared with Docker: the script exports the committed tree with `git archive` (uncommitted changes of the working tree are not built; the script warns about them), copies it with `docker cp`, runs itself in the container and copies the output back.

```bash
_misc/tools/build.sh                # builds HEAD (run from the repository root)
_misc/tools/build.sh <ref>          # another branch, tag or commit (or SRC_REF=<ref>); warns if it is not HEAD
_misc/tools/build.sh --clean        # only removes the old scratch copies from the container
# env: CONTAINER (default ecosbuild), OUT_DIR (default _misc/build), KEEP_HOURS (default 48)
```

Cleanup: every build first removes from the container the scratch copies (`/w-*`, `/work-*`, `/work_*`, content of `/tmp`) where nothing changed in the last `KEEP_HOURS`; `/work` and `/router` are kept. On Windows the virtual disk of Docker Desktop (`DockerDesktop.vhdx`) is a sparse file: the freed space returns to the host by itself, only "Size on disk" shrinks ("Size" does not), and `diskpart` refuses to compact it.

Steps in the container: install tools, unpack the tree in `/work`, UI tests (blocking), page size check, `make kernel`, `make module`, uImage check (magic, header and data CRC, data size = file size - 64). The historical patches are no longer used.
Output in `_misc/build/` (ignored by git), named with the short commit hash: `eCos_root_<hash7>.img` (uImage, gzip/LZMA with `zload` loader), `test_<hash7>.log`, `kernel_<hash7>.log`, `module_<hash7>.log`, and `xrouter_<hash7>.elf` (the symbol map, copied from `/work/ra305x_ap_adv/ra305x_router/xrouter`).
Fixes compared to the workflow: `libstdc++5` downloaded over HTTPS (over HTTP the network blocked it), `tcl` and `nodejs` packages added. The tracked prebuilt `webpages/webcomp_sin` is deleted so it is rebuilt from source.

### Features in the source but not compiled

The code of these two features stays in the repository, but the normal build leaves it out: no page, command or saved setting can turn it on. Clean build after changing a switch.

| Feature | Switch | Cost when compiled |
|---|---|---|
| **802.1X/RADIUS** (WPA2-Enterprise) | `CONFIG_80211X_DAEMON` in `ra305x_ap_adv/ra305x_router/.config` (`=y` to compile it; `DOT1X_SUPPORT` of the Wi-Fi driver follows it) | image +25 KB, code about +75 KB |
| **WPS** | `HAS_WSC` and `HAS_WSC_V2` in `ra305x_drivers/Jedi_7628/embedded/os/ecos/config.mk` (`=y` to compile it) | image +59 KB, code about +195 KB, heap about 11 KB per network |

- **802.1X/RADIUS:** the daemon (`ra305x_drivers/wireless_rtdot1x/`) and the driver side (one PMK per client, EAPOL frames of bridged networks) were corrected; a host test (`tools/dot1x_test.c`) runs at every build, and the firmware builds with the switch on. With the feature left out, a network saved in Enterprise mode does not become an open network. Open points (EW170, from reading the code), to close before use:
  - never tried with a real RADIUS server: first a test in RAM with one (two clients joining together, wrong password, server off and on again, uplink off at start, a NAT network, buffers, and no secret in the log);
  - page and CGI do not support it: a network in Enterprise mode is shown as open, and a save would rewrite it;
  - the page should offer WPA2/AES only: WPA1 Enterprise still uses one key per network, not per client;
  - **security:** replies without EAP are accepted without a Message-Authenticator: require it, once checked that the server sends it;
  - a client that joined with the PMKID cache may not answer a new authentication started by the server (try with a short Session-Timeout);
  - the key of a client stays in memory after it leaves, until the entry is used again;
  - with the feature left out, a network set by hand for dynamic WEP is treated as static WEP;
  - `.config.old` and the `config/ap_router/outline/` configuration files still turn the daemon on: a regenerated `.config` would compile it.
- **WPS:** it compiles, but **it must not be turned on as it is**. Security defects (EW171, from reading the code, nothing run):
  - predictable random numbers for keys and nonces;
  - parsers of received messages without length checks, and unaligned accesses (an unaligned access restarts the device);
  - always advertised on every network as an unconfigured access point;
  - not limited to push button: the PIN and the external registrar role stay possible, and the window does not close completely;
  - no action on the button (GPIO45);
  - one WPS structure for every possible network, about 180 KB of heap: reduce to one.

  If it is ever needed: push button only (never the PIN), a 2-minute window, one network. The QR code of the page covers phones and tablets, which no longer offer WPS.

## Booting from RAM via U-Boot (without touching the flash)

Important finding: **this U-Boot, with `bootm` from RAM, does not copy the image to the load address 0x80500000**: it jumps to whatever is already in RAM and hangs (this also happens with the original firmware).
Working procedure (`_misc/tools/ramtest2.py`):

1. Power cycle; at the menu press `4` (U-Boot CLI, prompt `MT7628 #`).
2. `setenv ipaddr <router ip>` and `setenv serverip <PC ip>` (RAM only, never `saveenv`).
3. `tftpboot 0x804FFFC0 <image>`: the payload, after the 64-byte header, lands exactly at 0x80500000.
4. `go 0x80500000`.

The TFTP server is `_misc/tools/tftpd.py` (read-only, serves the folder given as argument: `_misc/release` for a published image, `_misc/build` for a new one).
Available U-Boot commands: no `cp.b`; `cp` accepts only the basic form. Default environment: ipaddr 10.10.10.123, serverip 10.10.10.3.

## New firmware running

- The decompressor prints `ZzOK`, eCos starts, `flash: GD25Q16C`.
- Without DHCP, the rescue IP **192.168.11.1** is used at once by default (`SYS_RESCUE_WAIT`) (PC: 192.168.11.100/24 on the USB adapter "Ethernet 4").
- Web UI working (verified by the user), telnet port 23. Factory defaults: no admin password, open Wi-Fi (see README); the passwords set at first setup are not written here.
- On first boot it rewrote the configuration (`CFG_save`, SSID `WiFi-Repeater-00E020xxxxxx`).
- `ramboot flash-info`: boot/env CRC (`9014cbea`) and calibration CRC (`33098bff`) identical to the backup.
- `ramboot install-check` passed for both `eCos_root.img` and the original `stock.img`: the write would touch only 0x50000–0x110000 (0x130000 for the original).
- The CLI has submenus: `os` enters, `up` returns to the top level.

### `ramboot` commands (from the new firmware)

```
ramboot status | dma-check | watchdog-test | flash-info
ramboot check|boot|install-check <TFTP-IP> <uImage-file>
ramboot install <TFTP-IP> <uImage-file> CONFIRM-FLASH
ramboot cal-check <TFTP-IP> <calibration-file> [MAC]
ramboot cal-restore <TFTP-IP> <calibration-file> CONFIRM-CALIBRATION [MAC]
```

`cal-restore` is the only exception to the rule that the Wi-Fi calibration is never written, and needs the owner's authorization (procedure in [HOW_TO_INSTALL.md](HOW_TO_INSTALL.md)). `cal-check` runs the same checks without writing.

## Firmware update from the PC (curl), also when the page does not open

The HTTP API `/firmware_apply.html` is a separate address from the page: it works even if `index.html` does not load (e.g. 3.4.0, error 500). From PowerShell in the folder with the image (`curl.exe` is part of Windows; it asks for the admin password):

```powershell
curl.exe -u admin -H "Expect:" -F "firmware=@eCos_LV-WR01M_X.Y.Z.img" "http://<device-ip>/firmware_apply.html?ACTION=test"
curl.exe -u admin -H "Expect:" -F "firmware=@eCos_LV-WR01M_X.Y.Z.img" "http://<device-ip>/firmware_apply.html?ACTION=install"
```

- `ACTION=check` only validates, `test` runs the image in RAM (a restart returns to the installed firmware), `install` writes the firmware partition (settings and calibration kept) and restarts. Answer `OK` = image accepted; otherwise `ERROR: ...`.
- **`-H "Expect:"` is required**: for large uploads curl first sends only the headers with `Expect: 100-continue` and waits for a reply the web server never sends; the server reads an empty body and closes, and curl reports `(26) Failed to open/read local data from file/application` (misleading: the file is fine). The browser never sends `Expect`.
- Requires an admin password set. Progress: `GET /wifi_state.html`, field `firmware.state`.
- Address: the device's IP, or the rescue address 192.168.11.1 via cable.

## Recovery

See [HOW_TO_INSTALL.md](HOW_TO_INSTALL.md#going-back-to-the-original-firmware), "Going back to the original firmware".

## Lessons learned

Short summary of the causes that cost the most time; the full account is in the version file of `notes/` named in each point.

- **Unaligned access (3.5.15, 3.5.16).** The MIPS 24KEc refuses unaligned loads and stores with an exception, and the device restarts. A one-byte field added to `pinger_t` in 3.5.4 moved the packet buffer `outpack` to an odd offset, so building a ping or traceroute request restarted the device (found only in 3.5.16, after the first fix in 3.5.15 was not enough). Fields added to structures that contain packet buffers must keep the buffer aligned; `lib/ping.c` has a compile-time check.
- **DMA alignment and `TxCoherent` (3.5.12).** The DMA descriptor areas of the vendor driver (`DescMBuf`, `FirstTx_SIZE`) were not aligned to the 32-byte cache lines and shared a line with ordinary variables; the write-back of that line overwrote the first descriptor of the AC_BE ring and the Wi-Fi hung under load (`>>>TxCoherent<<<` flooding the console). DMA areas must be aligned to 32 bytes.
- **Cause of the "memory corruption" (3.3.5).** Not a memory corruption: `rt_convert_sglist_to_mbuf()` (`os/ecos/rbus_main_end.c`) copied the Ethernet/IP/TCP headers in front of the data inside a cluster that TCP shares with the socket send buffer, so the data of a retransmission or a later send was damaged. It affected only what the device sends over TCP on Wi-Fi (pages, downloaded log and settings, telnet). The shortcut is now used only when the cluster is not shared.
- **Flash safety (3.6.10).** The bootloader (0x00000) and the Wi-Fi calibration (0x40000) must never be touched (only exception for the calibration: `ramboot cal-restore`, with the owner's authorization). The console commands `os spi wr` and `os spi er`, which wrote any address, are refused; firmware goes through `ramboot install` and settings through the configuration. A restart waits for a firmware install in progress and for the pending configuration save. New or doubtful firmware is tried first with "Test in RAM" (or `tools/ramtest2.py` via U-Boot): a restart returns to the firmware in flash.

## Accepted limits

Known and accepted, no work planned (others are in the version notes).

- **Power save (BW032):** no global reserve of network clusters for the other traffic, no ring slots reserved for management and token frames, no flush of the power-save queues when the pool stays above 90%; the `ps_rl` log counters are shared (harmless). The retrieve is a state machine shared with the closed radio firmware: try a change only on the test unit. Open observation: about 7000-10000 `bar[0]` per hour (`SendRefreshBAR` at the end of every retrieve), not tied to one client.
- **Telnet and log:** a send can sleep while the network buffers are exhausted (`M_WAIT` in `uipc_socket.c`; bounded wait); a log line of another thread does not reach Telnet while the console is sending or its send buffer is full (it stays on serial and in the log); a message over 128 bytes is sent in pieces; commands that read a key on purpose (`show` for WEP, PMK and WPS values, and with `Debug=3` some WPS and association dumps) still return it, so do not share a log collected after them; `nc` and scripts receive 6 bytes of negotiation before the first prompt; arrow keys leave `[A` on the line until the history redraws it.
- **HTTP and TCP:** the time limits cover every TCP socket closed by the application; a client away for more than about 30 s while a connection closes can be reset, and a reader with a closed window for more than 60 s is cut off; a client that acknowledges one byte every 60 s keeps its socket, and incomplete requests delay the others by a few seconds; the limit is per response, so several slow clients in a row each hold the worker for about 30 s; the settings backup has no `Content-Length` (the `#END` line shows a cut file).
- **Saved DHCP leases (router mode):** before the clock is set, new leases are the first left out; after a restart, a client whose lease was not saved can get another address.
- **Speed limit on NAT networks:** DOWN also counts the device's own traffic to the client; UP counts IP only; traffic between NAT networks is counted twice; above 64 active clients an entry is evicted and its limit is lost.
- **Devices list in a group:** a member with an older firmware silently drops the new entries: update all members together.
- **DNS per NAT network:** decided not to add lease time, on/off switch for networks 2-7, domain name, NTP option, more than 64 leases per network.
- **Wi-Fi passwords in the log at the Trace level (BS165):** at the Trace level the log shows the Wi-Fi passwords, and without an admin password anyone on the network can read it. Accepted, because a user who sets no admin password takes responsibility for the data.
- **Different answer to a right and a wrong password with automatic logout on (BS166):** with automatic logout on (off by default) and an admin session open, a second client gets a different answer to a right and a wrong password. Accepted, because the same answer would refuse the right password of the owner without a reason and count it towards the login limit.
- **Group, request of a member (BG159):** it carries no proof of the group key (no HMAC), so a pending command (restart, sync, identify) can fail to reach its member. Not done by the owner's decision.
- **Group key of a network (EW173):** it is renewed only by a restart (`WLN_RekeyMethod=DISABLE` by default). The renewal of the driver changes only the nonce, not the group master key made at start; a periodic renewal was never tried with clients in power save.
- **Radio optimizations (EW150):** never tried and not planned: multicast faster than 1 Mbps, more retries at low rates, a lower RTS threshold, g/n without 802.11b (already in the radio page), check of silent clients (`StationKeepAlive`).
- **Firmware size (ES151):** WireGuard, DNS relay, `llms.txt` and the Trace and Info messages of the Wi-Fi driver are kept; the factory radio test (ATE/QA) is left out of the build.
- **README screenshot (EU163):** `_misc/images/network.png` is older than the single card of the Network tab.
- **Restart reason after a change of version (BS152):** it is still lost once when the BSS of the new version grows past a 16 KB boundary.
- **WEP and 802.11h (BW168, BW169):** WEP is refused for clients and for the link to the main router, but is still possible on WDS links; 802.11h can still be turned on, only from the console.
- **Refused A-MSDU (BW149):** if its first piece is lost, the following pieces get through.

## Not verified

The backlog was closed on 26/12/2026 by the owner's decision. What follows was **never verified**: it did not pass, it was not tried. The changes are in the firmware unless said otherwise. The item IDs are kept; the full text of the items is in the git history (last present in commit `55b4854`, `_misc/backlog/`). Parts left to the test in RAM of 3.6.29 are in [its notes](_misc/notes/3.6.29.md).

### Closed on 29/12/2026, never verified in full

BG146, IW148, EU153, BW154 and BN155 were closed by the owner's decision with only tests left: **not because they passed**. Full text of the items: commit `02c0000`, `_misc/backlog/`. BW095 stayed open until 31/12/2026 (below).

- **BG146, extra rows with translated MACs in the group view** (filter in 3.6.33): never tried on a chain. To try: two repeaters in a chain with MAT "one MAC per client", one Wi-Fi and one wired client on the downstream one; in `/group_clients.html` and in "Whole group" the Wi-Fi client appears once, on the downstream node, and `node` follows it within about 10 s when it moves. Deduced from the code, not tried: the upstream node applies its access lists to the translated MAC, so "Allow only" there may refuse the clients of the downstream repeater.
- **IW148, received frames with the cipher mismatch bit** (dropped since 3.6.35): normal WPA2 traffic is not affected (read on both production units). Not tried: a group key renewal, a client that leaves and comes back, an open network, MAT "one MAC per client" on purpose, some hours of use. If the traffic of a client stops: `iwpriv ra0 show stat`, line `RxCipherMismatch = N (dropped M)`.
- **EU153, new versions from the web page** (3.6.36): publishing and reading the published version work. Not tried: Test in RAM of a downloaded image and the same version offered again as running in RAM; the page from a phone; the message with no Internet access.
- **BW154, mailbox of the Wi-Fi net task** (3.6.38): in RAM on production unit B, `mbox add failed` at 0 during 55 s of load. Not tried: heavier traffic through the repeater, a forced radio reset, several cold starts. To look at: `iwpriv ra0 show mboxinfo`.
- **BN155, no LAN DHCP server in repeater mode** (3.6.38): tests on the PC only. To try on the test unit with `LAN_DHCPD_EN=1` saved before the image is loaded in RAM: no DHCPOFFER towards the main network, and a NAT network still served.

### 3.6.40, not fully verified

Tried in RAM on 29/12/2026: the owner reported that everything went well, with no result recorded for each check ([`3.6.40.md`](_misc/notes/3.6.40.md)). Not tried: router and gateway modes (LAN address conflict, speed limit on routed traffic), a change made while the settings are written to flash, the seed renewal after one hour, the Telnet login deadline, the image installed in flash.

### 3.6.41, not fully verified

Tried in RAM on 29/12/2026 with a trial build of the same source files: the owner reported that everything went well, with no result recorded for each check ([`3.6.41.md`](_misc/notes/3.6.41.md)). Not tried: the image in flash, a long series of password attempts from many addresses on the device.

### 3.6.48, not verified on the device

Host tests only. To watch:

- association to the main router, and of WPA2 clients;
- a group key renewal, with ARP and DHCP still working;
- a restart of the main router: the link comes back and traffic flows;
- `RxDropCount` with A-MSDU traffic from the main router and from the clients: it must not climb;
- the log line `waits on the MCU answer thread`: it must never appear;
- an image built for another board: refused by the check;
- the restart reason after a change of version;
- the group frames of the main router: deafness seen on a unit, watched and recovered from 3.6.49, see [BW175](_misc/backlog/BW175.md).

### Wi-Fi: open causes

**BW095, Wi-Fi TX engine wedged (blocked transmission). Cause never found. Closed on 31/12/2026 by the owner's decision because it did not show up again; not proved fixed.** Full text of the item: commit `7e69408`, `_misc/backlog/BW095.md`.

- **Symptoms:** 18/12/2026 (production unit B, 3.6.23 with an earlier health start, 3 cold boots of 3; once also after a software restart) and 26/12/2026 (same unit, 3.6.31, after a power-on): the unit receives well but hardly transmits, 70-83% of the pings lost, page not loading, uplink up only after minutes, clients dropping. It ended by itself after 5-20 minutes, or with a restart from software. Also seen: two power-ons of the test unit (3.6.26) stopped at `AndesSendCmdMsg: Could not send in band command`, not explained.
- **Log lines:** hundreds of `BcnPkt not idle(3) - 8` or beacon queue flushes, `MgmtRingFull`; from 3.6.32 `beacon stall:` and, from 3.6.33, `beacon stall data:`. A few flushes with no visible effect were also seen on healthy units.
- **Facts read in the code and on the units:** state 3 (`BCN_TX_DMA_DONE`) means the beacon reached the chip but its transmit status did not come back; during the stall the frames stayed in the chip (register `0x4654`: 202 of 648 pages, 2-4 when healthy). Leads, not proved: energy detect (EDCCA, on with country IT) holding the transmitter; bit 30 of `ARB_SCR` never cleared up to 3.6.31.
- **Changes made for it:** 3.6.32 and 3.6.33 (bit 30 cleared, stall detected on every network, radio reset with MAC and DMA stopped, restart if two resets have no effect). The real stall was never reproduced, so detection and recovery were never tried against it. A simulator exists only in test builds run from RAM (`make module LVWR_BCN_SIM=1`, `iwpriv ra0 set bcn_sim=N`), never run.
- **If it comes back:** save the log (`beacon stall` lines, `health: ra0 rx dropped detail:` lines, `restart reason` of the next start). Before any restart, on Telnet (`os`):
  1. `iwpriv ra0 set ed_stat=1` (prints only). `SilentCnt` close to uptime x 10: energy detect is not the cause; small `SilentCnt`, percent near 100 or `TriggerCnt` rising: it may be.
  2. Twice, 10 s apart (reads only; **never add `=` to `mac`, it writes**): `iwpriv ra0 mac 10618,10634,10610,10500,1050c,105a4,2169c,21480,21710`, `iwpriv ra0 set DumpTime=1`, `iwpriv ra0 show mibinfo`. `TxErrCount` rising: a transmission started and never ended; `TxRxErrCount` rising: the MAC does not start it; `BeaconTxCnt` advancing: beacons on air, only the report is lost. Healthy: `10618` = d7c87d10, `10634` = 07f92400, `21480` = b0000001, error counters 0.
  3. Only with the owner's OK, if step 1 points to energy detect: `iwpriv ra0 set ed_chk=0` for less than a minute, then restart (`ed_chk=1` does not restore the previous state). A test, not a fix: in Europe energy detect is part of the radio rules.
  4. Restart from software (System > Restart), not by cutting the power.

**BW167, upload through the repeater slows down after hours of running. Closed on 31/12/2026: the slowdown was never confirmed.** Seen on 9/12/2026: 19.4/5.7 Mbps (download/upload) just after a restart, 2-4 Mbps upload before it. Measured on 31/12/2026, production unit B up for more than 10 hours with 3.6.47: a phone got 16/1.72 Mbps through the repeater, against 19.8/1.3 directly on the main router at 2.4 GHz. Upload was limited without the repeater too, so **the upload capacity of the unit was not measured**. If it comes back: measure against a speed test server on the main network about 10 minutes after a restart and again after 12-24 hours, with the transmit counters, `mbuf` and `cpuload`.

**IW172, clients transmitting in 802.11b often miss the acknowledgement of the unit.** Measured on production unit B (3.6.41 and the code of 3.6.42): they repeat the association request many times (same sequence number, retry bit set); faster clients do not, and forcing g/n did not remove the repeats. Not known whether the acknowledgement is not sent or not heard. Since 3.6.42 the repeats no longer restart the handshake, so the effect is small. To decide it: a second Wi-Fi adapter in monitor mode near a slow client; before that, `iwpriv ra0 show pwrinfo` (read only) to compare the 802.11b transmit power.

**BW144, repeater entry of the unit got no answer from the main router. Trigger unknown; to observe.** Seen once (25/12/2026, test unit, 3.6.27-rc4 from flash, "one MAC per client"): no IP connectivity of the unit until a restart. 3.6.27 makes new attempts (`ap_repeater.c` `RTMPRepeaterRetryCheck`), **not tried on a unit**. Why six authentication requests got no answer is unknown (guesses: the main router ignored the address; radio address filter written wrong; noise, less likely).

- Log line: `repeater: own address <mac> did not connect to the main router, trying again`. Save the log; `repeater: ... connected to the main router (new attempts: N)` gives the attempts (each one writes the radio filter again, so success does not tell which was at fault).
- While not connected, on serial: `iwpriv ra0 show reptinfo`, `iwpriv ra0 show stainfo=all`.
- Radio filter: `iwpriv ra0 set Debug=3` (a minute at most, then `Debug=1`), then let a new cable device send its first packet. At its link up the driver prints `hwdump (...): muar 0:XXXXXXXX/YYYYYYYY`, the entry of the unit: first word = first 4 bytes of the entry address, last byte first; low 16 bits of the second = last 2 bytes, reversed. The entry address is the LAN MAC with the first 3 bytes of the apcli0 MAC (`MACRepeaterOuiMode` other than 2).
- On the main router: is the unit's LAN MAC associated, and what does its log say?
- Never done: block the unit's LAN MAC on the main router and restart (one "did not connect" line; block removed, the page is back within about 32 s; a router that refuses with a de-authentication gives instead `uplink: de-authenticated` lines, the entry remade after 2, 5, 10, then 30 s); 20 normal restarts with no `repeater:` line.

**EW081, uplink drops: AP clients disassociated, group key removal.** 3.6.24 probes the main router after 2 s of silence, drops the uplink after 8 s and restarts the local AP only if channel or 40 MHz offset changes (`ap/ap_apcli.c`, `ap/apcli_sync.c`). That this restart caused the disassociations is a hypothesis; earlier drops had more than one cause (cell edge, main router silent; logs `extender-log (4).txt`, `(5).txt`, local archive). Not verified: short silences give no drop; main router off gives a drop after about 8 s with the new line; reconnection on the same channel keeps the clients associated; after a channel change the clients come back; a probe response received while connected refreshes the last-beacon time (depends on Addr1 differing from `CurrentAddress`, not traced). Reason 16 (group key handshake timeout) in "one MAC per client": compare the same hours in "one shared MAC" and read the group key lines before the drop. If drops come back, compare with the main router's log.

### Group, API tokens, QR button (3.6.30)

**Not tried:** **Home Assistant** (only the logic of the `llms.txt` example, by a script); a real client roaming between the repeaters; a phone on the guest network, also in standby and out of range; the group view from production unit A; the page on a real phone; a group member with an older firmware; `complete` after a drop of the uplink; load and memory after hours (about 25 minutes at most). The API tokens and more than 16 clients (with a simulated node) were tried in RAM on the test unit with 3.6.31, which is not installed in flash. Details in the notes of [3.6.30](_misc/notes/3.6.30.md) and [3.6.31](_misc/notes/3.6.31.md).

### Test sessions never run

**BW032, power save, refusals, wrong password, devices list** (test unit, phones). The queue limits of 3.6.23/3.6.24 are not proven on a device: 128 frames per client, 48 from 60% of the clusters in use, 8 from 80% (`lvwr_ps_diag.h`, `ap/ap_data.c`). By arithmetic, about 7 sleeping clients at 48 frames can still fill the pool.

- Load: `os` > `mbuf` at rest, then 1 and 3+ phones on the NAT network, screen off, plugged in, large downloads for hours. Collect `health: net buffers`, `mbuf` ("Failed to get"), `cpuload`, `iwpriv ra0 show stainfo=all` (PSM, PsQ, PsDrop, PsRtFail, PsTo; PsQ omits the U-APSD queues, PsDrop omits expiries and U-APSD drops), lines `CmdPsRetrieveStartRspFromCR`, `DataRing`, `lvwr: ps retrieve timeout`. Pass: "times full" 0 and peak under 85%.
- Never seen: the 8-frame level on a device; U-APSD with phones; PsDrop lower than 3.6.23 for a bursty sleeping client (PsQ may exceed 48, never 128); numbered UDP over the limit delivering the last numbers after wake-up; frequency of `lvwr: ps retrieve failed` at log level Warnings and clients reaching the 10 s timeout (`PsTo`); one hour of power save with no new timeout lines.
- Buffers over 2 hours of load: hourly lines in sequence, peak agreeing with `mbuf` (upload through the repeater once fell with uptime: buffers 59%, peak 97%, `ra0` drops over 2500). Exhaustion seen before the fix: log and photo of 11/12/2026 (test unit, 3.6.17) in the local archive, do not delete.
- Access: wrong password gives "Wi-Fi handshake failed" within about 40 s, right password none; the driver raises the key-done event 0x020E (deduced from the source only); same on a second client (`CW_SETTLE_S`, 5 s); "Client refused" for a blocked MAC; a phone allowed on one network and blocked on another, and the reverse.

**BN113, router and gateway modes** (tested on the PC only; NAT networks with a client never tried in them). Ports 80 and 23 of the WAN address closed with remote management off, also after a WAN address change; over 64 DHCP leases, the save succeeds and keeps 64; settings near the limit with over about 25 leases, the log says how many were left out; a drop rule stops an open connection; ping from a NAT network follows the rules; a NAT network with its own DNS server; a save to router mode with a LAN overlapping a NAT network is refused.

**EU067, group** (never with two real devices). Named member: "name (MAC) joined", name in the status line, Identify; the member gets a new generation only after the save (also failed save or `SAVE=0`); managed cards locked on a member, "Edit anyway", reload, keyboard focus, controller unlocked; restart "by hand" ("restart pending", old name on air, "Restart now") and "at once"; members receive the DNS servers of NAT networks 2-7; Generate, Copy, Forget key. `_misc/tools/group_peer.py controller` can act as controller.

**BN108, WireGuard** (needs a DNS server under test control, not on the test PC). WSS with watchdog, DNS failing after boot: restart with reason "wireguard" (about 60 minutes of uptime); UDP peer name changing address: tunnel back within about 2 minutes without restart; a NAT network through WireGuard resolving with a DNS server inside the tunnel.

**BS017, Telnet and console** (PuTTY active and passive, Windows `telnet`). Password with `;` and backspace: no double echo, shown as `*`; a client that stops reading (also during `arp show`) closed after about 3 s, serial alive; no log line before the password on reconnection; `exit` and Ctrl+C; with `Debug=3`, keys only as `hidden` and lengths after Wi-Fi save and reassociation; no driver output of another thread on Telnet during a live Wi-Fi save.

**BU127, page.** Another uplink SSID clears the pinned BSSID; a save whose answer is lost says it is not confirmed and asks before the next one; several saves in one tab, or after a long time, not refused; Devices card: "Save access", Enter in the speed limit fields saves the limit only, keyboard, print preview; on a phone Add/Edit look pressed and a second tap closes the form.

**BU030, NAT network** (test unit, a client on it). "Network N" counter grows with a 100 MB download; speed limit measured with iperf both ways and `cpuload`; bridge limit unchanged for a client of network 1; Wi-Fi uplink, network without Internet, "May reach: LAN", own DNS in the main router's network: given to the client after a cold start and following an upstream change.

**BS102, HTTP slow clients.** A page that fits the send buffer and is never read is reset after about 60 s; `index.js` and the backup read slowly and over weak Wi-Fi arrive complete; cable or Wi-Fi cut during a download frees the socket within about 60 s; the group works unchanged.

**BS140, cable and boot.** (b) rescue wait 30 s, no DHCP server: the rescue address not shown before its time, guest isolation unchanged; (f) cable unplugged, speed changed, start without cable: links up, no `MDIO timeout`; (VS047) cable as uplink: serial shows `boot: Wi-Fi interfaces ready after N ticks`.

## Open items (backlog)

One file per item (`<ID>.md`) in [`_misc/backlog/`](_misc/backlog/README.md), which has the index and the state of each one.

## Folder structure

The git repository is this folder (the former `src/`; work branch `main`, `lv-wr01m` is an old ancestor, remote `github` is the owner's, `origin` is the archived upstream with push disabled); `_misc/build/` and `_misc/release/` are inside it but ignored by git; the other local folders (backup, vendor, patches, logs, photos) are a local archive outside the repository and are not referenced by path.

| Folder | Contents |
|---|---|
| *(repository root)* | firmware tree (upstream sources plus changes, LF line endings), `CLAUDE.md`, `NOTE.md`, `HOW_TO_INSTALL.md` |
| `tools/` | upstream tools and the tests (`test_wifi_ui.py`, `*_test.c`, `*_test.js`) |
| `_misc/tools/` | scripts: `dump.py`, `sercmd.py`, `uboot_cli.py`, `ubcmd.py`, `ramtest.py`, `ramtest2.py`, `tftpd.py`, `gpiowatch.py`, `devproxy.py`, `group_peer.py`, `check_build.py`, `verify_backup.py`, `build.sh` (run from the repository root) |
| `_misc/notes/` | version diary |
| `_misc/build/` | compiled images and logs (build, U-Boot, tests); ignored by git |
| `_misc/release/` | published images, `SHA256SUMS.txt`, screenshots; ignored by git |
| *(local archive, outside the repository)* | flash backup (never in git: calibration, MAC, passwords), official firmware, historical patches 0001-0044, device logs, photos |


## Version diary

The work diary of every version (v4 to the latest release) and the undated sections (commissioning, driver assessment, documentation renames) are in [`_misc/notes/`](_misc/notes/README.md): one file per version, `_misc/notes/<version>.md` (for example `_misc/notes/3.6.16.md`), with an index. Publishing a version adds its file and one row in the index; it does not add a section here.
