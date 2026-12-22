# Open items (backlog)

Updated 18/12/2026, after 3.6.23.

Item IDs: `<type><theme><number>`, e.g. `BW001`; the number is global, in order of first appearance. Type: B = bug; E = enhancement/new feature; V = verification (test or measurement on the device); I = investigation/idea to evaluate. Theme: W = Wi-Fi/driver/power save/radio; N = network/NAT/DHCP/DNS/firewall/rate limit; U = web page/UI; S = system/CLI/Telnet/boot/logs/memory; G = group management (multi-device). IDs are permanent and never reused.

Last ID number used: 097. A new item takes the next number; numbers of closed items are never reused.

Kept current at every release: what is still open, so that whoever works on the firmware next starts from here. Remove an item when a release fixes it. Review reports of 07/12/2026 (critical review, reviews of patches 0030-0032) were in the work folder of that session; their open points are copied here.

| ID | Title | Group | Priority |
|---|---|---|---|
| [BS001](BS001.md) | TCP hang on the test unit (3.6.22 build) |  | P1 |
| [VW003](VW003.md) | Refusals | Client events (done in 3.6.22, driver event; what is left) | P3 |
| [IW004](IW004.md) | Limits of the MAC block | Client events (done in 3.6.22, driver event; what is left) | P4 |
| [IW005](IW005.md) | What the client-event listener should feed | Client events (done in 3.6.22, driver event; what is left) | P4 |
| [BU007](BU007.md) | Submit guard and Traffic rules | Built, not yet tested | P2 |
| [BS008](BS008.md) | Leftovers of the 3.6.18 review | Built, not yet tested | P3 |
| [VU009](VU009.md) | Page split not covered by host tests | Built, not yet tested | P4 |
| [IS010](IS010.md) | Login limiter with every slot refusing: a wrong password... | Light | P3 |
| [VS011](VS011.md) | SPI erase limit is now about 1.9 s per 64 KB block: check... | Light | P2 |
| [ES012](ES012.md) | `net ntp` is missing (`MODULE_NTP` off); the date of the... | Light | P4 |
| [IS013](IS013.md) | The address of the restart-reason record changes from build... | Light | P3 |
| [VS014](VS014.md) | Check that the restart-reason record survives a restart... | Light | P3 |
| [IG015](IG015.md) | A continuous flood of announcements faster than the... | Light | P4 |
| [IG016](IG016.md) | The TCP exchange of the group is still not authenticated... | Light | P3 |
| [BS017](BS017.md) | From the survey: `sched_net_apply` without a lock between... | Light | P2 |
| [VN018](VN018.md) | Tests still to do on the device: B8/B9 (a drop rule on an... | Light | P3 |
| [BW019](BW019.md) | Network 1 key mismatch after saving with a second network... | Light | P2 |
| [BN020](BN020.md) | When the first DNS changes, clients of NAT networks keep... | Light | P2 |
| [IS021](IS021.md) | `cmd_wireless` was audited in 3.6.17 for printing keys... | Light | P3 |
| [ES022](ES022.md) | `ifconfig` counters are per address, not per interface... | Light | P3 |
| [BU023](BU023.md) | Graphic glitch on the Status page | Light | P3 |
| [EN024](EN024.md) | DHCP of the NAT networks is not configurable... | Light | P3 |
| [EU025](EU025.md) | Page layout: the "Who may connect" part of the "Client... | Light | P3 |
| [VN026](VN026.md) | Load test with many clients, to be done on another device... | Light | P3 |
| [EG027](EG027.md) | Cards managed by the group (member device): today a yellow... | Light | P3 |
| [IW028](IW028.md) | Wi-Fi radio firmware provenance (checked 11/12/2026; no... | Light | P4 |
| [BW029](BW029.md) | Network buffer exhaustion on the test unit `.251`... | Light | P2 |
| [BU030](BU030.md) | Interface counters leave out the NAT networks (seen on... | Light | P2 |
| [BW031](BW031.md) | Network buffer exhaustion, timing note (owner, 14/12/2026... | Light | P3 |
| [BW032](BW032.md) | Buffer exhaustion from clients in power save | Light | P1 |
| [VN033](VN033.md) | Per-client speed limit on NAT networks | Light | P2 |
| [VW034](VW034.md) | "lvwr: ps retrieve failed" frequency | Light | P2 |
| [IW036](IW036.md) | `late` spikes in `txd diag` (not corruption): `late` counts... | Light | P3 |
| [IW037](IW037.md) | Same-class sites of the TX descriptor defect and fix F2... | Light | P2 |
| [IW038](IW038.md) | Other facts from the 14/12/2026 logs (`log/extender-log... | Light | P3 |
| [EG039](EG039.md) | Group NAT networks: one address plan for the whole group, a... | Light | P3 |
| [IW040](IW040.md) | Idea (to study, 14/12/2026, from memory and not verified... | Light | P4 |
| [BS041](BS041.md) | Telnet misbehaves with PuTTY (owner, 12/12/2026; screenshot... | Light | P3 |
| [EU043](EU043.md) | Page lists as their own file (follow-up of the `index.js`... | Light | P4 |
| [VN044](VN044.md) | NAT networks with a client were never tested in router or... | Light | P3 |
| [BG045](BG045.md) | `group_cfg_precommit`: a member can pull generation N+1... | Light | P3 |
| [IW046](IW046.md) | `health_client_rejoined` depends on `StaConnectTime` (3 s... | Light | P3 |
| [VS047](VS047.md) | Boot wait for the Wi-Fi interfaces: confirm that... | Light | P3 |
| [BS048](BS048.md) | Incremental builds in `/work` do not refresh... | Light | P4 |
| [IW049](IW049.md) | SETKEYS about every 5 min per client: find which clients... | Light | P3 |
| [IG050](IG050.md) | The controller published generation 13 of the group 8 s... | Light | P4 |
| [ES051](ES051.md) | Default time zone: with `SYS_TZ_OFFSET` empty the device... | Light | P3 |
| [IS052](IS052.md) | Event order and time at boot (owner, 3.6.22 build on the... | Light | P3 |
| [BN053](BN053.md) | DHCP leases per NAT network: this file says 32 (`LEASES`)... | Light | P3 |
| [IW054](IW054.md) | `stainfo=all` column Idle reads about 300 for every IoT... | Light | P4 |
| [BS055](BS055.md) | Test environment only: `/work` in the `ecosbuild` container... | Light | P1 |
| [VW056](VW056.md) | Check `CW_SETTLE_S` (5 s) with a wrong password on other... | Light | P4 |
| [IW057](IW057.md) | Client reconciliation runs only in the `client_watch`... | Light | P3 |
| [VS058](VS058.md) | Memory measures (test unit, 3.6.22 builds) | Light | P3 |
| [IS059](IS059.md) | Test count: 100 PASS in one run of the round against 104 in... | Light | P4 |
| [EN061](EN061.md) | Devices list, settings per network in one entry (owner... | Medium | P3 |
| [EG062](EG062.md) | Group member restart (owner request 10/12/2026): a member... | Medium | P3 |
| [ES063](ES063.md) | Behaviour tests instead of source assertions, most valuable... | Medium | P2 |
| [BS065](BS065.md) | Network buffers event is blind to peaks: `health_resources`... | Medium | P2 |
| [IW066](IW066.md) | Upload through the repeater and buffers vs uptime (hand... | Medium | P2 |
| [EU067](EU067.md) | Repeater name (owner request 10/12/2026, accepted as... | Page (UI) | P2 |
| [EU068](EU068.md) | Network box: Type as two side-by-side buttons (Bridge /... | Page (UI) | P4 |
| [EU069](EU069.md) | `window.confirm` -> `<dialog>` with clear risk text and... | Page (UI) | P3 |
| [EU070](EU070.md) | Forms: `aria-describedby` for help, `label for=`... | Page (UI) | P4 |
| [BU071](BU071.md) | Repaint: client rows rebuilt every 10 s can move a button... | Page (UI) | P3 |
| [EU096](EU096.md) | Sidebar header and footer take too much vertical space | Page (UI) | P4 |
| [EU097](EU097.md) | Graphic state of networks that are off in the traffic table | Page (UI) | P4 |
| [IU072](IU072.md) | Polling: Status does 3 fetches every 10 s (`device_state`... | Performance (measure first) | P3 |
| [EU073](EU073.md) | Payload: minify JS/CSS in the build and lazy-load rarely... | Performance (measure first) | P3 |
| [IS074](IS074.md) | Wi-Fi driver built with `-DDBG`... | Performance (measure first) | P3 |
| [IS075](IS075.md) | UART putc waits for THRE twice per char with interrupts off... | Performance (measure first) | P2 |
| [IU076](IU076.md) | HTTP single worker with `Connection: close`... | Performance (measure first) | P4 |
| [IS077](IS077.md) | Router modules pre-linked with `-Wl,-r` may defeat... | Performance (measure first) | P4 |
| [IS078](IS078.md) | Thread stacks over-provisioned (sched 3.2/8 KB, monitor... | Performance (measure first) | P3 |
| [IS079](IS079.md) | `health_tick` and the SNTP retry share the sched thread... | Performance (measure first) | P3 |
| [BW095](BW095.md) | Wi-Fi TX engine wedged at cold boot, sensitive to init timing | Wi-Fi behaviour | P1 |
| [EW081](EW081.md) | After an uplink drop all AP clients are disassociated and... | Wi-Fi behaviour | P2 |
| [BW082](BW082.md) | `MtPsWatchDog` HIT keeps firing for a Wcid whose client had... | Wi-Fi behaviour | P2 |
| [BW083](BW083.md) | `Error CmdPsRetrieveStartRspFromCR(511) wcid=2... | Wi-Fi behaviour | P2 |
| [IW084](IW084.md) | Beacon queue recovery (`BcnPkt not idle`, `flush result`)... | Wi-Fi behaviour | P3 |
| [IW085](IW085.md) | "ICV Error" bursts about every 2 h at hh:16 (main router... | Wi-Fi behaviour | P4 |
| [ES086](ES086.md) | `tools/test_wifi_ui.py`: `--only` filter and parallel gcc... | Tooling/tests | P3 |
| [ES087](ES087.md) | On-device smoke script using `_misc/tools/devproxy.py`... | Tooling/tests | P2 |
| [IS088](IS088.md) | CPU 15-minute average 27% while 1 and 5 min were 1%... | Observation | P3 |
| [IS089](IS089.md) | Periodic SNTP step ("clock corrected by 3 s" every few... | Observation | P4 |
| [IN090](IN090.md) | Bridge `-- loop` messages (low priority, observed once)... | Observation | P4 |
| [IS091](IS091.md) | `CFG_commit: 1 update!` about 1 h after boot (low priority... | Observation | P4 |
| [IW092](IW092.md) | Guest network minimum signal about -80 dBm: client "Gavin"... | Settings to apply on the units (not firmware) | P3 |
| [IW093](IW093.md) | .252 uplink -70/-74 dBm: position or antenna | Settings to apply on the units (not firmware) | P3 |
| [IG094](IG094.md) | Group security depends on the quality of the passphrase... | Group security (reduced, not closed) | P4 |
