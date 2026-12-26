# Open items (backlog)

Updated 25/12/2026: backlog cleaned after 3.6.27; checks that share a test occasion are one item. 13 open items: 10 to test, 2 to observe, 1 to do (a page label).

Item IDs: `<type><theme><number>`, e.g. `BW001`; the number is global, in order of first appearance. Type: B = bug; E = enhancement/new feature; V = verification (test or measurement on the device); I = investigation/idea to evaluate. Theme: W = Wi-Fi/driver/power save/radio; N = network/NAT/DHCP/DNS/firewall/rate limit; U = web page/UI; S = system/CLI/Telnet/boot/logs/memory; G = group management (multi-device). IDs are permanent and never reused.

Last ID number used: 145. A new item takes the next number; numbers of closed items are never reused.

Kept current at every release: what is still open, so that whoever works on the firmware next starts from here. Remove an item when a release fixes it. An item that absorbed others names their IDs. Accepted limits are in `NOTE.md`, section "Accepted limits", or in the version notes. Review reports of 07/12/2026 (critical review, reviews of patches 0030-0032) were in the work folder of that session; their open points are copied here.

Status: `to do` = work not done; `partly done` = part done, part open; `to test` = change made or check defined, still to be verified on the device or in the page; `observe` = wait for it to happen again or for a log line.

| ID | Title | Group | Priority | Status |
|---|---|---|---|---|
| [BW032](BW032.md) | Phone session: power save, refusals, wrong password, devices list | Test sessions | P1 | to test |
| [BN113](BN113.md) | Router and gateway mode session | Test sessions | P2 | to test |
| [EU067](EU067.md) | Group session: names, generations, member cards, restart | Test sessions | P2 | to test |
| [BN108](BN108.md) | WireGuard session: DNS failure, peer address change, DNS in the tunnel | Test sessions | P2 | to test |
| [BS017](BS017.md) | Telnet and console session | Test sessions | P2 | to test |
| [BU127](BU127.md) | Page session: uplink pin, stale page, Devices card, buttons | Test sessions | P2 | to test |
| [BU030](BU030.md) | NAT network session: counters, speed limit, own DNS | Test sessions | P2 | to test |
| [BS102](BS102.md) | HTTP: slow or never-closing clients | Test sessions | P2 | to test |
| [BS140](BS140.md) | Cable and boot checks | Test sessions | P3 | to test |
| [BW095](BW095.md) | Wi-Fi TX engine wedged at cold boot, sensitive to init timing | Wi-Fi behaviour | P1 | observe |
| [BW144](BW144.md) | Repeater entry of the unit got no answer from the main router (trigger unknown) | Wi-Fi behaviour | P2 | observe |
| [EW081](EW081.md) | Uplink drops: AP clients disassociated, group key removal | Wi-Fi behaviour | P2 | to test |
| [EU145](EU145.md) | "Stack headroom" box shows the stack used | Page (UI) | P4 | to do |
