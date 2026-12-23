# Open items (backlog)

Updated 23/12/2026: 3.6.24 released, installed on the test unit and on one production unit; backlog reduced by owner decision (items dropped, merged or closed without a device test).

Item IDs: `<type><theme><number>`, e.g. `BW001`; the number is global, in order of first appearance. Type: B = bug; E = enhancement/new feature; V = verification (test or measurement on the device); I = investigation/idea to evaluate. Theme: W = Wi-Fi/driver/power save/radio; N = network/NAT/DHCP/DNS/firewall/rate limit; U = web page/UI; S = system/CLI/Telnet/boot/logs/memory; G = group management (multi-device). IDs are permanent and never reused.

Last ID number used: 135. A new item takes the next number; numbers of closed items are never reused.

Kept current at every release: what is still open, so that whoever works on the firmware next starts from here. Remove an item when a release fixes it. Review reports of 07/12/2026 (critical review, reviews of patches 0030-0032) were in the work folder of that session; their open points are copied here.

Status: `to do` = work not done; `partly done` = part done, part open; `to test` = change made or check defined, still to be verified on the device or in the page; `observe` = wait for it to happen again or for a log line.

| ID | Title | Group | Priority | Status |
|---|---|---|---|---|
| [VW003](VW003.md) | Refusals | Client events (done in 3.6.22, driver event; what is left) | P3 | to test |
| [BS008](BS008.md) | Leftovers of the 3.6.18 review | Built, not yet tested | P3 | to test |
| [BU127](BU127.md) | Every networks save erases UPLINK_BSSID | Built, not yet tested | P2 | to test |
| [BS101](BS101.md) | Telnet and log leftovers of the console review | Light | P4 | to test |
| [BS017](BS017.md) | From the survey: `sched_net_apply` without a lock between... | Light | P2 | to test |
| [VN018](VN018.md) | Tests still to do on the device: B8/B9 (a drop rule on an... | Light | P3 | to test |
| [BN020](BN020.md) | When the first DNS changes, clients of NAT networks keep... | Light | P2 | to test |
| [EN024](EN024.md) | DHCP of the NAT networks is not configurable... | Light | P3 | partly done |
| [EU025](EU025.md) | Page layout: the "Who may connect" part of the "Client... | Light | P3 | to test |
| [EG027](EG027.md) | Cards managed by the group (member device): today a yellow... | Light | P3 | to test |
| [BU030](BU030.md) | Interface counters leave out the NAT networks (seen on... | Light | P2 | to test |
| [BW032](BW032.md) | Buffer exhaustion from clients in power save | Light | P1 | to test |
| [VN033](VN033.md) | Per-client speed limit on NAT networks | Light | P2 | to test |
| [EG039](EG039.md) | Group NAT networks: clients moving between units | Light | P3 | partly done |
| [BS041](BS041.md) | Telnet misbehaves with PuTTY (owner, 12/12/2026; screenshot... | Light | P3 | to test |
| [VS047](VS047.md) | Boot wait for the Wi-Fi interfaces: confirm that... | Light | P3 | to test |
| [BN053](BN053.md) | DHCP leases per NAT network (`LEASES` 64, to be tested)... | Light | P3 | to test |
| [VW056](VW056.md) | Check `CW_SETTLE_S` (5 s) with a wrong password on other... | Light | P4 | to test |
| [BG098](BG098.md) | Generation N+1 kept only in RAM after a failed save or with `SAVE=0`... | Light | P3 | to test |
| [BS102](BS102.md) | HTTP: slow or never-closing clients can hold the only worker or the sockets | Light | P2 | to test |
| [BN108](BN108.md) | WireGuard WSS mode: the watchdog is not reached while DNS fails | Light | P2 | to test |
| [BN109](BN109.md) | WireGuard UDP: the peer name is resolved once per boot | Light | P2 | to test |
| [BN113](BN113.md) | Router modes: the management page answers at the WAN address | Light | P2 | to test |
| [BN115](BN115.md) | Repeater mode: no ping to the upstream LAN from a WireGuard network | Light | P4 | to test |
| [BS118](BS118.md) | Web install and Telnet ramboot at the same moment can mix modes | Light | P4 | to test |
| [BN128](BN128.md) | Saved DHCP leases can fill the settings window in router mode | Light | P3 | to test |
| [BN131](BN131.md) | WireGuard: the wg0 interface can be attached twice | Light | P4 | to test |
| [EN061](EN061.md) | Devices list, settings per network in one entry (owner... | Medium | P3 | to do |
| [EG062](EG062.md) | Group member restart (owner request 10/12/2026): a member... | Medium | P3 | to do |
| [BS065](BS065.md) | Network buffers event is blind to peaks: `health_resources`... | Medium | P2 | to test |
| [EU067](EU067.md) | Repeater name (owner request 10/12/2026, accepted as... | Page (UI) | P2 | to test |
| [EU097](EU097.md) | Graphic state of networks that are off in the traffic table | Page (UI) | P4 | to test |
| [EU135](EU135.md) | One dialog for every confirmation and prompt of the page | Page (UI) | P3 | to do |
| [EW123](EW123.md) | TX diagnostics cost 10 KB of RAM and reads on every frame | Performance (measure first) | P4 | to do |
| [BW095](BW095.md) | Wi-Fi TX engine wedged at cold boot, sensitive to init timing | Wi-Fi behaviour | P1 | to do |
| [BW134](BW134.md) | "One MAC per client" mode: first access after a pause fails for about 15 s | Wi-Fi behaviour | P3 | to do |
| [EW081](EW081.md) | After an uplink drop all AP clients are disassociated and... | Wi-Fi behaviour | P2 | to test |
