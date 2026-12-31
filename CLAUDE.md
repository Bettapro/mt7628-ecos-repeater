# eCos firmware for the LV-WR01M repeater

Alternative firmware for the **LV-WR01M-V1.1** Wi-Fi repeater: MT7628KN SoC with 8 MB RAM, GigaDevice GD25Q16C 2 MB flash, stock U-Boot 1.1.3.

Origin: [eloirotava/mt7628-ecos-repeater](https://github.com/eloirotava/mt7628-ecos-repeater) at commit `3e0ff01e62e8d7c523c480586062c09d0e64c4fc`. Upstream is **archived**: no PRs or upstream proposals.

This folder is the project's **only git repository** (work branch `main`; `lv-wr01m` is an old ancestor): firmware at the root, tools in `_misc/tools/`, history notes in `_misc/notes/`, backlog in `_misc/backlog/`. Work sessions are opened here. Inside the repo, ignored by git: `_misc/build/` and `_misc/release/`. Other local material (`patches/`, `backup/`, `log/`, `vendor/`, `photo/`) is a local archive outside the repository, not referenced by path.

History: upstream 3e0ff01 + the historical patches 0001..0044 = commits "Patch 0001..0044". The patches are archive only: do not regenerate them or add new ones.

## Project rules

They take precedence over the general AZ guidelines.

### Language
- **Code, comments, log messages, web page texts, `_misc/tools/`:** in English.
- **Documentation:** English only (`CLAUDE.md`, `NOTE.md`, `_misc/notes/*.md`, `HOW_TO_INSTALL.md`). There are no Italian `*.it.md` versions: do not create them.
- **Commits:** in English. Subject: short, a noun or past participle (e.g. `Version 3.6.22: closed backlog items`). When a commit closes backlog items, the body lists only those items, one line each with the ID (`- BW012: ...`). No references to Claude and no `Co-Authored-By` in any commit.

### Code
- On the lines you touch, follow the file's style: SDK C with tabs and braces as in the file; page JavaScript ES5, no frameworks.
- **Line endings:** the repository is all LF (`.gitattributes` `* text=auto eol=lf`, local `core.autocrlf=false`): do not reintroduce CRLF.
- **Log messages:** if you change a `diag_printf` string, also update the page filters that recognise it (for example `logNoise` in `maint.js`).
- **Web pages:** every file in `websrc/web/` must stay under `LVWR_ZWEB_PAGE_MAX` (192 KB). Above it the server answers 500 and `_misc/tools/build.sh` stops the build.
- **Configuration key indexes:** fixed, never reused. A new key must be added in three places:
  - `include/cfg_id.h`, next free `CFG_SYS_` index (currently used up to 249; only 250-255 are left, the index is an 8-bit field);
  - `cfg/cfg_data.c`;
  - `config/ap_router/outline/profile.txt`, with an empty default if possible.
- **Backward compatibility:** not needed with old keys or old hashes, unless told otherwise.

### Device safety
There is only one device, and a flash error can make it unusable.
- **Never write the flash** (`ramboot install`, direct writes) without explicit authorization from the owner.
- **Wi-Fi calibration (0x40000) and bootloader (0x00000):** must never be touched. Only exception: `ramboot cal-restore`, for the calibration alone, with explicit authorization from the owner.
- **New firmware of doubtful reliability:** first "Test in RAM" (from the page) or `_misc/tools/ramtest2.py` via U-Boot.
- **Devices:** production units A and B; the test unit (also `192.168.11.1`, where Telnet is disabled; serial on COM5), all in repeater mode (the test unit with MAT "one MAC per client"). Tests are done on the test unit. The real addresses of the three devices are in `CLAUDE.local.md` (ignored by git).
- **Test in RAM via HTTP:**
  - `POST /firmware_apply.html?ACTION=check` validates the image, `ACTION=test` runs it in RAM; the file goes in the multipart field `firmware`.
  - `ACTION=install` writes the flash: never without authorization.
  - Every settings save (`setup_apply.html`) reboots and returns to the flash firmware: save the settings to test before loading the image in RAM.
- **Device passwords:** Claude does not type them, even if the user writes them in chat. The user enters them in a script started in the terminal (for example a local proxy that asks for the password with `getpass` and forwards HTTP and Telnet with authentication); Claude works on the already open session.

### Release and git
- **Commits** (work branch `main`; `lv-wr01m` is an old ancestor; remote `github` is the owner's, `origin` = archived upstream with push disabled; local identity = owner): made by the user. Claude suggests when to commit, only after tests pass and `git status` has been seen: one change per commit, message in English, files to add. Never `git add -A` / `git add .` blindly. Claude never pushes: the push to `github` is done by the user. The history must not be lost: keep the local repository and the `github` remote in step. Tags (`v3.5.16` etc.) and publishing only on explicit request.
- **`_misc/release/`**: inside the repository but ignored (no LFS); holds images, `SHA256SUMS.txt`, screenshots. `.gitignore` also excludes `__pycache__/`, `*.grp`, `ramtest.log`, `.claude/settings.local.json`, `.claude/az-orchestrator/`.
- **"Publishing a version"** means:
  1. copy the image to `_misc/release/`;
  2. add its hash to `_misc/release/SHA256SUMS.txt` and verify it with `sha256sum -c`;
  3. create `_misc/notes/<version>.md` with the notes (text and data of section "4. Publish", including the range of included commits, abbreviated hashes) and add the row to the index `_misc/notes/README.md` (version, date, title); no sections are added to `NOTE.md`;
  4. update the backlog (`_misc/backlog/`): delete the file and the index row of each item the version resolves, add a file and an index row for what was noticed and not done (next free ID number, see the index).
- **Honest verification:** in each version's notes write what was tested on the device and what was not.

## Structure

| Path | Content | In git |
|---|---|---|
| *(root)* | eCos firmware (upstream source + changes), `CLAUDE.md`, `NOTE.md`, `HOW_TO_INSTALL.md` | yes |
| `tools/` | upstream tools and tests (`test_wifi_ui.py`, `*_test.c`, `*_test.js`) | yes |
| `_misc/tools/` | clean build (`build.sh`), serial, TFTP, flash backup, test in RAM, U-Boot commands | yes |
| `_misc/notes/` | `<version>.md` (diary of each version) and `README.md` (index) | yes |
| `_misc/backlog/` | open items: `README.md` (index) and one `<ID>.md` per item | yes |
| *(local archive)* `patches/` | historical archive 0001..0044 | outside the repo, no path |
| `_misc/release/` | published images, `SHA256SUMS.txt`, screenshots | ignored by git |
| `_misc/build/` | build output (`.img`, `.elf` with symbols, logs), `ramtest.log` | ignored by git |
| *(local archive)* `backup/` | flash dumps: calibration, MAC, settings with passwords | **never** in the repo |
| *(local archive)* `log/`, `vendor/`, `photo/` | device logs (MAC, SSID), original firmware, board photos | outside the repo |

The tools in `_misc/tools/` are run from the repository root (`python _misc/tools/<script>.py`) and write their output to `_misc/build/`. For tests in RAM, serve the image folder with `_misc/tools/tftpd.py <folder>` (`_misc/release` for a published image, `_misc/build` for a new one).

## Workflow

### 1. Modify
Work in the repository root and commit there (see "Release and git").

### 2. Version
Update `SYS_INTERNEL_VER_STR` in `include/version.h`. The assertion in `tools/test_wifi_ui.py` is generic (`SYS_INTERNEL_VER_STR\s+"3\.\d+\.\d+"`): it does not need updating for every version.

### 3. Test and build
Docker container `ecosbuild` (Ubuntu 24.04, toolchain `mipsisa32-elf-gcc` 4.3.2). The folder is not shared with Docker: files are copied with `docker cp`. If Docker Desktop is paused, resume it.

- **Clean build** (the check that matters before publishing): `_misc/tools/build.sh [ref]` (default `HEAD`; warns if the ref is not HEAD; git archive, container, tests, make, uImage check). It builds only committed code and warns about uncommitted changes; it deletes `webpages/webcomp_sin` before `make` (tar zeroes the dates: the same applies to a manual build).
- **Scratch copies in the container:** each copy of the tree takes about 500 MB. Name them `/work_<task>` (or put them in `/tmp`) and delete them when the task ends. `build.sh` removes at every run those unchanged for 48 hours (`KEEP_HOURS`); `_misc/tools/build.sh --clean` does only the cleanup. Never leave the only copy of a change in the container.
- **Iterating on tests:** copy the changed files to `/work` (`docker cp`) and rerun `python3 tools/test_wifi_ui.py`.
- `test_wifi_ui.py` contains all the tests: C host tests (`tools/*_test.c`, `-D..._HOST_TEST`), CGI harness (`tools/wifi_ui_test.c`, compiles part of `cgi_api.c`), page tests in Node (`tools/wifi_ui_test.js`, `tools/firewall_ui_test.js`), source assertions.
- A failed test stops the build. Every new function has its tests.
- Compiler warnings must be compared with the existing ones: the notes report only the new ones.
- **`build.sh` output in `_misc/build/`** (`<hash7>` = commit): `eCos_root_<hash7>.img`, `xrouter_<hash7>.elf` (symbol map, needed to decode crashes), logs `test_<hash7>.log` etc. The image published in `_misc/release/` is instead named `eCos_LV-WR01M_<ver>.img`.
- **Image check:** uImage magic `0x27051956`; header and data CRCs correct; data size = file length minus 64 bytes.

### 4. Publish (only on request)
See "Release and git". `_misc/notes/<version>.md` and the row in `_misc/notes/README.md` must contain: image size and abbreviated SHA256; commit range; build time (UTC); number of PASS tests; what was tested on the device and what was not.

## Technical notes to remember

- **Work to do:** before proposing or starting changes, read the backlog index `_misc/backlog/README.md`.
- **MIPS 24KEc, little-endian:** unaligned accesses raise an exception and the device reboots.
  - Beware of fields added to structures holding packet buffers (bug 3.5.4-3.5.15 in `lib/ping.c`).
  - DMA areas must be 32-byte aligned: shared cache lines cause the `TxCoherent` hang (fixed in 3.5.12).
- **`diag_printf`:** goes to the serial port (57600 8N1) and is copied to Telnet. In a crash only the serial port shows the exception.
- **Telnet:** enabled from the page (System → Telnet); needs an admin password and a WPA2 network.
  - **CLI menus:** submenus `net` (`NET>`: `ifconfig`, `route tree`, `arp show`, `ipnat -l`, `fw rule`, `br show`, `ping`) and `cfg` (`CFG>`: `get`, `set`). Go back up with `up`.
  - **CLI output:** ends up in the console log (readable from the page) and in the syslog. Since 3.6.16 `cfg get` masks keys and passwords: do not read secrets with other commands.
  - **`ifconfig` counters:** per address, not per interface. Forwarded traffic and the NAT fast path do not appear in them: a "stuck Rx" does not prove that traffic is lost.
  - **One session at a time**, served by the same thread as the serial console. After a wrong password the thread stops for 2-10 s and keeps reading the input already queued, even with the connection closed (`cli/cmd_proc.c:400-410`). A script that sends commands before the login is confirmed blocks Telnet and serial for many minutes: on 9/12/2026 a reboot was needed. The script must send commands only after seeing a prompt (`OS>` after `os`), stop at "Access denied" and not reconnect in a loop (`listen` queue = 3).
  - **Performance commands:** `os` then `cpuload` (CPU load), `mbuf` (network buffers, "Failed to get"), `iwpriv ra0 show stainfo=all` (clients and entry towards the main router, MODE `4001`), `iwpriv ra0 show reptinfo` (repeater MAC entries), `iwpriv apcli0 show stat` (global radio counters, not just apcli0).
  - **`iwpriv ra0 show wtbl` without `=<index>` reboots the device** (`strlen(NULL)` in `cmm_info.c:5515`): always write `wtbl=N`. The AID from `stainfo` does not always match the WTBL index. WTBL counters are reset at every rate-adaptation cycle: they are snapshots.
- **Driver `FailedCount`** counts transmission attempts that failed and were then retransmitted, not lost frames (`hw_ctrl/cmm_asic_mt.c:1497-1530`). The "after retry" label in `ap_cfg.c` belongs to a branch not compiled for MT7628.
- **Speed tests:** first check with `netsh wlan show interfaces` that the PC is connected to the repeater (BSSID `00:e0:20:...`): Windows goes back to the main network on its own, for example after a repeater reboot. Reference of 9/12/2026: main network 38/13 Mbps; through the repeater 19.4/5.7 after a reboot, 2-4 Mbps upload before (summary in `NOTE.md`, "Wi-Fi: open causes").
- **Wi-Fi driver:** source in `ra305x_drivers/Jedi_7628/`, built with the firmware (not just a binary).
- **NAT networks:** in repeater mode there is no DNS relay on the device. Clients get DNS from upstream and the isolation rules must leave it reachable (see `_misc/notes/3.6.16.md`).
- **Wi-Fi driver commands:** `wlan_drv_set("raN", "Key=value")`. Access lists (`AccessPolicy`, `ACLAddEntry`, `ACLClearAll`) recheck connected clients on every change: turn the policy off while rebuilding a list (`wlan_apply_runtime`).
- **802.1X/RADIUS and WPS:** in the source but not compiled (`CONFIG_80211X_DAEMON` in the router `.config`, `HAS_WSC`/`HAS_WSC_V2` in the driver `config.mk`). Do not turn them on without reading "Features in the source but not compiled" in `NOTE.md`: both have open points, those of WPS are security defects.
- **Hardware, GPIO, LED, button, U-Boot and test in RAM details:** in `NOTE.md`; version history in `_misc/notes/` (index `_misc/notes/README.md`).
