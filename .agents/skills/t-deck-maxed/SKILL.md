---
name: t-deck-maxed
description: Maintain, build, flash, or verify the t-deck-maxed PlatformIO firmware for the LILYGO T-Deck Max with A7682E, SX1262, and a portrait e-paper display.
---

# T-Deck Maxed

Use the PlatformIO environment `t-deck-max`. Read `platformio.ini` and `include/board_pins.h` for the board settings. The generic DevKitC board name may report 8 MB in PlatformIO. The project's overrides target 16 MB flash and QSPI PSRAM. Use the MAX board definitions when vendor examples disagree.

## Build and flash

- Start with `pio run -e t-deck-max`. The app image is `.pio/build/t-deck-max/firmware.bin`.
- Use `pio device list` to identify the connected board and close the serial monitor before uploading. The native USB serial interface typically enumerates as Espressif `303A:1001`. Connect the battery for modem checks.
- Prefer the normal PlatformIO upload command. If the upload target needs an unavailable tool package, use the installed ESP32 `esptool` with the artifacts from the same build. With the existing partition layout verified, an app-only update writes `firmware.bin` at `0x10000` and preserves NVS. For a fresh install, use the bootloader, partition table, Arduino OTA data, and app at the offsets from the PlatformIO upload configuration.

## Verify on hardware

- The e-paper rotation is `0` for portrait. The TCA8418 scan matrix numbers columns right to left. Keep display, SD, and SX1262 chip selects inactive when the shared SPI bus is idle.
- Check Wi-Fi scan results, LoRa initialization, and `AT` independently. `+CME ERROR: 10` from `AT+CPIN?` means the modem responded and no SIM is inserted. The LoRa diagnostic initializes the radio without sending packets.
- Treat a nonzero DHCP IPv4 address as Wi-Fi success. For saved profiles, complete one manual connection, confirm the save, then restart without entering the password again. Look for `Wi-Fi: trying saved profile.` and the assigned IP. USB serial `i` reports current status. If the serial connection misses the IP, verify the address shown on the e-paper with a targeted ping and describe which evidence was observed.

## Maintain this skill

Record confirmed, reusable board behavior or troubleshooting steps here as the project evolves. Keep build artifacts, device identifiers, private network details, Wi-Fi credentials, and flash dumps out of commits. Use the device keypad for real passwords.
