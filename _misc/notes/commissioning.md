## Commissioning as a repeater (17/11/2026)

- With the wrong uplink password the log shows a regular cycle: `APCLI LINK UP` (WPA2PSK/AES), `LINK DOWN` after about 10 s and a new attempt after 2 s. No DHCP lease: the device stays on 192.168.11.1.
- Password re-entered: DHCP lease from the WIFI-N network, IP **10.147.253.176** (24 h lease); no `LINK DOWN` in the following minutes, ping from the PC 0% lost, web UI reachable.
- Reset button also verified with v4 installed (reboot on a short press).

