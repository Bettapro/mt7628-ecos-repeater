# Installing the firmware on another WR01 repeater

Guide for moving an **LV-WR01M** repeater from its original firmware to the mt7628-ecos-repeater firmware with the changes in this folder.
It applies only to identical boards: check this in step 2 before writing anything.

Total time: about 45 minutes, 15 of them for the backup.

## What you need

- A **3.3 V** USB-serial adapter (not 5 V) and four wires or a 4-pin header.
- An Ethernet cable between the PC and the repeater's port (a USB-Ethernet adapter is fine).
- A Windows PC with Python 3 and `pyserial` (`python -m pip install --user pyserial`).
- The repository folder (`_misc/tools/` below), whose `_misc/release/` holds the images (ignored by git), and a backup folder of your choice outside the repository, in particular:

| File | Purpose |
|---|---|
| `_misc/release/eCos_LV-WR01M_<version>.img` | firmware to install: the latest published version (see below) |
| `_misc/release/stock_zxrouter_2.1.2.121.img` | original firmware, to go back |
| `_misc/release/SHA256SUMS.txt` | hashes of the images |
| `_misc/tools/dump.py` | flash backup over the serial port |
| `_misc/tools/verify_backup.py` | backup check |
| `_misc/tools/tftpd.py` | read-only TFTP server |
| `_misc/tools/ramtest2.py` | starts the firmware from RAM through U-Boot |
| `_misc/tools/sercmd.py` | sends a command over the serial port |

`<version>` stands for the latest published version, for example `3.6.26`: replace it in every command below. The published versions are listed in [_misc/notes/](_misc/notes/README.md). Before choosing one, read "Before installing" and "Verification" in its notes: they say what was tried on a device and what was not.

If `_misc/release/` is not on your PC, download `eCos_LV-WR01M_<version>.img` and `SHA256SUMS.txt` from the GitHub release `v<version>` of this repository and put them in that folder. Do not take the `HX7628_L2` image: it is for another board. The GitHub image is a separate build, so its hash differs from the local one: check each image against the `SHA256SUMS.txt` that comes with it. The original firmware is not in the GitHub releases.

The scripts use port **COM5**. If your adapter has another number, change `"COM5"` at the top of each script.

## 1. Connect the serial port

1. Open the repeater. The serial port is on the **four pads in a row under the flash chip** (GD25Q16, 8 pins, near the Ethernet port).
2. Identify the pins with a multimeter, device powered off:
   - **GND**: continuity with the metal shield of the Ethernet port;
   - **VCC**: 3.3 V with the device powered on. **Do not connect it** to the adapter;
   - repeater **TX**: the voltage fluctuates during boot;
   - repeater **RX**: the remaining pin.
3. Connect GND to GND, repeater TX to adapter RX, and repeater RX to adapter TX.
4. Open a terminal at **57600 baud, 8N1** and power on the repeater. You should see the U-Boot log and then the `CMD>` prompt. Close the terminal before using the scripts.

## 2. Check that the device is identical

All these lines must appear in the boot log:

```
U-Boot 1.1.3 (Aug  7 2016 - 16:01:36)
flash manufacture id: c8, device id 40 15
DRAM component: 64 Mbits DDR, width 16
## Booting image at bc050000 ...
   Image Name:   zxrouter
```

The original firmware and the images of this project up to 3.6.47 show `Image Name: zxrouter`; later images add the board (`zxrouter-LV-WR01M`).

The board must carry the silkscreen `LV-WR01M-V1.1`, the SoC `MT7628KN` and the flash `GD 25Q16CSIG`.
If even one thing differs, **stop**: the firmware might not start or the reset button might not work.

## 3. Make a full flash backup

With the repeater running the original firmware (`CMD>` prompt), run these commands from the repository root (the backup goes in a folder of your choice outside the repository, written `<backup dir>` below). Each device needs its own backup, because it holds its own MAC addresses and Wi-Fi calibration.

```bash
mkdir -p <backup dir>/DEVICE2
```

```bash
python _misc/tools/dump.py <backup dir>/DEVICE2/flash_full.bin
```

The dump reads read-only with the shell's `spi rd` command and writes after every block. If it stops, run the same command again and it resumes where it left off. Then check it:

```bash
python _misc/tools/verify_backup.py <backup dir>/DEVICE2/flash_full.bin
```

It must end with `BACKUP VALID`. Keep the file together with `flash_full.bin.verified`, written by the dump next to it (without it the calibration cannot be verified), and note the MAC address the script prints.

On a unit that already runs this firmware, the Wi-Fi calibration alone can be copied without opening it: enable Telnet, start `python _misc/tools/devproxy.py <device-ip>` and, in another terminal, run `python _misc/tools/dump.py <backup dir>/DEVICE2/calibration.bin 40000 50000 --proxy 8765` (about 2 minutes; the output overwrites the older lines of the console log).

Check it with `python _misc/tools/verify_backup.py <backup dir>/DEVICE2/calibration.bin`: it must end with `CALIBRATION BACKUP VALID`. Keep the `.verified` file with it.

## 4. Prepare the PC network

1. On the Ethernet adapter connected to the repeater, set the fixed IP **192.168.11.100**, netmask **255.255.255.0**, no gateway.
2. Start the TFTP server on the folder that holds the image (`_misc/release` for a published image, `_misc/build` for a new build):

```bash
python _misc/tools/tftpd.py _misc/release 0.0.0.0
```

Leave the server running. The first time, Windows may ask whether to allow Python on the network: allow it.

## 5. Try the firmware from RAM (flash untouched)

In a second terminal:

```bash
python _misc/tools/ramtest2.py _misc/release/eCos_LV-WR01M_<version>.img 192.168.11.100 192.168.11.20 _misc/build/ramtest.log 200
```

When the script prints `Power cycle the repeater...`, unplug the power and plug it back in.
The script enters the U-Boot CLI by itself, loads the image at `0x804FFFC0` and starts it with `go 0x80500000`.

Do not use menu option 1 or `bootm` to start from RAM: the firmware hangs without any message (why: [NOTE.md](NOTE.md#booting-from-ram-via-u-boot-without-touching-the-flash)).

Expected result in `_misc/build/ramtest.log`:

```
## Starting application at 0x80500000 ...
ZzOK
flash: GD25Q16C
reset key init====icplus
```

The firmware finds no DHCP server and answers at the rescue address **192.168.11.1** (at once by default; the first versions waited about 2 minutes).
Open http://192.168.11.1 and check that the page works. If it asks for credentials, they are those of the original web page; usually `admin` / `admin`.

Note: on first start the new firmware rewrites the configuration sector (0x30000). This is normal, and the original is in the backup.

## 6. Checks before writing

Over the serial port, with the new firmware running from RAM:

```bash
python _misc/tools/sercmd.py "ramboot install-check 192.168.11.100 eCos_LV-WR01M_<version>.img" 30
```

It must answer `image validated` and `boot/config/calibration preserved`.

```bash
python _misc/tools/sercmd.py "ramboot flash-info" 3
```

Compare the `boot-env` and `calibration` CRCs with the backup. With Python:

```bash
python -c "import zlib;d=open('<backup dir>/DEVICE2/flash_full.bin','rb').read();print('boot-env %08x' % zlib.crc32(d[:0x30000]), 'calibration %08x' % zlib.crc32(d[0x40000:0x50000]))"
```

They must match. If they do not, **stop**.

## 7. Install to flash

```bash
python _misc/tools/sercmd.py "ramboot install 192.168.11.100 eCos_LV-WR01M_<version>.img CONFIRM-FLASH" 240
```

It writes only the firmware partition (from 0x50000 to about 0x110000) and reads it back. **Do not cut the power** while writing, which takes a few minutes and shows a row of dots. Then check:

```bash
python _misc/tools/sercmd.py "ramboot status" 3
```

It must say `state=installed` and `error=none`.
The intermediate versions (v5–v17) in `_misc/release/` are kept only as history: v6–v11 contain the `sched` thread stack defect (crash under load) and **must not be installed**.
The device does not restart by itself: press the reset button for about 1 second (or use "Restart" on the web page).
On restart U-Boot must show `Verifying Checksum ... OK` followed by `ZzOK`.

Instead of step 7 you can use the web page, section **Firmware update** (Check → Install). It requires an admin password to be set.
From 3.6.36 the same section can also look for a new version on GitHub and download it (your browser needs Internet access): then use **Test in RAM** and, if all is well, **Install**.

## 8. After installing

- Set a new admin password (Administration section).
- On the Status tab check the "Connection to the main router" box: if the signal is "weak" or worse, move the repeater closer.
- Choose the **Wi-Fi region**, for example Italy, and the **Time zone**, for example Rome with automatic summer time.
- Configure the network to repeat in the "Uplink and Wi-Fi networks" card (Uplink section).
- Factory defaults (button held for 5 seconds or more, then released): open network "Extender-<MAC>", no admin password, Telnet off, IP 192.168.11.1.

## Going back to the original firmware

With the new firmware running (from flash or from RAM):

```bash
python _misc/tools/sercmd.py "ramboot install 192.168.11.100 stock_zxrouter_2.1.2.121.img CONFIRM-FLASH" 300
```

To get the original settings back as well, the configuration sector (0x30000–0x40000) must be rewritten from the device's backup. The firmware does not do this by itself: you need an SPI programmer, or you redo the configuration by hand in the original interface.

If the new firmware in flash does not start, U-Boot is still intact: repeat step 5 and then use the command above.
Last resort: an SPI programmer (CH341A with a SOIC8 clip) and the `flash_full.bin` file **of the same device**.

## Restoring the Wi-Fi calibration

Only if the calibration in flash is damaged, and only with the authorization of the device's owner: this writes the sector 0x40000-0x50000. The copy (`calibration.bin`, 65536 bytes, step 3) is valid **only for the unit it was read from**. The unit must run this firmware.

1. On the PC, serve the folder that holds the copy (network as in step 4):

```bash
python _misc/tools/tftpd.py <backup dir>/DEVICE2 0.0.0.0
```

2. Check the file; nothing is written:

```bash
python _misc/tools/sercmd.py "ramboot cal-check 192.168.11.100 calibration.bin" 30
```

3. Restore it:

```bash
python _misc/tools/sercmd.py "ramboot cal-restore 192.168.11.100 calibration.bin CONFIRM-CALIBRATION" 60
```

If the MAC addresses in flash are damaged or differ from the file, both commands ask for the Wi-Fi MAC of the unit as a last argument (`aa:bb:cc:dd:ee:ff`): take it from the device label or your notes, not from the file.

4. **Do not power off** until the console says `calibration in flash verified`, then restart the device. If it says `the calibration in flash is unchanged`, the write failed but the sector is as before. If it says `CALIBRATION INCOMPLETE`, do not restart or power off: run `cal-restore` again. If it says that the firmware install is incomplete, install the firmware before restarting.

## References

- Technical details, flash layout and procedures: [NOTE.md](NOTE.md). Open items: [_misc/backlog/](_misc/backlog/README.md). Work log of every version: [_misc/notes/](_misc/notes/README.md).
- Historical patches 0001-0044: local archive outside the repository; the firmware is built with `_misc/tools/build.sh` (see NOTE.md).
