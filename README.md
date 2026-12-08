# T-Deck Maxed

Experimental PlatformIO firmware for the LILYGO T-Deck Max with an ESP32-S3, a SIMCom A7682E modem, and an SX1262 LoRa radio. It provides a Wi-Fi menu and hardware diagnostics on the 240 × 320 portrait e-paper display.

## Wi-Fi

1. Use **W** and **S** to select a 2.4 GHz network, then press **Enter**. Open networks connect directly. WPA, WPA2, and WPA3 Personal networks prompt for a password.
2. Use **Alt** to switch letter case and **Sym** to enter numbers and symbols. In symbol mode, **Alt** switches to the second symbol set. The display shows the current layout. **Del** erases a character and **Shift + Del** returns to the network list.
3. Press **Enter** to connect. Once DHCP assigns an IPv4 address, the display shows it and the firmware stores the network name and password in the ESP32's internal NVS. The firmware masks the password as you type. Each successful manual connection replaces the previous saved profile.

On startup, the device tries the saved network first. If it has no profile or cannot connect, it scans for visible networks and orders them by signal strength. Press **R** to rescan or choose a different network, **Del** to disconnect, and **F** to forget the saved profile.

## Hardware diagnostics

Press **D** from the network list or IP screen to open diagnostics. Press **Enter** or **Del** to return. Press **R** in diagnostics or send `r` over USB serial to run the tests again. Sending `r` also triggers a Wi-Fi scan when the network list is open.

- **A7682E modem.** Checks `AT` and reads the SIM state with `AT+CPIN?`. A missing SIM appears as `SIM: Not inserted` and `LTE: SIM required`. With a ready SIM, `AT+CEREG?` reports LTE registration.
- **SX1262 LoRa radio.** Checks initialization over SPI at 868 MHz and powers the radio down after the check. The test sends no LoRa packets.
- **Wi-Fi status.** Send `i` over USB serial to see the current IPv4 address and whether the device connected manually or from a saved profile.

## Build and flash

Run these commands from the project directory with PlatformIO Core installed.

```sh
pio run -e t-deck-max
pio run -e t-deck-max -t upload
pio device monitor -e t-deck-max
```

Connect the device over USB-C and attach the battery for the modem check. If uploading fails to enter download mode, hold **BOOT**, press and release the rear **RST** button, then release **BOOT**. Press **RST** after flashing if the application does not start automatically. The USB serial monitor runs at 115200 baud.

[LILYGO board pin definitions](https://github.com/Xinyuan-LilyGO/T-Deck-MAX/blob/master/lib/TDeckMaxBoard/src/TDeckMaxBoard.h) · [A7682E serial test](https://github.com/Xinyuan-LilyGO/T-Deck-MAX/tree/master/examples/A7682E/test_AT)
