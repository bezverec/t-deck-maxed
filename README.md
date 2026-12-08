# T-Deck Maxed

Experimental PlatformIO firmware for the LILYGO T-Deck Max with an ESP32-S3, a SIMCom A7682E modem, and an SX1262 LoRa radio. The startup screen shows the **T-Deck MAXed** logo and firmware version. The 240 × 320 portrait e-paper display then shows the home screen.

The top bar shows the Wi-Fi connection state, battery percentage, and charging state. The battery gauge supplies the percentage. `Charging` and `Charged` come from the charger, while `USB idle` means external power is present with no active charge. `--%` or `Power ?` appear if the corresponding reading is unavailable.

## Date and time

Home shows the local time, date, and time zone. The clock synchronizes over Wi-Fi with NTP or uses UTC from a valid GPS fix when network time is unavailable. It keeps running while the device is powered after either source has synchronized it. Diagnostics shows the last sync source. Send `t` over USB serial to see the date, time, zone, and source.

In Settings, tap **Time mode** or select it with **W/S** and press **A**, **D**, or **Enter**. **Auto (CZ)** switches between CET and CEST using the Czech seasonal schedule. **Winter (CET)** holds UTC+1 and **Summer (CEST)** holds UTC+2. The mode saves when leaving Settings.

Open **Settings → NTP servers** to edit the primary server and up to three backups. Enter a host name or IPv4 address. Leave a backup empty to disable it. Tap **Save** or press **Enter** in the editor to apply and store the change. The firmware tries the servers in order when a server fails to respond. **Alt** cancels editing, **Sym** switches the keyboard to symbols, and **Shift + Del** clears the address.

## Home screen

Tap **Wi-Fi**, **Settings**, **Diagnostics**, or **Audio** to open it. With the keyboard, use **W** and **S** to move the selection and **Enter** to open it. Tap the house in the top left or press **H** to return home. In the Wi-Fi password field, **H** types a character. Use **Shift + Del** to leave that field.

## Wi-Fi

1. Tap a 2.4 GHz network or select it with **W** and **S** and press **Enter**. Open networks connect directly. WPA, WPA2, and WPA3 Personal networks prompt for a password.
2. Use the on-screen or physical keyboard. **Case** or **Alt** changes the letter case, and **Sym** shows numbers and symbols. In symbol mode, **More** or **Alt** switches symbol sets. Tap **<** or press **Del** to erase a character. Tap **Back** or press **Shift + Del** to return to the network list.
3. Tap **Join** or press **Enter** to connect. Once DHCP assigns an IPv4 address, the display shows it and the firmware stores the network name and password in the ESP32's internal NVS. The firmware masks the password as you type. Each successful manual connection replaces the previous saved profile.

On startup, the device tries the saved network first. If it has no profile or cannot connect, it scans for visible networks and orders them by signal strength. Tap **Scan** or press **R** to rescan or choose another network. Tap **Disconnect** or press **Del** to disconnect. Tap **Forget** or press **F** to clear the saved profile.

## Device settings

Open Settings from Home or press **G** from the Wi-Fi list or IP screen. Tap **−** and **+** to adjust the display front light and keyboard backlight in 10% steps. From the keyboard, use **W** and **S** to move between rows and **A** and **D** to adjust each light.

Tap **Vibrations** or press **Enter** on that row to toggle feedback. **A** turns it off and **D** turns it on. With vibrations enabled, tap **Test vibration** or press **Enter** on that row to play a brief double click. Leaving Settings saves the values for the next boot. **H** and **Del** both save and return home.

Over USB serial, send `p` to read the current settings and PWM duty values. Send `g` to open the menu, then use `w`, `s`, `a`, `d`, a newline (Enter), and Backspace in the menu.

## Audio

Open **Audio** from Home. Tap **Record** or press **R** to capture up to ten seconds with the built-in microphone. Tap **Stop recording** or press **R** again to stop early. Tap **Play recording** or press **P** to play the current clip. One clip stays in RAM until the next recording or a restart.

Insert a FAT32 microSD card before powering on. When a card is mounted, the firmware automatically saves completed clips as `/recordings/REC00001.WAV`, `REC00002.WAV`, and so on. The files are 16 kHz, 16-bit mono PCM. Use **Save to SD** or **S** to retry saving the current RAM clip after a card or write error. The firmware preserves existing files and ignores incomplete temporary files.

Open **Card recordings** or press **L** to browse the saved clips, newest first. Tap a clip or select it using **W/S** and **Enter** to play it. **Del** stops playback or returns to Audio. **Rescan** remounts the card and refreshes the list. When a card is unavailable, you can still record and play the current clip from RAM.

Use **−/+** or **A/D** to adjust playback volume. The firmware saves that setting as it changes. Tap **Test tone** or press **E** to check the selected output. **Del** stops an active recording or playback. Over USB serial, send `u` from Home to open Audio, `e` to play the tone there, `x` to read audio status, or `y` to check the card.

Tap **Speaker / Headphones** or press **O** while Audio is idle to select the output. **Headphones** plays through the audio jack with the internal speaker amplifier powered off. The output choice is saved. The jack's microphone contact is grounded on this board, so recording uses the built-in microphone.

## Touch buttons

The three buttons below the display open **Wi-Fi**, **Settings**, and **Diagnostics** using controller key IDs 1, 2, and 3. Leaving Settings with a touch button saves its values. USB serial reports the ID of each button press.

## Hardware diagnostics

Open Diagnostics from Home or press **D** from the Wi-Fi list or IP screen. Press **Enter**, **Del**, or **H** to return home. Tap **Run tests**, press **R** in diagnostics, or send `r` over USB serial to run the tests again. Sending `r` also triggers a Wi-Fi scan when the network list is open.

- **A7682E modem.** Checks `AT` and reads the SIM state with `AT+CPIN?`. A missing SIM appears as `SIM: Not inserted` and `LTE: SIM required`. With a ready SIM, `AT+CEREG?` reports LTE registration.
- **SX1262 LoRa radio.** Checks initialization over SPI at 868 MHz and powers the radio down after the check. The test sends no LoRa packets.
- **MIA-M10Q GPS.** The receiver starts at boot and updates Diagnostics with the fix status and the number of satellites used in the navigation solution. A valid fix displays latitude and longitude in decimal degrees. Coordinates clear when the fix is lost. For the first fix, place the device where it has a clear view of the sky. Send `n` over USB serial for the fix status and satellite count.
- **Wi-Fi status.** Send `i` over USB serial to see the current IPv4 address and whether the device connected manually or from a saved profile.
- **Status bar.** Send `b` over USB serial to read the current bar values and identify the charger.

## Build and flash

Run these commands from the project directory with PlatformIO Core installed.

```sh
pio run -e t-deck-max
pio run -e t-deck-max -t upload
pio device monitor -e t-deck-max
```

Connect the device over USB-C and attach the battery for the modem check. If uploading fails to enter download mode, hold **BOOT**, press and release the rear **RST** button, then release **BOOT**. Press **RST** after flashing if the application does not start automatically. The USB serial monitor runs at 115200 baud.

[LILYGO board pin definitions](https://github.com/Xinyuan-LilyGO/T-Deck-MAX/blob/master/lib/TDeckMaxBoard/src/TDeckMaxBoard.h) · [A7682E serial test](https://github.com/Xinyuan-LilyGO/T-Deck-MAX/tree/master/examples/A7682E/test_AT)

## Roadmap

1. Audio through the ES8311. The Audio app provides a speaker test, volume, and short recordings in RAM.
2. microSD. Audio saves and opens WAV clips on the card. A general file browser and offline files remain future work.
3. Power and field testing. Add a lock screen with the clock and cached weather, with **W** to wake and unlock. Measure the battery cost of refreshing the clock while locked, and verify GPS and GPS time sync outdoors.
4. Weather. Use a saved place or an optional GPS position to show current conditions and a short forecast. Keep the last successful forecast available offline and show when it was updated. [Open-Meteo Forecast API](https://open-meteo.com/en/docs) · [Geocoding API](https://open-meteo.com/en/docs/geocoding-api)
5. Internet radio. Stream a short list of saved stations over Wi-Fi using the same volume and speaker controls.
6. Experiments.
   - Web. Try a paginated text reader with links.
   - Doom. Evaluate an ESP32-S3 engine port against the e-paper refresh speed.
7. LoRa and cellular. Add LoRa send and receive with a second radio, then test A7682E registration, SMS, calls, and data with a SIM.
   - Contacts. Store names and phone numbers on the device. Add, edit, delete, and search contacts without a SIM.
   - Phone. Dial a contact or enter a number with the touchscreen or hardware keyboard. Show call status and offer controls to answer, decline, and end calls.
