# Open items (backlog)

Updated 22/12/2026, after 3.6.23 (code review, a production Status reading, fixes not yet released and partly tested on the test unit).

Item IDs: `<type><theme><number>`, e.g. `BW001`; the number is global, in order of first appearance. Type: B = bug; E = enhancement/new feature; V = verification (test or measurement on the device); I = investigation/idea to evaluate. Theme: W = Wi-Fi/driver/power save/radio; N = network/NAT/DHCP/DNS/firewall/rate limit; U = web page/UI; S = system/CLI/Telnet/boot/logs/memory; G = group management (multi-device). IDs are permanent and never reused.

Last ID number used: 130. A new item takes the next number; numbers of closed items are never reused.

Kept current at every release: what is still open, so that whoever works on the firmware next starts from here. Remove an item when a release fixes it. Review reports of 07/12/2026 (critical review, reviews of patches 0030-0032) were in the work folder of that session; their open points are copied here.

Status: `to do` = work not done; `partly done` = part done, part open; `to test` = change made or check defined, still to be verified on the device or in the page; `observe` = wait for it to happen again or for a log line.

| ID | Title | Group | Priority | Status |
|---|---|---|---|---|
| [VW003](VW003.md) | Refusals | Client events (done in 3.6.22, driver event; what is left) | P3 | to test |
| [IW005](IW005.md) | What the client-event listener should feed | Client events (done in 3.6.22, driver event; what is left) | P4 | partly done |
| [BU007](BU007.md) | Submit guard and Traffic rules | Built, not yet tested | P3 | to do |
| [BS008](BS008.md) | Leftovers of the 3.6.18 review | Built, not yet tested | P3 | partly done |
| [VU009](VU009.md) | Page split not covered by host tests | Built, not yet tested | P4 | to do |
| [BS124](BS124.md) | Configuration list in RAM grows without a size check | Built, not yet tested | P2 | to test |
| [BN125](BN125.md) | DHCP server: unchecked message type and host name written over a literal | Built, not yet tested | P2 | to test |
| [BW126](BW126.md) | Networks 2+ can stay without beacons after a DMA reset | Built, not yet tested | P2 | to test |
| [BU127](BU127.md) | Every networks save erases UPLINK_BSSID | Built, not yet tested | P2 | to test |
| [IS010](IS010.md) | Login limiter with every slot refusing: a wrong password... | Light | P3 | to do |
| [ES012](ES012.md) | `net ntp` is missing (`MODULE_NTP` off); the date of the... | Light | P4 | to do |
| [IG015](IG015.md) | A continuous flood of announcements faster than the... | Light | P4 | to do |
| [BS101](BS101.md) | Telnet and log leftovers of the console review | Light | P4 | to do |
| [BS017](BS017.md) | From the survey: `sched_net_apply` without a lock between... | Light | P2 | to test |
| [VN018](VN018.md) | Tests still to do on the device: B8/B9 (a drop rule on an... | Light | P3 | to test |
| [BW019](BW019.md) | Network 1 key mismatch after saving with a second network... | Light | P2 | observe |
| [BN020](BN020.md) | When the first DNS changes, clients of NAT networks keep... | Light | P2 | to test |
| [ES022](ES022.md) | `ifconfig` counters are per address, not per interface... | Light | P3 | to do |
| [BU023](BU023.md) | Graphic glitch on the Status page | Light | P3 | to test |
| [EN024](EN024.md) | DHCP of the NAT networks is not configurable... | Light | P3 | to do |
| [EU025](EU025.md) | Page layout: the "Who may connect" part of the "Client... | Light | P3 | to test |
| [VN026](VN026.md) | Load test with many clients, to be done on another device... | Light | P3 | to test |
| [EG027](EG027.md) | Cards managed by the group (member device): today a yellow... | Light | P3 | to test |
| [IW028](IW028.md) | Wi-Fi radio firmware: a newer E2 build exists, not tried | Light | P4 | to do |
| [BU030](BU030.md) | Interface counters leave out the NAT networks (seen on... | Light | P2 | to test |
| [BW032](BW032.md) | Buffer exhaustion from clients in power save | Light | P1 | to test |
| [VN033](VN033.md) | Per-client speed limit on NAT networks | Light | P2 | to test |
| [VW034](VW034.md) | "lvwr: ps retrieve failed" frequency | Light | P2 | to test |
| [IW036](IW036.md) | `late` spikes in `txd diag` (not corruption): `late` counts... | Light | P3 | to do |
| [EG039](EG039.md) | Group NAT networks: one address plan for the whole group, a... | Light | P3 | to do |
| [BS041](BS041.md) | Telnet misbehaves with PuTTY (owner, 12/12/2026; screenshot... | Light | P3 | to test |
| [EU043](EU043.md) | Page lists as their own file (follow-up of the `index.js`... | Light | P4 | to do |
| [VN044](VN044.md) | NAT networks with a client were never tested in router or... | Light | P3 | to test |
| [BG045](BG045.md) | `group_cfg_precommit`: a member can pull generation N+1... | Light | P3 | to test |
| [VS047](VS047.md) | Boot wait for the Wi-Fi interfaces: confirm that... | Light | P3 | to test |
| [IW049](IW049.md) | SETKEYS about every 5 min per client: find which clients... | Light | P3 | to do |
| [IG050](IG050.md) | The controller published generation 13 of the group 8 s... | Light | P4 | observe |
| [BN053](BN053.md) | DHCP leases per NAT network (`LEASES` 64, to be tested)... | Light | P3 | to test |
| [VW056](VW056.md) | Check `CW_SETTLE_S` (5 s) with a wrong password on other... | Light | P4 | to test |
| [IW057](IW057.md) | Client reconciliation runs only in the `client_watch`... | Light | P3 | to do |
| [VS058](VS058.md) | Memory measures (test unit, 3.6.22 builds) | Light | P3 | to test |
| [BG098](BG098.md) | Generation N+1 kept only in RAM after a failed save or with `SAVE=0`... | Light | P3 | to test |
| [BS102](BS102.md) | HTTP: slow or never-closing clients can hold the only worker or the sockets | Light | P2 | partly done |
| [BU104](BU104.md) | Per-client traffic counter is 32 bit and restarts past 4 GB | Light | P4 | to do |
| [BS106](BS106.md) | Settings restore accepts a truncated file, backup can be short | Light | P2 | to do |
| [BS107](BS107.md) | One failed settings save after a power loss between two records | Light | P4 | to do |
| [BN108](BN108.md) | WireGuard WSS mode: the watchdog is not reached while DNS fails | Light | P2 | to do |
| [BN109](BN109.md) | WireGuard UDP: the peer name is resolved once per boot | Light | P2 | to do |
| [BG110](BG110.md) | Group member: no retry after a failed save of a pulled configuration | Light | P3 | to do |
| [BG111](BG111.md) | A replayed announcement can shut out the group controller | Light | P4 | to do |
| [BG112](BG112.md) | ROLE=off saved during a pull: the last package is still applied | Light | P4 | to do |
| [BN113](BN113.md) | Router modes: the management page answers at the WAN address | Light | P2 | to do |
| [BN114](BN114.md) | DHCPDECLINE on NAT networks frees the address at once | Light | P3 | to do |
| [BN115](BN115.md) | Repeater mode: no ping to the upstream LAN from a WireGuard network | Light | P4 | to do |
| [BS117](BS117.md) | Scheduled restart in the hour of the daylight saving change | Light | P4 | to do |
| [BS118](BS118.md) | Web install and Telnet ramboot at the same moment can mix modes | Light | P4 | to do |
| [BS119](BS119.md) | devproxy.py: unchecked command endpoint and unsafe Telnet login | Light | P2 | to do |
| [BS120](BS120.md) | Flash backup is not verified by a second read | Light | P2 | to do |
| [BU121](BU121.md) | Saving the device name does not wait for the restart | Light | P4 | to do |
| [BS122](BS122.md) | CI: images uploaded after a failed check, no image size check | Light | P4 | to do |
| [BN128](BN128.md) | Saved DHCP leases can fill the settings window in router mode | Light | P3 | to do |
| [BS129](BS129.md) | CFG_set2 appends to the factory block without a size check | Light | P4 | to do |
| [BN130](BN130.md) | DHCP option parsing reads past the options and skips wrongly | Light | P4 | to do |
| [EN061](EN061.md) | Devices list, settings per network in one entry (owner... | Medium | P3 | to do |
| [EG062](EG062.md) | Group member restart (owner request 10/12/2026): a member... | Medium | P3 | to do |
| [ES063](ES063.md) | Behaviour tests instead of source assertions, most valuable... | Medium | P2 | partly done |
| [BS065](BS065.md) | Network buffers event is blind to peaks: `health_resources`... | Medium | P2 | to test |
| [IW066](IW066.md) | Upload through the repeater and buffers vs uptime (hand... | Medium | P2 | to do |
| [EU067](EU067.md) | Repeater name (owner request 10/12/2026, accepted as... | Page (UI) | P2 | to test |
| [EU068](EU068.md) | Network box: Type as two side-by-side buttons (Bridge /... | Page (UI) | P4 | to test |
| [EU069](EU069.md) | `window.confirm` -> `<dialog>` with clear risk text and... | Page (UI) | P3 | to do |
| [EU070](EU070.md) | Forms: `aria-describedby` for help, `label for=`... | Page (UI) | P4 | partly done |
| [BU071](BU071.md) | Repaint: client rows rebuilt every 10 s can move a button... | Page (UI) | P3 | to test |
| [EU097](EU097.md) | Graphic state of networks that are off in the traffic table | Page (UI) | P4 | to test |
| [IU099](IU099.md) | Forced colours: selected button of the network Type control... | Page (UI) | P4 | to do |
| [IU072](IU072.md) | Polling: Status does 3 fetches every 10 s (`device_state`... | Performance (measure first) | P3 | partly done |
| [EU073](EU073.md) | Payload: minify JS/CSS in the build and lazy-load rarely... | Performance (measure first) | P3 | to do |
| [IS074](IS074.md) | Wi-Fi driver built with `-DDBG`... | Performance (measure first) | P3 | to do |
| [IS075](IS075.md) | UART putc waits for THRE twice per char with interrupts off... | Performance (measure first) | P2 | to do |
| [IU076](IU076.md) | HTTP single worker with `Connection: close`... | Performance (measure first) | P4 | to do |
| [IS077](IS077.md) | Router modules pre-linked with `-Wl,-r` may defeat... | Performance (measure first) | P4 | to do |
| [IS078](IS078.md) | Thread stacks over-provisioned (sched 3.2/8 KB, monitor... | Performance (measure first) | P3 | to do |
| [EN116](EN116.md) | Two configuration lookups per packet check in fil.c | Performance (measure first) | P4 | to do |
| [EW123](EW123.md) | TX diagnostics cost 10 KB of RAM and reads on every frame | Performance (measure first) | P4 | to do |
| [BW095](BW095.md) | Wi-Fi TX engine wedged at cold boot, sensitive to init timing | Wi-Fi behaviour | P1 | to do |
| [EW081](EW081.md) | After an uplink drop all AP clients are disassociated and... | Wi-Fi behaviour | P2 | to test |
| [IW084](IW084.md) | Beacon queue recovery (`BcnPkt not idle`, `flush result`)... | Wi-Fi behaviour | P3 | to test |
| [IW085](IW085.md) | "ICV Error" bursts about every 2 h at hh:16 (main router... | Wi-Fi behaviour | P4 | observe |
| [IS089](IS089.md) | Periodic SNTP step ("clock corrected by 3 s" every few... | Observation | P4 | observe |
| [IN090](IN090.md) | Bridge `-- loop` messages (low priority, observed once)... | Observation | P4 | observe |
| [IS091](IS091.md) | `CFG_commit: 1 update!` about 1 h after boot (low priority... | Observation | P4 | observe |
| [IW092](IW092.md) | Guest network minimum signal about -80 dBm: client "Gavin"... | Settings to apply on the units (not firmware) | P3 | to do |
| [IW093](IW093.md) | .252 uplink -70/-74 dBm: position or antenna | Settings to apply on the units (not firmware) | P3 | to do |
| [IG094](IG094.md) | Group security depends on the quality of the passphrase... | Group security (reduced, not closed) | P4 | partly done |
