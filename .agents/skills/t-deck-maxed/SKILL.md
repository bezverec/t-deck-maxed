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
- The microSD slot uses GPIO48 for CS on the shared SPI bus. Mount it after the CS lines are idle and before initializing e-paper or LoRa. Keep SD operations outside the display BUSY callback. USB serial `y` reports card status. With a FAT32 card, verify that a clip saves under `/recordings`, survives a restart, and plays from **Card recordings**. Without a card, verify that Audio can still record and play from RAM.
- The vendor maps TCA8418 keypad INT to GPIO15. For the planned lock screen, use the interrupt to wake the processor and check the keypad FIFO for a W press before unlocking. Verify this on hardware with the keypad powered during sleep.
- Check Wi-Fi scan results, LoRa initialization, and `AT` independently. `+CME ERROR: 10` from `AT+CPIN?` means the modem responded and no SIM is inserted. The LoRa diagnostic initializes the radio without sending packets.
- The MIA-M10Q is powered through XL9555 P02 and uses ESP32 UART2 with RX on GPIO2 and TX on GPIO16. Start at 38400 baud and try 9600 if no valid GGA reports arrive. Check with serial `n` and distinguish valid reports with no fix from a silent receiver. GGA gives the satellite count used in the solution. Verify a live fix under open sky and keep exact coordinates out of logs and commits.
- Treat a nonzero DHCP IPv4 address as Wi-Fi success. For saved profiles, complete one manual connection, confirm the save, then restart without entering the password again. Look for `Wi-Fi: trying saved profile.` and the assigned IP. USB serial `i` reports current status. If the serial connection misses the IP, verify the address shown on the e-paper with a targeted ping and describe which evidence was observed.
- USB serial `t` reports the local time, time mode, and last sync source. Check SNTP after DHCP; a Wi-Fi address alone does not confirm that an NTP reply arrived. Settings can store one primary and three optional backups. Watch `NTP | trying server N` to confirm failover and keep private server names out of commits. GPS time comes from valid, checksum-checked RMC reports. Verify GPS time outdoors or exercise the RMC parser with synthetic reports. Apply the saved time mode only when formatting local time and keep source timestamps in UTC.

- Read battery percentage from the BQ27220 fuel gauge. Read charge phase and input power from charger register `0x0B` on the SY6970 (`0x6A`) or the older BQ25896 (`0x6B`). These diagnostics only read registers. The charger can report completion independently of the gauge percentage. Send `b` over USB serial or watch `Status bar` lines as the header changes. The header occupies the first 40 display rows and can refresh independently of the rest of the screen.

- The display front light is on GPIO41 and the keyboard backlight is on GPIO42. Verify both PWM duties with USB serial `p` after the next PWM cycle has latched a change. Settings save on exit. The DRV2605 uses XL9555 P05 for hardware enable and library 1 for the ERM motor. A short test checks the GO bit and waits for playback to end before returning the driver to standby.
- The ES8311 uses I2C address `0x18` and I2S0. Name its data pins from the ESP32 perspective: GPIO40 transmits to the codec, GPIO17 receives from it. MCLK/BCLK/WS use GPIO38/39/18. Select ES8311 with XL9555 P12 LOW and drive the speaker amplifier with P06 HIGH only during playback. Feed I2S while the e-paper is busy to avoid losing audio samples.
- Sheet 8 of the T-Deck Pro Max V0.1 schematic shows jack U23 on the shared codec/modem output. Its switched contacts feed the speaker amplifier, with no plug-detect GPIO shown. In Headphones mode keep P06 LOW while the codec DAC plays. Verify jack output acoustically on hardware.
- Open Audio with USB serial `u` from Home and run the test tone with `e`. Use `x` to check the codec, volume, and clip length. Ask the operator to start audio capture on the device and play it back. The serial monitor reports sample counts and PCM span, which verify data transfer. A spoken clip was captured and successfully played back on the tested MAX.
- The bezel buttons share the touchscreen controller at `0x1A`. On the CST3530, a GPIO12 interrupt signals a report with bezel keys followed by screen contacts. Validate and acknowledge the frame, then treat a new contact as one press. Give bezel events priority when both types are present. The three key IDs have been verified on hardware. Watch for `Touch button N pressed.` and `UI | <screen> via touch` on USB serial.
- At boot, verify the version banner, Home, and a DHCP address from the saved profile. From Home, test the tiles by touch and with W/S and Enter. Test the house icon and the physical H key to return. USB can exercise the same navigation handlers with `w`, `s`, Enter (newline), and `h`. USB navigation logs are distinct from the physical input logs.
- The boot banner and splash version both come from `FirmwareVersion` in `src/main.cpp`. Keep touch hit targets aligned with the portrait layout. Use the on-screen or physical keyboard for password entry.

## Maintain this skill

Record confirmed, reusable board behavior or troubleshooting steps here as the project evolves. Keep build artifacts, device identifiers, private network details, Wi-Fi credentials, and flash dumps out of commits. Use the device keypad for real passwords.
