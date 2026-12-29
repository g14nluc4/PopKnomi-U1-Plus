# PopKnomi U1 Plus — V1.0

![PopKnomi U1 Plus V1.0](cover.png)

**Independent animated firmware for BIQU PopKnomi and Snapmaker U1**  
Designed for Moonraker and the paxx12 extended firmware.

[Releases](https://github.com/g14nluc4/PopKnomi-U1-Plus/releases) · [Installation (EN)](INSTALLATION_EN.md) · [Installazione (IT)](INSTALLAZIONE_IT.md) · [Report an issue](https://github.com/g14nluc4/PopKnomi-U1-Plus/issues)

## About

Personally, the original PopKnomi animations were not quite my style. I preferred the look of the Panda KNOMI, so I developed custom animated icons inspired by that aesthetic. The firmware does not bundle the original BIQU GIFs or firmware.

## Animated printer states

![Animated demo — simulated data](demo.gif)

- Live percentage in a magnifying glass with a yellow progress ring.
- Animated standby, homing, bed heating, nozzle heating, leveling, tool change, pause, print completion and error states.
- Additional advanced-state previews. Some automatic mappings need further field testing; filament cutting is preview-only.

![Animated state gallery](gallery.png)

## Live printing information and customization

![Progress, layer counter, estimated time and theme colors](print-views.png)

- Progress based on Moonraker `virtual_sdcard.progress`, with fallback when unavailable.
- Current/total layers when available and estimated remaining time.
- Web dashboard for four toolhead temperatures and the heated bed.
- Adjustable colors, brightness, rotation, animation speed and standby settings.
- Wi-Fi configuration and OTA updates after compatible installation.
- Read-only monitoring; does not send movement or print commands or change printer firmware.

## Compatibility and installation

Developed on a BIQU PopKnomi with an ESP32-D0WD-V3 rev. 3.1, 16 MiB flash, 240 × 240 display, connected to a Snapmaker U1 running paxx12 extended firmware. Other hardware revisions and firmware versions are not guaranteed.

**Experimental V1.0 preview:** this public-label build is based on the confirmed development V1.1. The renamed public V1.0 BIN was confirmed working after OTA by the project owner on 29 December 2026 on their device. First installation from stock is not independently hardware validated.

The installation guides are available in [English](INSTALLATION_EN.md) and [Italian](INSTALLAZIONE_IT.md). Read them before flashing. A verified full backup of your own original 16 MiB flash is mandatory before initial installation. Keep your backup private. The stock install requires USB and compatibility checks; do not use the OTA feature of the stock BIQU firmware to install this project.

The original project source is now available in [source/](source/). The binary release is pending completion of third-party distribution checks. Read [build instructions](source/BUILD.md) and [third-party notices](THIRD_PARTY_NOTICES.txt).

## Italiano

Firmware alternativo sviluppato per BIQU PopKnomi e Snapmaker U1 con firmware esteso paxx12. Le animazioni originali del PopKnomi non incontravano pienamente il mio gusto personale: ho quindi realizzato un tema animato ispirato allo stile Panda KNOMI.

Consulta la [guida italiana](INSTALLAZIONE_IT.md) per compatibilità, installazione, backup e ripristino. Le immagini mostrano anteprime del renderer con valori simulati. Alcuni stati avanzati sono ancora in fase di verifica.

## License and credits

Original project code and documentation: [MIT License](LICENSE), copyright 2026 g14nluc4. Third-party components retain their own licenses; see [third-party notices](THIRD_PARTY_NOTICES.txt). This project is not affiliated with BIQU, Snapmaker or paxx12.

Feedback and real-world compatibility reports are welcome.
