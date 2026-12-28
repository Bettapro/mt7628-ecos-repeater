# Open items (backlog)

Updated 28/12/2026: **10 open items** (BG146, BW095, IW148, EU153, BW154 and BN155 to test, BW149 partly done, EW150, ES151 and BS152 to do). The backlog was closed with 3.6.29 by the owner's decision, and BW095 was reopened on 26/12/2026; what was never verified is in [`NOTE.md`](../../NOTE.md), section "Not verified".

Item IDs: `<type><theme><number>`, e.g. `BW001`; the number is global, in order of first appearance. Type: B = bug; E = enhancement/new feature; V = verification (test or measurement on the device); I = investigation/idea to evaluate. Theme: W = Wi-Fi/driver/power save/radio; N = network/NAT/DHCP/DNS/firewall/rate limit; U = web page/UI; S = system/CLI/Telnet/boot/logs/memory; G = group management (multi-device). IDs are permanent and never reused.

Last ID number used: 155. A new item takes the next number; numbers of closed items are never reused.

Kept current at every release: what is still open, so that whoever works on the firmware next starts from here. Remove an item when a release fixes it. An item that absorbed others names their IDs. Accepted limits are in `NOTE.md`, section "Accepted limits", or in the version notes.

Status: `to do` = work not done; `partly done` = part done, part open; `to test` = change made or check defined, still to be verified on the device or in the page; `observe` = wait for it to happen again or for a log line.

| ID | Title | Group | Priority | Status |
|---|---|---|---|---|
| [BG146](BG146.md) | Extra rows with translated MACs on the upstream node (group clients, repeaters in a chain) | Group | P2 | to test |
| [BW095](BW095.md) | Wi-Fi TX engine wedged at cold boot, sensitive to init timing (production unit, 3.6.31) | Wi-Fi | P1 | to test |
| [IW148](IW148.md) | Driver flag that lets a received frame pass the cipher check | Wi-Fi | P1 | to test |
| [BW149](BW149.md) | Remaining checks on received frames (refused frames, aggregated frames, short reads) | Wi-Fi | P2 | partly done |
| [EW150](EW150.md) | Radio optimizations, one at a time | Wi-Fi | P3 | to do |
| [ES151](ES151.md) | Remaining firmware slimming (after BW095) | System | P3 | to do |
| [BS152](BS152.md) | Restart reason lost on the first start after a change of version | System | P3 | to do |
| [EU153](EU153.md) | New versions found and downloaded from the web page | Web page | P2 | to test |
| [BW154](BW154.md) | Mailbox of the Wi-Fi net task: one slot per waiting task | Wi-Fi | P2 | to test |
| [BN155](BN155.md) | LAN DHCP server started in repeater mode with a leftover setting | Network | P3 | to test |
