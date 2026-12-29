# Open items (backlog)

Updated 29/12/2026: **22 open items** (BW095 to test, BW149 partly done, EW150, ES151, BS152, ES158 to BS166 and BW168 to BS174 to do, BW167 to observe). The backlog was closed with 3.6.29 by the owner's decision, and BW095 was reopened on 26/12/2026; BG146, IW148, EU153, BW154 and BN155, with only tests left, were closed on 29/12/2026 by the owner's decision; what was never verified is in [`NOTE.md`](../../NOTE.md), section "Not verified".

Item IDs: `<type><theme><number>`, e.g. `BW001`; the number is global, in order of first appearance. Type: B = bug; E = enhancement/new feature; V = verification (test or measurement on the device); I = investigation/idea to evaluate. Theme: W = Wi-Fi/driver/power save/radio; N = network/NAT/DHCP/DNS/firewall/rate limit; U = web page/UI; S = system/CLI/Telnet/boot/logs/memory; G = group management (multi-device). IDs are permanent and never reused.

Last ID number used: 174. A new item takes the next number; numbers of closed items are never reused.

Kept current at every release: what is still open, so that whoever works on the firmware next starts from here. Remove an item when a release fixes it. An item that absorbed others names their IDs. Accepted limits are in `NOTE.md`, section "Accepted limits", or in the version notes.

Status: `to do` = work not done; `partly done` = part done, part open; `to test` = change made or check defined, still to be verified on the device or in the page; `observe` = wait for it to happen again or for a log line.

| ID | Title | Group | Priority | Status |
|---|---|---|---|---|
| [BW095](BW095.md) | Wi-Fi TX engine wedged at cold boot, sensitive to init timing (production unit, 3.6.31) | Wi-Fi | P1 | to test |
| [BW149](BW149.md) | Remaining checks on received frames (refused frames, aggregated frames, short reads) | Wi-Fi | P2 | partly done |
| [EW150](EW150.md) | Radio optimizations, one at a time | Wi-Fi | P3 | to do |
| [ES151](ES151.md) | Remaining firmware slimming (after BW095) | System | P3 | to do |
| [BS152](BS152.md) | Restart reason lost on the first start after a change of version | System | P3 | to do |
| [ES158](ES158.md) | Image not checked for the board before install | System | P3 | to do |
| [BG159](BG159.md) | Small defects of the group | Group | P3 | to do |
| [BN160](BN160.md) | Ethernet port isolation with 7 NAT networks | Network | P3 | to do |
| [BW161](BW161.md) | Undecrypted fragment in the middle of a frame | Wi-Fi | P3 | to do |
| [EN162](EN162.md) | WireGuard: previous receive key at rekey | Network | P3 | to do |
| [EU163](EU163.md) | Page: unsaved changes, screen readers, README screenshot | Page | P3 | to do |
| [EW164](EW164.md) | MCU commands: wait result and call from the net thread | Wi-Fi | P3 | to do |
| [BS165](BS165.md) | Wi-Fi passwords in the log at the Trace level, readable without an admin password | System | P3 | to do |
| [BS166](BS166.md) | Different answer to a right and a wrong password with automatic logout on | System | P3 | to do |
| [BW167](BW167.md) | Upload through the repeater slows down after hours of running | Wi-Fi | P2 | observe |
| [BW168](BW168.md) | WEP still accepted from a restored backup and from the command line | Wi-Fi | P3 | to do |
| [BW169](BW169.md) | 802.11h frames without length checks | Wi-Fi | P3 | to do |
| [EW170](EW170.md) | 802.1X/RADIUS: open points before turning it on again | Wi-Fi | P3 | to do |
| [EW171](EW171.md) | WPS: security defects to fix before turning it on | Wi-Fi | P3 | to do |
| [IW172](IW172.md) | Clients transmitting in 802.11b often miss the acknowledgement of the unit | Wi-Fi | P3 | to do |
| [EW173](EW173.md) | Group key never renewed | Wi-Fi | P3 | to do |
| [BS174](BS174.md) | "MIC Different" log lines suppressed without a count | System | P3 | to do |
