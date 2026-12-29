# V1.0 source preview — build notes

Original firmware source and partition configuration are unchanged from the tested V1.0 public BIN. On 29 December 2026 the project owner confirmed the binary working after OTA on their device. First install from stock and other hardware revisions remain unverified.

This source preview intentionally excludes third-party libraries, fonts, compiled firmware, stock firmware, and private device data. To recreate the original build, use PlatformIO with espressif32 6.10.0, Arduino-ESP32 2.0.17 (framework package 3.20017.241212+sha.dcc1105b), and the following exact dependency versions. Obtain these directly from their projects, respecting their licenses, placing each library in the project's `lib/` directory:

| Library | Version | Upstream |
|---|---|---|
| Adafruit GFX | 1.13.0 | https://github.com/adafruit/Adafruit-GFX-Library |
| Adafruit BusIO | 1.17.4 | https://github.com/adafruit/Adafruit_BusIO |
| Adafruit GC9A01A | 1.2.0 | https://github.com/adafruit/Adafruit_GC9A01A |
| ArduinoJson | 6.21.5 | https://github.com/bblanchon/ArduinoJson |
| AnimatedGIF | 2.2.3 | https://github.com/bitbank2/AnimatedGIF |

Framework source: https://github.com/espressif/arduino-esp32/tree/2.0.17
ESP-IDF upstream: https://github.com/espressif/esp-idf
GNU FreeFont: https://www.gnu.org/software/freefont/

Build only from this directory: `python -m platformio run`. Never use the upload target: it can overwrite factory partitions.

The previous vendored project built successfully and its native tests passed. This separately downloaded dependency layout has not been rebuilt in the current environment; binary reproducibility is not claimed. A released binary must be accompanied by applicable third-party notices and corresponding source/relinking materials. The binary remains pending that check.
