# T-Deck Maxed

Experimental PlatformIO firmware for the LILYGO T-Deck Max with an ESP32-S3, a SIMCom A7682E modem, and an SX1262 LoRa radio. The startup screen shows the **T-Deck MAXed** logo and firmware version. The 240 × 320 portrait e-paper display then shows the home screen.

The top bar shows the Wi-Fi connection state, battery percentage, and charging state. The battery gauge supplies the percentage. `Charging` and `Charged` come from the charger, while `USB idle` means external power is present with no active charge. `--%` or `Power ?` appear if the corresponding reading is unavailable.

## Date and time

Home shows the local time, date, and time zone. The clock synchronizes over Wi-Fi with NTP or uses UTC from a valid GPS fix when network time is unavailable. It keeps running while the device is powered after either source has synchronized it. Diagnostics shows the last sync source. Send `t` over USB serial to see the date, time, zone, and source.

In Settings, tap **Time mode** or select it with **W/S** and press **A**, **D**, or **Enter**. **Auto (CZ)** switches between CET and CEST using the Czech seasonal schedule. **Winter (CET)** holds UTC+1 and **Summer (CEST)** holds UTC+2. The mode saves when leaving Settings.

Open **Settings → NTP servers** to edit the primary server and up to three backups. Enter a host name or IPv4 address. Leave a backup empty to disable it. Tap **Save** or press **Enter** in the editor to apply and store the change. The firmware tries the servers in order when a server fails to respond. **Alt** cancels editing, **Sym** switches the keyboard to symbols, and **Shift + Del** clears the address.

## Home screen

Home lists **Wi-Fi**, **Settings**, **Diagnostics**, **Audio**, and **Calculator** three at a time. Use **W/S** to move through the list and **Enter** to open the selection. On the touch screen, use **Prev** and **Next** to scroll, then tap an app. Tap the house in the top left or press **H** to return home. In the Wi-Fi password field, **H** types a character. Use **Shift + Del** to leave that field.

Tap **Lock** on Home or press **L** to lock the device. The e-paper shows the local clock, date, cached weather, and status bar. In normal use both lights turn off, and the ESP32-S3 enters light sleep between clock updates and key events. Press **W** to unlock and return Home. Touch and bezel buttons have no effect while locked.

Press **Space** to light the screen and keyboard for ten seconds. Press it again to end the preview early. Hold **Space** and press **L** to keep both lights on until you repeat the shortcut or turn off the device. These shortcuts work while locked and use temporary brightness when a saved light level is zero. The processor stays awake while the shortcut is keeping the lights on. Space and L retain their normal text-entry behavior in the Wi-Fi and NTP editors.

Wi-Fi pauses during light sleep. After unlocking, a previously connected device tries its saved network again. USB serial `l` can start the lock, and the USB port disconnects while the processor sleeps. Reopen the serial monitor after pressing **W**. Send `z` to see the last lock session's timer wakes, keypad wakes, and sleep duration. `W wake: yes` confirms that the W press was processed after a GPIO wake.

The GPS receiver powers down while locked and starts acquiring again after unlocking. The clock keeps running from its last synchronization. After its diagnostic check, the modem shuts down before the firmware disconnects its supply. **Diagnostics** and USB serial `b` show the battery gauge's average signed current and remaining capacity. For a battery-only lock measurement, disconnect USB, leave the device locked for about two minutes, press **W**, and reconnect USB. Send `z` for the latest battery sample collected after a sleep interval.

## Weather

Home shows the time on the left and the last saved temperature for the selected place on the right, rounded to the nearest degree Celsius, with a small conditions icon. The date appears below the time.

The lock screen shows the last saved location, temperature in Celsius, weather conditions, and download time. It also shows the conditions and daily low and high for the next three calendar days at that location. The forecast rows keep their downloaded dates while offline.

Open **Settings → Weather place → Search city** while connected to Wi-Fi. Enter a city name using plain letters and tap **Find** or press **Enter**. Search matches names regardless of diacritics. Select a result by region and country, then tap **Save** or press **Enter**. The device saves the city immediately. Use **Saved city** to select your last search result again, including while offline. **Preset cities** and **GPS location** are also available. The default is Prague. Location search uses [Open-Meteo geocoding with GeoNames data](https://open-meteo.com/en/docs/geocoding-api).

The device fetches current conditions and the forecast together from Open-Meteo after Wi-Fi connects and the system clock synchronizes, then refreshes about every 30 minutes while unlocked. In GPS mode, downloads also require a valid fix. The device sends coordinates rounded to two decimal places over HTTPS and saves the weather result with the label **GPS location**. The last successful result remains visible under its original location when Wi-Fi or the GPS fix is lost, including after a restart or during the first download for a new city. A saved current reading from an older firmware remains available while the device waits for its first forecast. USB serial `o` shows the cached result and selected source outside Audio and text editors.

## Wi-Fi

1. Tap a 2.4 GHz network or select it with **W** and **S** and press **Enter**. Open networks connect directly. WPA, WPA2, and WPA3 Personal networks prompt for a password.
2. Use the on-screen or physical keyboard. **Case** or **Alt** changes the letter case, and **Sym** shows numbers and symbols. In symbol mode, **More** or **Alt** switches symbol sets. Tap **<** or press **Del** to erase a character. Tap **Back** or press **Shift + Del** to return to the network list. The most recently typed character is briefly visible. Tap **Show** or **Hide** to control visibility for the whole field during entry.
3. Tap **Join** or press **Enter** to hide the password and connect. Once DHCP assigns an IPv4 address, the display shows it and the firmware stores the network name and password in the ESP32's internal NVS. Each successful manual connection replaces the previous saved profile. The reveal control is available only in the password entry screen.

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

Open **Internet radio** or press **M** in Audio once Wi-Fi is connected. Tap a station or select it with **W/S** and **Enter**. The built-in list plays the Czech Radio MP3 streams for Radiožurnál, Dvojka, Vltava, and Jazz. Use **−/+** or **A/D** to change the shared volume during playback. Tap the active station or press **Del** to stop. Tap **Back** to return to Audio. Playback also stops when leaving Audio. The same radio keys work over USB serial.

## Calculator

Open **Calculator** or press **C** from Home. Use the touch buttons or the number and operator symbols printed on the keyboard. The calculator works offline and supports decimals, parentheses, and the four basic operations. Press **Enter** to calculate, **Del** to erase a character, and **Shift + Del** to clear. Press an operator after a result to continue with that value. Over USB serial, send `c` from Home to open it, then use an expression followed by `=` and `?` to read the result.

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
3. Power and field testing. Measure battery use while locked and verify GPS and GPS time sync outdoors.
   - Plan the locked power policy alongside incoming LoRa messages and cellular calls. In normal mode, keep the LoRa receiver listening and the cellular modem registered when those services are enabled. Verify on hardware that a LoRa receive interrupt and the modem's ring indication can wake the ESP32 and deliver an alert while the keypad stays locked. Keep the processor awake for an enabled service until that wake path passes testing.
   - Add an optional power-saving mode that can suspend reception to extend standby time. Show which incoming services are paused before enabling the mode and on the lock screen.
4. Weather. The lock screen shows cached current conditions and a three-day forecast for a city found by name, a preset city, or GPS location. [Open-Meteo Forecast API](https://open-meteo.com/en/docs) · [Geocoding API](https://open-meteo.com/en/docs/geocoding-api)
5. Internet radio. Audio streams four built-in Czech Radio stations over Wi-Fi using the shared volume and output controls.
6. Games and experiments.
   - Web. Try a paginated text reader with links.
   - Doom. Portrait display testing is on hold after the initial e-paper experiment.
   - Snake. Build our own grid-based game for the thumb keyboard, with a paced mode and redraws limited to the changed cells where possible.
   - Falling blocks (Tetris-inspired). Build our own puzzle game with an original set of pieces and scoring. Try a turn-based mode where each move or rotation also advances the fall by one row.
7. LoRa and cellular. Add LoRa send and receive with a second radio, then test A7682E registration, SMS, calls, and data with a SIM.
   - Contacts. Store names and phone numbers on the device. Add, edit, delete, and search contacts without a SIM.
   - Phone. Dial a contact or enter a number with the touchscreen or hardware keyboard. Show call status and offer controls to answer, decline, and end calls.
