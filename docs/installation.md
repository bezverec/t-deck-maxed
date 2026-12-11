# Install T-Deck MAXed

These images target the **LILYGO T-Deck MAX** with ESP32-S3 and 16 MB flash. Download the files for the same version from [GitHub Releases](https://github.com/bezverec/t-deck-maxed/releases).

| Release file | Use | Flash offset |
| --- | --- | --- |
| `t-deck-maxed-<version>-install.bin` | First installation | `0x0` |
| `t-deck-maxed-<version>-update.bin` | Update a compatible installation | `0x10000` |
| `SHA256SUMS.txt` | Verify each download | |

On Windows, run `Get-FileHash -Algorithm SHA256 <file>` in PowerShell and compare the result with `SHA256SUMS.txt`. On Linux, run `sha256sum -c SHA256SUMS.txt` from the directory containing both images.

## First installation

1. Connect the T-Deck MAX over USB-C and close any serial monitor.
2. Open **Firmware Lab → Firmware Burner → Basic Mode** in [LILYGO Spark](https://wiki.lilygo.cc/dev-tools/lilygo-spark/).
3. Select the serial port and the `*-install.bin` file, then start flashing. Spark writes the merged image from `0x0`.
4. If the device stays in the bootloader, press and release the rear **RST** button. Check the installed version in **About**.

The installation image includes the bootloader, partition table, initial OTA data, and application. It overwrites the settings area if used on an existing installation.

## Update an existing installation

Use the update image when the installed [partition table](../partitions_16MB.csv) matches the target release and the device boots from `app0` at `0x10000`. With a different layout or slot, back up your data and check the migration before flashing. Installations before v00.41.00 require the updated partition table to provide the Organizer filesystem.

1. Open **Firmware Lab → Firmware Burner → Hacker Mode** and select the serial port.
2. Enable only the `0x10000` row and select the `*-update.bin` file. Leave the other rows, including `0x8000`, disabled and keep full-flash erase off.
3. Start flashing. After boot, check **About** and verify your existing settings and data.

The application write leaves NVS and the Organizer filesystem outside the sectors being programmed.

## Build from source

Run these commands from the project directory with PlatformIO Core installed.

```sh
pio run -e t-deck-max
pio run -e t-deck-max -t upload
pio device monitor -e t-deck-max
```

The standard PlatformIO upload also writes the bootloader, partition table, and OTA data. Follow the [update instructions](#update-an-existing-installation) for an app-only update.

Connect the device over USB-C and attach the battery for the modem check. If uploading fails to enter download mode, hold **BOOT**, press and release the rear **RST** button, then release **BOOT**. Press **RST** after flashing if the application does not start automatically. The USB serial monitor runs at 115200 baud. See the [user guide](user-guide.md#hardware-diagnostics) for diagnostic commands.

[LILYGO board pin definitions](https://github.com/Xinyuan-LilyGO/T-Deck-MAX/blob/master/lib/TDeckMaxBoard/src/TDeckMaxBoard.h) · [A7682E serial test](https://github.com/Xinyuan-LilyGO/T-Deck-MAX/tree/master/examples/A7682E/test_AT)

## Package a release

From a clean checkout of the firmware version, build the PlatformIO environment and generate the release files.

```sh
pio run -e t-deck-max
python tools/package_release.py v00.53.00
```

Run the packaging script with the same Python environment that runs PlatformIO.

The script writes both images and checksums to `.pio/release/<version>/`. The [GitHub workflow](../.github/workflows/release.yml) packages new version tags and attaches the files to a draft release. Run **Package firmware release** manually for an existing tag. Review the draft and publish it when the release is ready.
