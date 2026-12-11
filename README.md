# T-Deck MAXed

Experimental firmware for the **LILYGO T-Deck MAX** with a portrait e-paper display, physical keyboard, ESP32-S3, 16 MB flash, SIMCom A7682E modem, and SX1262 LoRa radio.

**[Download a release](https://github.com/bezverec/t-deck-maxed/releases)** · **[Install or update](docs/installation.md)** · **[User guide](docs/user-guide.md)** · **[Roadmap](docs/roadmap.md)**

## What it does

- Handles calls, SMS, contacts, and Meshtastic-compatible LoRa text. Normal lock mode keeps enabled radios available for incoming messages and calls.
- Displays cached weather and a three-day forecast on the lock screen. Power saver puts the ESP32-S3 into light sleep while locked.
- Provides a calendar with reminders, notepad, calculator, and clock.
- Plays internet radio and microSD audio, records voice notes, and opens EPUBs and Gemini capsules.

## Get started

1. Download the files for your version from [GitHub Releases](https://github.com/bezverec/t-deck-maxed/releases). Check the image against `SHA256SUMS.txt`.
2. For a first installation, load `*-install.bin` in **LILYGO Spark → Firmware Lab → Firmware Burner → Basic Mode**.
3. For an existing installation with the matching partition table and active `app0`, use `*-update.bin` in **Hacker Mode** at `0x10000`. The app-only write preserves settings and user data. Check the [update instructions](docs/installation.md#update-an-existing-installation) before flashing.

## Development

Build from source with PlatformIO using `pio run -e t-deck-max`. The [installation guide](docs/installation.md#build-from-source) also covers serial diagnostics and release packaging.

T-Deck MAXed is distributed under [GPL-3.0](LICENSE).
