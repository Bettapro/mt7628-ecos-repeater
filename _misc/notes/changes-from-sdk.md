# Changes from the SDK

Low-level changes against the MediaTek/Ralink eCos SDK (`icplus/mtk7628_eCos`) that are not described elsewhere.
Everything else is in [`NOTE.md`](../../NOTE.md) and in the [version notes](README.md).

- The firmware builds on a current Ubuntu runner (GitHub Actions, `.github/workflows/`).
- Console: 57600 baud, UART transmit address corrected for MT7628.
- Telnet accepts CR, LF, CR+LF and CR+NUL as Enter.
- In AP and repeater modes the LAN uses DHCP, and retries until a lease arrives.
- Wi-Fi reason codes: a client dropped for weak signal gets 34, one disconnected or blocked from the page gets 2 (the driver sent 3, 8 and 37).
