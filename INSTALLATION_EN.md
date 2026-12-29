# PopKnomi U1 Plus V1.0 (public release) — installation and recovery

> Source preview: the binary release is not yet available. The installation instructions below refer to the future complete release archive; do not flash files from this source preview.


**Unofficial experimental firmware for the display only.** Public V1.0 is a rebuild of the confirmed development V1.1, with display version labels changed only. The project owner confirmed the public V1.0 binary working after OTA on their device on 29 December 2026. A fresh install has not been tested on another unit; this is not a universal installer. Do not apply it to a Panda Knomi or another model. The printer itself is not modified.

## A. Already running confirmed U1 Plus development firmware (V1.0 or V1.1)

Wait until the printer is idle. Open the display's web interface, select `firmware/PopKnomi_U1_Plus_V1_0_PUBLIC.bin`, paste the associated SHA-256 from `firmware/SHA256.txt`, verify/upload and activate. Keep power connected. Confirm only after the new version and live data work. Do not upload the partition BIN through the web updater.

## B. First installation from stock BIQU (experienced users only)

Known hardware: BIQU PopKnomi with ESP32-D0WD-V3 rev. 3.1, 16 MiB flash, circular 240×240 GC9A01A display; stock project `pop_knomi`, app0 version `V1.0.5-31-g367d9d5`. USB data cable and manual BOOT/download mode are required. No other hardware/stock layout has been validated. Avoid multiple power sources, keep power stable. Open PowerShell in this extracted folder. Install esptool (`python -m pip install esptool==5.7.0`). Set your actual serial port; COM3 below is only an example. Hold BOOT during reset/connection to enter download mode, not a factory reset.

### 1. Read-only checks and backups

```powershell
$port = 'COM3'
python -m esptool --chip esp32 --port $port --before no-reset --after no-reset-stub flash-id
python -m espefuse --chip esp32 --port $port summary FLASH_CRYPT_CNT ABS_DONE_0 ABS_DONE_1
```

Require 16 MB flash, correct chip, flash encryption disabled (even parity of FLASH_CRYPT_CNT; tested unit had zero) and secure boot disabled (both False). **STOP on mismatch. Never burn eFuses or use --force.** Re-enter BOOT manually if needed between commands.

```powershell
python -m esptool --chip esp32 --port $port --before no-reset --after no-reset-stub --baud 460800 read-flash 0x0 0x1000000 PopKnomi_Original_Full_Backup.bin
python -m esptool --chip esp32 --port $port --before no-reset --after no-reset-stub --baud 460800 read-flash 0x0 0x1000000 PopKnomi_Original_Verification.bin
Get-FileHash .\PopKnomi_Original_Full_Backup.bin -Algorithm SHA256
Get-FileHash .\PopKnomi_Original_Verification.bin -Algorithm SHA256
```

Both dumps must be exactly 16,777,216 bytes and byte-identical. Keep them securely in private storage; they can contain credentials and device data. Do not publish them. If serial communication is unstable use 115200 baud. STOP on any error or mismatch.

### 2. Offline preflight (no device writes)

```powershell
python .\tools\prepare_stock_install.py .\PopKnomi_Original_Full_Backup.bin .\PopKnomi_Original_Verification.bin
```

This new helper checks the known stock map, version, blank app1 and stock OTA record; it generates private original partition/OTA copies and the app1 NEW selector with CRC. It was tested on a synthetic fixture, not a complete physical flash from another unit. It checks files only; check hardware and eFuses separately. If it says STOP, do not bypass it. Keep the `local_private` folder private.

### 3. Manual writes, only after ALL checks pass

Verify the BIN hashes in `firmware/SHA256.txt` using `Get-FileHash`. Do not continue after a write error. Keep the device in BOOT if recovery is needed. The known layout keeps original app0, bootloader, NVS and resources; the following changes app1, the partition table and OTA selection.

```powershell
python -m esptool --chip esp32 --port $port --before no-reset --after no-reset-stub --baud 115200 write-flash 0x490000 .\firmware\PopKnomi_U1_Plus_V1_0_PUBLIC.bin
python -m esptool --chip esp32 --port $port --before no-reset --after no-reset-stub write-flash 0x8000 .\firmware\PopKnomi_U1_Plus_V1_0_PUBLIC_Partitions.bin
python -m esptool --chip esp32 --port $port --before no-reset write-flash 0xF000 .\local_private\Boot_App1_NEW.bin
```

Require “Hash of data verified” for each write. Release BOOT and reboot normally. Automatic rollback, if any, depends on original bootloader options and is not guaranteed. If boot fails, recover from your own full backup. **Do not use erase-flash, replace the bootloader, write app0, or run the PlatformIO upload target.**

### 4. Wi-Fi setup

After the color test, join `PopKnomi-XXXXXX` (last 3 bytes of your own device's MAC, no separators). Initial password `Knomi-XXXXXX`; user `admin` for the HTTP login. Open `http://192.168.4.1/`. Enter your own 2.4 GHz network, U1 IP, Moonraker port (usually 7125) and API key only if required. Set a strong personal administrator password (at least 12 characters) immediately; reconnect to the AP and web using the new password. The default password is publicly derivable from the SSID and HTTP Basic is not encrypted. Use a trusted LAN only; never expose to the internet. OTA requires a personal admin password.

Then use the reported LAN IP or `http://popknomi.local/` if mDNS works. Verify HTTP 200 and live data. Choose U1 Plus theme and `Arancione vivo` for the demo color. Test previews, orientation, progress, ring, and layers/estimated time during printing. Confirm only when stable. Moonraker must be reachable over LAN; developed against paxx12 extended U1 firmware, not all other firmware versions.

## C. Return to original stock firmware

Enter BOOT, verify your **own original complete 16 MiB backup** and its SHA-256. Do not use another owner's dump. Full restore rewrites your original flash, including partition table, bootloader and apps, and removes subsequent settings. No eFuses are restored or modified.

```powershell
python -m esptool --chip esp32 --port $port --before no-reset --baud 115200 write-flash 0x0 .\PopKnomi_Original_Full_Backup.bin
```

Wait for verified hash and reboot normally. If interrupted, recover in BOOT after resolving the error. Never use an unrelated stock image.

## D. Source build only

`source/` includes the PlatformIO project and pinned vendored libraries. `python -m pip install platformio`; change to `source/`, run `python -m platformio run`. Do not use upload. See BUILD.txt and LEGGIMI.txt. Media are exact-renderer demonstrations using simulated data, not photos or actual printer recordings. No BIQU firmware/animations are bundled.

References: [esptool advanced options](https://docs.espressif.com/projects/esptool/en/latest/esp32/esptool/advanced-options.html), [ESP-IDF OTA boot selection](https://github.com/espressif/esp-idf/blob/master/components/bootloader_support/src/bootloader_utility.c), [Snapmaker U1 action codes](https://github.com/Snapmaker/u1-klipper/blob/main/klippy/extras/machine_state_manager.py).
