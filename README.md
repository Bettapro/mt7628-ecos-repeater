# mt7628-ecos-repeater

Alternative firmware for small MT7628KN Wi-Fi plug repeaters with 8 MB of RAM and 2 MB of flash, based on eCos.
It is for people who own one of the [supported boards](#supported-boards) and can use a serial adapter.
It replaces the vendor firmware with a light web page, several Wi-Fi networks, diagnostics, a VPN client and firmware updates that can be tried in RAM first.

> **Warning.** No warranty. Flashing can leave the device unusable.
> Make a full flash backup first and try the image in RAM before installing it.

![Status page](_misc/images/status.png)

## Features

**Wi-Fi repeater and uplink**
- Internet from the Ethernet cable or from a Wi-Fi network (repeater).
- One MAC address or one per client towards the main router; optional pinning to one access point.
- Network scan, signal quality with history, uplink watchdog.
- Channel, channel width, transmit power, radio standard, region and channel occupancy.

**Networks and clients**
- Up to 7 Wi-Fi networks, each bridged to the main network or with its own address range (NAT).
- Per network: hidden, client isolation, on/off; for extra networks also schedule, VLAN and reach.
- Known devices: names, fixed addresses, allow or block.
- Minimum signal and speed limit per client.
- Port forwarding, static routes, traffic rules between networks.
- Wi-Fi QR code.

**Group of repeaters**
- One repeater shares its settings with the others.
- State of every node on one page, with identify, sync and restart.

**Stability and diagnostics**
- Hardware and software watchdogs, scheduled restart, backup copy of the settings.
- CPU, memory, network buffers, traffic counters and one hour of traffic history.
- Recent events, log download, remote syslog, ping and traceroute.

**Security**
- Admin password, limit on repeated login attempts, protection against cross-site requests.
- Telnet is off until a password and WPA2 are set, and can be turned off.
- Read-only access tokens for other programs (for example Home Assistant).

**VPN**
- WireGuard client (one server), also carried over HTTPS for networks that block UDP. The page is reachable through the tunnel.

**Updates and maintenance**
- Firmware check, "Test in RAM" and install from the page or over HTTP.
- Settings backup and restore, startup script, configurable LEDs and buttons.

**Web page**
- Served by the device, works on desktop and phone, needs no Internet connection.
- HTTP API described by the device itself at `/llms.txt`.

## Screenshots

| Network | Group |
|---|---|
| ![Network tab](_misc/images/network.png) | ![Group tab](_misc/images/group.png) |
| **Maintenance** | **VPN** |
| ![Maintenance tab](_misc/images/maintenance.png) | ![VPN tab](_misc/images/vpn.png) |
| **System** | **Phone** |
| ![System tab](_misc/images/system.png) | <img src="_misc/images/phone.png" alt="Page on a phone" width="260"> |

Screenshots use made-up data.

## Supported boards

| Board | SoC, RAM, flash | Reset button | Status |
|---|---|---|---|
| LV-WR01M-V1.1 (silkscreen on the board) | MT7628KN, 8 MB, 2 MB | GPIO38 | Developed and tested on this board |
| HX7628_L2 (board of the original project) | MT7628KN, 8 MB, 2 MB | GPIO45 | Builds; not tested on the board with these versions |

A short press of the reset button restarts the device; holding it for 5 seconds or more, then releasing it, restores the factory defaults.

**Which board do I have?** The LV-WR01M checks (board marking, chips, U-Boot boot log) are in step 2 of [HOW_TO_INSTALL.md](HOW_TO_INSTALL.md#2-check-that-the-device-is-identical). If anything differs, do not install.

**Another MT7628KN board with 8 MB of RAM and 2 MB of flash** may need changes and is not promised to work. At least:
- the reset button GPIO in [`board_profile.h`](ra305x_ap_adv/ra305x_router/include/board_profile.h) (`BOARD_LV_WR01M`: 1 = LV-WR01M, 0 = HX7628_L2);
- a flash chip that the SPI driver recognises;
- LED and button pins (these can be set from the page).

If you tried a board, please open an issue with: board marking, SoC, flash chip, U-Boot version and boot log, reset button GPIO, and what worked. Remove MAC addresses and network names from logs.

## Getting started

1. Download the image for your board and `SHA256SUMS.txt` from the [releases](https://github.com/Bettapro/mt7628-ecos-repeater/releases).
2. Follow [HOW_TO_INSTALL.md](HOW_TO_INSTALL.md): hash check, board check, flash backup, test in RAM, install, way back.
3. First access after a factory reset: join the open network `Extender-<MAC>` and open `http://192.168.11.1/`. There is no password: **set the admin and Wi-Fi passwords at once.**

## Limits

- 2.4 GHz only. 8 MB of RAM limits what fits and how many buffers are free under load.
- Uplink and networks: open or WPA2 (the uplink also accepts WPA/WPA2 mixed). WPA3 and enterprise authentication are not supported.
- Known open problems include a Wi-Fi transmit stall seen at some cold starts, and extra client entries with chained repeaters. See the [backlog](_misc/backlog/README.md).
- Several functions were never tried on a device or for long periods. See ["Not verified"](NOTE.md#not-verified) and the notes of each version.

## Building

Releases and pushes are built by GitHub Actions for both boards (see [`.github/workflows/`](.github/workflows)).
When a release is published, `publish-update.yml` copies its images to the branch `firmware`, where the **Look for a new version** button of the web page finds them.
For a local Docker build, see [NOTE.md](NOTE.md#build-_misctoolsbuildsh).

## Documentation

| Document | Contents |
|---|---|
| [HOW_TO_INSTALL.md](HOW_TO_INSTALL.md) | Installation and going back to the original firmware |
| [NOTE.md](NOTE.md) | Hardware, flash layout, build, test in RAM, lessons learned, not verified |
| [Version notes](_misc/notes/README.md) | History of every version |
| [Backlog](_misc/backlog/README.md) | Open items |
| [Changes from the SDK](_misc/notes/changes-from-sdk.md) | Low-level changes made by the original project and early versions |

## Origin and credits

- Based on [eloirotava/mt7628-ecos-repeater](https://github.com/eloirotava/mt7628-ecos-repeater) (archived), at commit `3e0ff01`.
- That project is based on the MediaTek/Ralink eCos SDK published as `icplus/mtk7628_eCos`.

There is no licence file in this repository; see the notices in the source files.
