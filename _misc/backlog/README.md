# Open items (backlog)

Updated 31/12/2026: **1 open item** (BW175 to test). The earlier ones were closed by development or by the owner's decision; what is still useful of them is in [`NOTE.md`](../../NOTE.md).

Item IDs: `<type><theme><number>`, e.g. `BW001`; the number is global, in order of first appearance. Type: B = bug; E = enhancement/new feature; V = verification (test or measurement on the device); I = investigation/idea to evaluate. Theme: W = Wi-Fi/driver/power save/radio; N = network/NAT/DHCP/DNS/firewall/rate limit; U = web page/UI; S = system/CLI/Telnet/boot/logs/memory; G = group management (multi-device). IDs are permanent and never reused.

Last ID number used: 175. A new item takes the next number; numbers of closed items are never reused.

Kept current at every release: what is still open, so that whoever works on the firmware next starts from here. Remove an item when a release fixes it. An item that absorbed others names their IDs. Accepted limits are in `NOTE.md`, section "Accepted limits", or in the version notes.

Status: `to do` = work not done; `partly done` = part done, part open; `to test` = change made or check defined, still to be verified on the device or in the page; `observe` = wait for it to happen again or for a log line.

| ID | Title | Group | Priority | Status |
|---|---|---|---|---|
| [BW175](BW175.md) | Repeater deaf to the group frames of the main router (old group key) | Wi-Fi | P1 | to test |
