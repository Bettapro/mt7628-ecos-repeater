## Assessment: newer drivers and hardware modifications

**Wi-Fi driver/firmware.** The original firmware and this one use the same MediaTek "Jedi" driver for MT7628 and the same radio chip firmware (`_e2_mp`, 20150625). Newer versions exist only inside MediaTek's Linux SDKs or in OpenWrt (`mt76` driver), not for eCos: porting them would mean rewriting the driver's adaptation layer, with high risk and uncertain gain (bug fixes, not performance). OpenWrt is not an alternative: the MT7628KN has 8 MB of RAM integrated in the chip, and OpenWrt has for years required at least 32 MB of RAM and 4-8 MB of flash. Conclusion: not worth it.

**RAM.** In the MT7628KN the RAM is inside the SoC package: it cannot be expanded.

**Flash.** The GD25Q16C (2 MB) could be replaced with a 4-16 MB one (same SOIC-8 package) using hot air or a soldering iron: it would only give more room to the firmware, which currently takes 760 KB out of 1.7 MB. Not worth it.

**Antennas.** This is the only hardware modification with a concrete benefit, but only if more range is needed: the repeater uses antennas printed on the board; the board has pads for the antenna feed. Soldering two IPEX/U.FL pigtails to RP-SMA connectors with 2-5 dBi external antennas typically gains 3-6 dB (in practice more range and speed at the edges). Risks: the printed antenna trace must be cut or isolated so it does not load the line, 50 ohm impedance, drilling the case, radiated power limits. Today the link to the main router is at -36 dBm ("excellent"): not needed.

### Fixed IP test on v18 (18/11/2026)

- Set from the "Device address" page: a fixed IP on the main network for production unit A (gateway: the main router). In the log: `CFG_commit: 6 update!` and `CFG_save` (IP, mask, gateway, DNS, fixed DNS, `SYS_LAN_STATIC`), reboot requested, then `eth0: Get IP by manual`, `LAN: default route via <gateway-ip>`, `LAN: rescue address 192.168.11.1 added`.
- Check: ping 0% lost and web page on `<device-ip>`; 192.168.11.1 still reachable over the cable. No exceptions in the log.

