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
| Ethernet port | 1 (LAN MAC 00:e0:20:2a:ff:18, Wi-Fi 00:e0:20:2a:ff:17) |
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
# env: CONTAINER (default ecosbuild), OUT_DIR (default _misc/build)
```

Steps in the container: install tools, unpack the tree in `/work`, UI tests (blocking), page size check, `make kernel`, `make module`, uImage check (magic, header and data CRC, data size = file size - 64). The historical patches are no longer used.
Output in `_misc/build/` (ignored by git), named with the short commit hash: `eCos_root_<hash7>.img` (uImage, gzip/LZMA with `zload` loader), `test_<hash7>.log`, `kernel_<hash7>.log`, `module_<hash7>.log`, and `xrouter_<hash7>.elf` (the symbol map, copied from `/work/ra305x_ap_adv/ra305x_router/xrouter`).
Fixes compared to the workflow: `libstdc++5` downloaded over HTTPS (over HTTP the network blocked it), `tcl` and `nodejs` packages added. The tracked prebuilt `webpages/webcomp_sin` is deleted so it is rebuilt from source.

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
- Without DHCP, the rescue IP **192.168.11.1** is used at once by default (`SYS_RESCUE_WAIT`, see README) (PC: 192.168.11.100/24 on the USB adapter "Ethernet 4").
- Web UI working (verified by the user), telnet port 23. Factory defaults: no admin password, open Wi-Fi (see README); the passwords set at first setup are not written here.
- On first boot it rewrote the configuration (`CFG_save`, SSID `WiFi-Repeater-00E0202AFF17`).
- `ramboot flash-info`: boot/env CRC (`9014cbea`) and calibration CRC (`33098bff`) identical to the backup.
- `ramboot install-check` passed for both `eCos_root.img` and the original `stock.img`: the write would touch only 0x50000–0x110000 (0x130000 for the original).
- The CLI has submenus: `os` enters, `up` returns to the top level.

### `ramboot` commands (from the new firmware)

```
ramboot status | dma-check | watchdog-test | flash-info
ramboot check|boot|install-check <TFTP-IP> <uImage-file>
ramboot install <TFTP-IP> <uImage-file> CONFIRM-FLASH
```

## Firmware update from the PC (curl), also when the page does not open

The HTTP API `/firmware_apply.html` is a separate address from the page: it works even if `index.html` does not load (e.g. 3.4.0, error 500). From PowerShell in the folder with the image (`curl.exe` is part of Windows; it asks for the admin password):

```powershell
curl.exe -u admin -H "Expect:" -F "firmware=@eCos_LV-WR01M_X.Y.Z.img" "http://10.147.254.252/firmware_apply.html?ACTION=test"
curl.exe -u admin -H "Expect:" -F "firmware=@eCos_LV-WR01M_X.Y.Z.img" "http://10.147.254.252/firmware_apply.html?ACTION=install"
```

- `ACTION=check` only validates, `test` runs the image in RAM (a restart returns to the installed firmware), `install` writes the firmware partition (settings and calibration kept) and restarts. Answer `OK` = image accepted; otherwise `ERROR: ...`.
- **`-H "Expect:"` is required**: for large uploads curl first sends only the headers with `Expect: 100-continue` and waits for a reply the web server never sends; the server reads an empty body and closes, and curl reports `(26) Failed to open/read local data from file/application` (misleading: the file is fine). The browser never sends `Expect`.
- Requires an admin password set. Progress: `GET /wifi_state.html`, field `firmware.state`.
- Address: the device's IP, or the rescue address 192.168.11.1 via cable.

## Recovery

- New firmware installed but unwanted: `ramboot install <IP-PC> stock.img CONFIRM-FLASH` (the original image from the backup passes validation).
- Firmware in flash that does not boot: U-Boot stays intact → boot the new firmware from RAM (procedure above), then `ramboot install` the original.
- Last resort: external SPI programmer with `backup/flash_full.bin`.

## Lessons learned

Short summary of the causes that cost the most time; the full account is in the version file of `notes/` named in each point.

- **Unaligned access (3.5.15, 3.5.16).** The MIPS 24KEc refuses unaligned loads and stores with an exception, and the device restarts. A one-byte field added to `pinger_t` in 3.5.4 moved the packet buffer `outpack` to an odd offset, so building a ping or traceroute request restarted the device (found only in 3.5.16, after the first fix in 3.5.15 was not enough). Fields added to structures that contain packet buffers must keep the buffer aligned; `lib/ping.c` has a compile-time check.
- **DMA alignment and `TxCoherent` (3.5.12).** The DMA descriptor areas of the vendor driver (`DescMBuf`, `FirstTx_SIZE`) were not aligned to the 32-byte cache lines and shared a line with ordinary variables; the write-back of that line overwrote the first descriptor of the AC_BE ring and the Wi-Fi hung under load (`>>>TxCoherent<<<` flooding the console). DMA areas must be aligned to 32 bytes.
- **Cause of the "memory corruption" (3.3.5).** Not a memory corruption: `rt_convert_sglist_to_mbuf()` (`os/ecos/rbus_main_end.c`) copied the Ethernet/IP/TCP headers in front of the data inside a cluster that TCP shares with the socket send buffer, so the data of a retransmission or a later send was damaged. It affected only what the device sends over TCP on Wi-Fi (pages, downloaded log and settings, telnet). The shortcut is now used only when the cluster is not shared.
- **Flash safety (3.6.10).** The bootloader (0x00000) and the Wi-Fi calibration (0x40000) must never be touched. The console commands `os spi wr` and `os spi er`, which wrote any address, are refused; firmware goes through `ramboot install` and settings through the configuration. A restart waits for a firmware install in progress and for the pending configuration save. New or doubtful firmware is tried first with "Test in RAM" (or `tools/ramtest2.py` via U-Boot): a restart returns to the firmware in flash.

## Accepted limits

Known and accepted, no work planned (others are in the version notes).

- **Power save (BW032):** no global reserve of network clusters for the other traffic, no ring slots reserved for management and token frames, no flush of the power-save queues when the pool stays above 90%; the `ps_rl` log counters are shared (harmless). The retrieve is a state machine shared with the closed radio firmware: try a change only on the test unit. Open observation: about 7000-10000 `bar[0]` per hour (`SendRefreshBAR` at the end of every retrieve), not tied to one client.
- **Telnet and log:** a send can sleep while the network buffers are exhausted (`M_WAIT` in `uipc_socket.c`; bounded wait); a log line of another thread does not reach Telnet while the console is sending or its send buffer is full (it stays on serial and in the log); a message over 128 bytes is sent in pieces; commands that read a key on purpose (`show` for WEP, PMK and WPS values, and with `Debug=3` some WPS and association dumps) still return it, so do not share a log collected after them; `nc` and scripts receive 6 bytes of negotiation before the first prompt; arrow keys leave `[A` on the line until the history redraws it.
- **HTTP and TCP:** the time limits cover every TCP socket closed by the application; a client away for more than about 30 s while a connection closes can be reset, and a reader with a closed window for more than 60 s is cut off; a client that acknowledges one byte every 60 s keeps its socket, and incomplete requests delay the others by a few seconds; the limit is per response, so several slow clients in a row each hold the worker for about 30 s; the settings backup has no `Content-Length` (the `#END` line shows a cut file).
- **Saved DHCP leases (router mode):** before the clock is set, new leases are the first left out; after a restart, a client whose lease was not saved can get another address.
- **Speed limit on NAT networks:** DOWN also counts the device's own traffic to the client; UP counts IP only; traffic between NAT networks is counted twice; above 64 active clients an entry is evicted and its limit is lost.
- **Devices list in a group:** a member with an older firmware silently drops the new entries: update all members together.
- **DNS per NAT network:** decided not to add lease time, on/off switch for networks 2-7, domain name, NTP option, more than 64 leases per network.

## Open items (backlog)

Moved to [`_misc/backlog/`](_misc/backlog/README.md): one file per item (`<ID>.md`), index in `README.md`.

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
