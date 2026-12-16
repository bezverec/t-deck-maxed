# T-Deck MAXed user guide

The top bar shows icons and counts for missed calls, unread SMS, unread LoRa messages, and pending reminders. Tap a call or message icon on Home to open its app. Tap the bell while unlocked to open **Reminders**. The right side shows Wi-Fi, battery level, and an external power symbol. `--%` appears if the battery reading is unavailable. USB serial `b` reports the counts and the charger state.

During charging the displayed level stops at 99% until the charger confirms completion. Unplugging early does not unlock 100%. After a restart the firmware waits for confirmation again. Once confirmed, the percentage can fall as the battery discharges, even with USB connected.

For the default 3,000 mAh gauge profile, keep the T-Deck connected for at least a minute after **Charged** appears. The firmware waits for a stable reading at 4.00 V or above with current between −60 and +60 mA. The percentage catches up gradually, by at most one percentage point per minute and two points per reading. A positive calibrated reading below 1% displays as 1%. At zero or when a percentage is unavailable, the bar shows the measured voltage if available. The battery icon stays empty. Voltage alone cannot tell you how much runtime is left.

From v00.66.00 the firmware starts with the [T-Deck MAX nominal capacity of 1,500 mAh](https://wiki.lilygo.cc/products/t-deck-series/t-deck-max/). Upgrading with fewer than three samples replaces the old reference with 1,500 mAh and keeps the samples and phase. With three or more samples the learned reference also stays intact.

**Diagnostics** shows **Nominal capacity** (the pack rating), **Calibrated capacity** (the reference currently used for percentages) and **Last full charge** (the latest qualifying gauge reading and sample count). The last full reading alone cannot establish usable battery capacity.

Each sample requires at least 20% of the reference discharged on battery power, then at least 20% charged back and a stable **Charged** reading. At 1,500 mAh this means 300 mAh in each direction. USB top-ups alone do not count. Starting with the third qualifying cycle, the reference moves toward the median of the last three to five readings by at most 2% per cycle. The reference, samples and completed stages survive a restart. Partial progress within a stage starts over.

USB serial `b` reports the three capacities and **Battery calibration**. **Samples** counts retained readings out of five. **Phase** shows the next stage (**Discharge**, **Recharge** or **Wait for full**). **Settled** indicates whether the current full reading passed the one-minute check. **Saved** confirms that the current record was loaded from storage or verified after writing. These calculations leave the charger and gauge settings unchanged.

With a learned reference, the firmware tracks charge by integrating the signed current over elapsed time, including light sleep. It gradually corrects the result using the gauge and filtered voltage under load. A sudden change in the gauge can take time to reach the display. On battery power, a filtered reading at or below 3.40 V switches the bar to volts because the remaining charge is uncertain. This display threshold does not control charging. A restart or a gap longer than ten minutes starts a fresh estimate from the gauge. The full reference survives a restart.

Open **Diagnostics** to compare voltage, average current and charging state. **Raw** shows the chip's own percentage and remaining mAh. **Est** shows the firmware's estimate in mAh. **Gauge full** and **Design** are the chip's estimated full capacity and configured design capacity. Both can still read 3,000 mAh while the firmware uses 1,500 mAh. A missing reading appears as `--`. USB serial `b` reports the readings, calculated **Level** and estimated remaining charge.

Open **Settings → Notifications** for separate **Calls**, **SMS**, and **LoRa** profiles. Each profile saves its own vibration switch and one of **Silent**, **Beep**, **Chime**, or **Melody**. All three profiles start silent with vibration off. The **T Test** button plays the selected profile locally. Alerts use the volume and speaker or headphone setting under **Audio**. Call alerts repeat while ringing and stop when the call is answered, declined, or ended. SMS and LoRa alerts play once per reception and work on the **Normal** lock screen. Message sounds use the audio output when it is free.

## Date and time

Home and the lock screen show the local time, weekday, and date. Open **Clock** from Home or press the physical **T** key to see seconds, the time zone, and the current time source.

In **Clock**, tap **Stopwatch** or **Countdown**, or press **S** or **C**. Use **Enter** to start, pause or resume and **R** to reset. For the countdown, enter a duration such as `130` for 1 minute and 30 seconds. Use the touch keypad or hold **Shift** to enter numbers. Both tools keep running in the background while the device is on, including while locked. The countdown adds a bell alert when it reaches zero. A restart resets the stopwatch and countdown.

The clock synchronizes over Wi-Fi with NTP or uses UTC from a valid GPS fix when NTP is unavailable. With an unlocked SIM and a registered modem, the clock can also use cellular network time (NITZ). If the modem has no valid network time and an active mobile data connection, it can query the configured NTP servers over mobile data. Cellular time fills in an unset clock and leaves an existing Wi-Fi, GPS, or manual time in use. The saved local-time and summer-time rules still apply. Diagnostics shows the last sync source. Send `t` over USB serial to read the clock.

When network time is unavailable, open **Settings → Set date/time**. Enter the local date and time as `DD.MM.YYYY HH:MM` using the number symbols on the keyboard or the touch keypad. Tap **Save** or press **Enter**. In **Auto (CZ)**, a time that occurs twice in autumn asks you to choose **CET** or **CEST**. A time skipped in spring is rejected. Manual entry sets the system clock used by HTTPS and appears as **Manual** in Diagnostics. NTP or GPS can update it when they sync. Enter the time again after restarting if no automatic source has synchronized.

In Settings, tap **Time mode** or select it with **W/S** and press **A**, **D**, or **Enter**. **Auto (CZ)** switches between CET and CEST using the Czech seasonal schedule. **Winter (CET)** holds UTC+1 and **Summer (CEST)** holds UTC+2. The mode saves when leaving Settings.

Open **Settings → NTP servers** to edit the primary server and up to three backups. Enter a host name or IPv4 address. Leave a backup empty to disable it. Tap **Save** or press **Enter** in the editor to apply and store the change. The firmware tries the servers in order when a server fails to respond. **Alt** cancels editing, **Sym** switches the keyboard to symbols, and **Shift + Del** clears the address.

## Home screen

The default Home layout groups related apps in pages of three.

| Page | Tiles in order |
| --- | --- |
| 1 | Wi-Fi, Settings, Diagnostics |
| 2 | Phone, Messages, Contacts |
| 3 | Clock, Calendar, Notepad |
| 4 | Gemini, Web, Weather |
| 5 | Internet Radio, Recorder, Video |
| 6 | Files, Calculator, About |
| 7 | Bluetooth, Power off |

Use **W/S** to move the selection and **Enter** to open it. Tap **Prev/Next** or press **Q/P** to change all three tile slots at once. **Q/P** work as text input in editors. Tap the house in the top left or press **H** to return home. In the Wi-Fi password field, **H** types a character. Use **Shift + Del** to leave that field. **About** displays the firmware name, version and Max the Unicorn from the startup screen.

Settings, LoRa settings and Tile order refresh the whole list in groups of up to six rows when you change pages. If you have a saved custom order, new tiles appear at the end.

Open **Settings → Tile order** to rearrange the Home tiles. Tap a row and use **Up/Down**, or select it with **W/S** and move it with **A/D**. Use **Prev/Next** or **Q/P** to browse the rest of the list. **Save** or **Enter** applies the order and keeps it across restarts and firmware updates. To apply the grouped layout to a customized launcher, choose **Default**, then **Save**. Use **Cancel** or **Del** to discard changes.

Press **L** on Home to lock the device. The e-paper shows the local clock, date, cached weather, the selected lock mode, and any notification counts. Both lights turn off. Press **U** to unlock and return Home.

Press **Space** to light the screen and keyboard for ten seconds. Press it again to end the preview early. Hold **Space** and press **L** to keep both lights on until you repeat the shortcut or turn off the device. These shortcuts work while locked and use temporary brightness when a saved light level is zero. The processor stays awake while the shortcut is keeping the lights on. Space and L retain their normal text-entry behavior in the Wi-Fi and NTP editors.

In **Settings → Lock mode**, choose **Normal** or **Power saver**. **Normal** is the default and keeps the processor, enabled Wi-Fi and LoRa, and any active modem running while locked. New public LoRa messages appear below the cached forecast. **Power saver** pauses Wi-Fi, GPS, and LoRa, turns off the modem, and puts the ESP32-S3 in light sleep between clock updates and key events. The clock keeps running from its last synchronization.

In **Settings → GPS**, choose **On** or **Off**. Off cuts power to the receiver and is saved when leaving Settings. **Settings → GPS on lock → Power off** turns an enabled GPS receiver off during a **Normal** lock while Wi-Fi and LoRa stay active. Unlock with **U** to restart the receiver. **Keep on** leaves GPS active in Normal when it is enabled. USB serial `n` reports whether GPS is off, paused while locked, or receiving data.

USB serial `l` can start the lock. In **Power saver**, USB disconnects while the processor sleeps. Reopen the serial monitor after pressing **U**. Send `z` for the selected mode and the last session's sleep and keypad wake statistics. For a battery-only check, unplug USB and leave the device locked in **Power saver** for about two minutes. Wake with **U**, reconnect USB, and send `z` to read the last sample. **Diagnostics** and USB serial `b` show the battery gauge's current reading and remaining capacity.

Open the **Power off** tile on Home to shut down. Tap **Power off**, or use **D** to select it and **Enter** to confirm. **Cancel** is selected when the dialog opens. The firmware stops the peripherals, unmounts microSD, and puts the ESP32-S3 into deep sleep. The battery and USB charging circuit stay connected. The e-paper keeps the **Powered off** message. Press the physical **RESET** button to boot again. Save any recordings kept in RAM before powering off. [LILYGO board schematic](https://github.com/Xinyuan-LilyGO/T-Deck-MAX/blob/master/hardware/T-Deck%20Pro%20Max%20V0.1%2025-09-11/T-Deck%20Pro%20Max%20V0.1%2025-09-11.pdf) · [ESP32-S3 sleep modes](https://docs.espressif.com/projects/esp-idf/en/v4.4.7/esp32s3/api-reference/system/sleep_modes.html)

## Notepad and Calendar

Open **Notepad** from Home or press **N**. Tap **New** or press **N** in the list to create a note. Tap an existing row or select it and press **Enter** to open it. In the editor, **Shift + Enter** adds a line, **Enter** saves, and **Shift + Del** cancels. Use the arrow buttons to move the cursor or turn on **Sym** and hold **Shift** with **A/D**. Use **D** in the list to delete the selected note after confirmation. The first line identifies each note in the list. Notepad holds up to 12 notes of 512 characters each.

Open **Calendar** from Home or press **B**. Tap a day to see its agenda. On the keyboard, use **A/D** to move by day, **W/S** by week, **Q/P** by month, **T** to return to today, and **Enter** to open the selected day. **N** creates an event for the selected date. Type its title, cycle fields with **Alt** and enter its local time as four digits. Tap **Reminder** or press **Space** in that field to turn the reminder on. **Enter** saves. An agenda entry opens for editing, and **D** deletes it after confirmation. Calendar holds up to 24 events and uses the device's time zone rules.

Reminders appear at the event's start time once the device has a valid clock. Open the bell or press **R** from Home or Calendar. Select an alert and press **Enter** or tap **Dismiss** to clear it. Calendar events, pending reminders, and notes are stored in a dedicated 128 KiB internal flash partition and survive restart. For installations before v00.41.00, see the [partition layout upgrade instructions](installation.md#update-an-existing-installation).

## Weather

Open **Weather** from Home or press the physical **O** key. The app shows current conditions, the three-day forecast, and the download time. It shares the saved forecast with the lock screen and can open it offline. USB serial `?` reports the snapshot from inside the app.

Home shows the time on the left and the last saved temperature for the selected place on the right, rounded to the nearest degree Celsius, with a small conditions icon. The date appears below the time.

The lock screen shows the last saved location, temperature in Celsius, weather conditions, and download time. It also shows the conditions and daily low and high for the next three calendar days at that location. The forecast rows keep their downloaded dates while offline.

Open **Settings → Weather place → Search city** while connected to Wi-Fi. Enter a city name using plain letters and tap **Find** or press **Enter**. Search matches names regardless of diacritics. Select a result by region and country, then tap **Save** or press **Enter**. The device saves the city immediately. Use **Saved city** to select your last search result again, including while offline. **Preset cities** and **GPS location** are also available. The default is Prague. Location search uses [Open-Meteo geocoding with GeoNames data](https://open-meteo.com/en/docs/geocoding-api).

The device fetches current conditions and the forecast together from Open-Meteo after Wi-Fi connects and the system clock synchronizes, then refreshes about every 30 minutes while unlocked. In GPS mode, downloads also require a valid fix. The device sends coordinates rounded to two decimal places over HTTPS and saves the weather result with the label **GPS location**. The last successful result remains visible under its original location when Wi-Fi or the GPS fix is lost, including after a restart or during the first download for a new city. A saved current reading from an older firmware remains available while the device waits for its first forecast. USB serial `o` shows the cached result and selected source outside Audio and text editors.

## Wi-Fi

1. Tap a 2.4 GHz network or select it with **W** and **S** and press **Enter**. Networks marked **Saved** reuse their credentials. Use **E Edit PW** on a selected network to replace a saved password. Open networks connect directly. New WPA, WPA2, and WPA3 Personal networks prompt for a password.
2. Use the on-screen or physical keyboard. **Case** or **Alt** changes the letter case, and **Sym** shows numbers and symbols. In symbol mode, **More** or **Alt** switches symbol sets. Tap **<** or press **Del** to erase a character. Tap **Back** or press **Shift + Del** to return to the network list. The most recently typed character is briefly visible. Tap **Show** or **Hide** to control visibility for the whole field during entry.
3. Tap **Join** or press **Enter** to hide the password and connect. Once DHCP assigns an IPv4 address, the display shows it and the firmware stores the credentials in the ESP32's internal NVS. It keeps up to eight network profiles by SSID and replaces the least recently used profile when the list is full.

On startup, the device tries the most recently used network first. Tap **Scan** or press **R** to rescan or choose another network. Tap **Disconnect** or press **Del** to disconnect. Tap **Forget** or press **F** to remove the selected or connected network's profile.

**Settings → Wi-Fi reconnect** controls background scans and retries. It is on by default and saves when leaving Settings. After losing the connection, the T-Deck scans for known networks after five seconds, then doubles the wait between attempts up to five minutes. The radio powers down between attempts. Tap **J Join last** or press **J** to join the most recently used network on demand. A manual disconnect stops the background retries until you connect again.

## Bluetooth

Bluetooth Low Energy (BLE) starts **Off**. Open the **Bluetooth** tile or press **Z** on Home. When off, tap **Enter Settings** or press **Enter** to jump to **Settings → Bluetooth**. Tap the row or use **D** for On and **A** for Off. Leave Settings to save the choice. Open Bluetooth again to scan.

Tap **Enter Scan** or press **Enter** to run a six-second scan. The same control cancels it. The radio runs only during scans, even when the setting is On. This scanner does not pair or connect. Use **Q Prev** and **P Next** to browse the results, five per page. **G** opens the Bluetooth setting. **Del** returns Home.

The list keeps up to 30 nearby BLE addresses, sorted by signal strength. It shows the advertised name if available, the address and RSSI in dBm. A value closer to zero means a stronger signal. Some devices rotate addresses or do not advertise a name. Leaving the tile clears the results. USB serial **Z** opens Bluetooth from Home and **?** reports status and counts without names or addresses.

## Device settings

Open Settings from Home or press **G** from the Wi-Fi list or IP screen. Tap **Prev/Next** or press **Q/P** to change the whole page. **W/S** moves one row at a time and changes the page when the selection crosses a page boundary. Tap **−/+** or press **A/D** to adjust the display front light and keyboard backlight in 10% steps.

**Wi-Fi** turns off the ESP32 radio and keeps the saved network profiles. Turning it back on attempts to reconnect. **Mobile data** controls whether the firmware can make requests such as NTP over the modem's data connection. The modem remains registered for calls, SMS, and operator-provided time. Both settings save when leaving Settings.

Tap **Vibrations** or press **Enter** on that row to toggle feedback. **A** turns it off and **D** turns it on. With vibrations enabled, tap **Test vibration** or press **Enter** on that row to play a brief double click. Leaving Settings saves the values for the next boot. **H** and **Del** both save and return home.

From Home, send USB serial `p` to read the current settings and PWM duty values. Send `g` to open the menu. Use `q` and `p` to change pages, `?` to read the current page and selection, `w` and `s` to move, and `a` and `d` to adjust. A newline acts as Enter and Backspace saves and returns Home.

## Recorder

Open **Recorder** from Home or press **U**. Tap **Record** or press **R** to capture up to ten seconds with the built-in microphone. Tap **Stop recording** or press **R** again to stop early. Tap **Play recording** or press **P** to play the current clip. One clip stays in RAM until the next recording or a restart.

Insert a FAT32 microSD card before powering on. When a card is mounted, the firmware automatically saves completed clips as `/recordings/REC00001.WAV`, `REC00002.WAV`, and so on. The files are 16 kHz, 16-bit mono PCM. Use **Save to SD** or **S** to retry saving the current RAM clip after a card or write error. The firmware preserves existing files and ignores incomplete temporary files.

Open **Card recordings** or press **L** to browse the saved clips, newest first. Tap a clip or select it using **W/S** and **Enter** to play it. **Del** stops playback or returns to Recorder. **Rescan** remounts the card and refreshes the list. When a card is unavailable, you can still record and play the current clip from RAM. USB serial `y` reports the card status.

## Files

Open **Files** from Home or press **F**. Tap a folder or file to open it, or use **W/S** to select a row and **Enter** to open it. Use **Prev/Next** or **Q/P** to change pages. **Back** or **Del** takes you to the parent folder, and at the card root it returns to Home. Choose **Rescan** or press **R** to remount the card and return to its root. With the slot empty, Files shows a prompt to insert a card and rescan.

Files plays 16-bit PCM WAV files with one or two channels and sample rates from 8 to 48 kHz, including Recorder clips. It streams audio from the card using the saved output and volume settings. Tap the playing file, press **Enter**, or use **Stop** to stop it. USB serial **F** opens Files from Home, and `?` reports card availability and the number of entries on the page.

### E-paper video

Convert a local clip on a computer with Python 3 and FFmpeg 8 (including `ffprobe`) available on PATH. From the project root, choose a new output name and run

```sh
python tools/convert_tmv.py input.mp4 clip.tmv
python tools/convert_tmv.py input.mp4 clip-2fps.tmv --fps 2
```

The default is 1 fps. Use `--fps 2` for experimental playback on v00.56.00 or later. Both versions use the same audio rate. The converter fits the picture into 320 × 240, preserves its aspect ratio and adds white margins. Add `--portrait` for 240 × 320, `--silent` to omit audio or `--threshold` for clean black-and-white line art without dithering. It uses the first video and audio tracks. Short, high-contrast clips work best. The maximum length is 12 hours and the file must be smaller than 2 GiB. Allow temporary disk space for the output and uncompressed audio.

Copy the `.tmv` file to microSD. Open **Video** on Home or press **I** to browse folders and TMV clips. Select a clip and press **Enter** or tap it. You can also open a **V** entry in Files. Landscape clips use the whole screen with the keyboard on the right. Incoming calls stop playback.

| Action | Keyboard | Touch |
|---|---|---|
| Pause or resume | **Enter** | Tap the playing video, then **Enter Play** to resume |
| Seek five seconds back or forward | **Q/P** | Pause and tap **-5s** or **+5s** |
| Jump to a scene | | Pause and tap the timeline |
| Lower or raise volume | **A/D** | Pause and tap **Vol -** or **Vol +** |
| Return to the file list | **Del** | Left bezel button |

Volume changes in steps of ten percentage points and shares the saved Audio setting. Silent clips hide the volume controls. The player buffers four seconds in PSRAM and follows the audio clock when sound is enabled. The screen flashes periodically for a full refresh. At 2 fps the player skips late pictures when the display cannot keep up. USB `?` reports the source rate, frame, audio sample position and skipped frames. At the end, compare the presented count and playback time for an uninterrupted run.

Starting with v00.56.01, the player selects frames 400 ms further ahead when it follows the audio clock at 2 fps. This compensates for e-paper refresh time. Existing clips work without reconversion. Silent clips and 1 fps video keep their original timing.

Both formats use a 16-byte little-endian header (`<4sHHII` for magic, width, height, frame count and audio rate). Each frame contains 9,600 bytes of row-major bitmap data, most significant bit first, with 1 for black. At 16,000 Hz, each bitmap is followed by signed 16-bit little-endian mono PCM. A rate of zero omits the audio.

| Magic | Frame duration | PCM bytes per frame | MB per minute with audio |
|---|---:|---:|---:|
| TMV1 | 1 s | 32,000 | 2.50 |
| TMV2 | 0.5 s | 16,000 | 3.07 |

Select an **EPUB** file in Files to read it offline. Use **Prev/Next** or **Q/P** to turn pages and continue across chapter boundaries. **Enter** also moves forward. **Back** or **Del** returns to the selected file. The reader opens reflowable EPUBs with XHTML chapters, displays text in the built-in font, and reads one chapter at a time. The prototype supports ZIP files up to 32 MiB and uncompressed chapters up to 256 KiB. Books with encryption metadata, including obfuscated fonts, and fixed-layout books can be rejected. USB serial `?` reports chapter and page while a book is open.

### Export to microSD

Open **Files → Export** or press **X** in Files. Select a dataset with **W/S** or tap its row, then press **Enter** or tap **Export**. The device writes a numbered file under `/exports` on the card and shows the filename and record count. Each run creates a new file.

| Dataset | File | Contents |
| --- | --- | --- |
| Contacts | `contacts-00001.vcf` | Local names and numbers in vCard 4.0. |
| Call history | `calls-00001.json` | Recent calls with result, time, and duration. |
| SMS inbox | `sms-00001.json` | Received texts loaded from the modem and SIM, with multipart text joined and the storage source included. |
| LoRa inbox | `lora-00001.json` | Received texts with sender, radio preset, signal strength, and message flags. |

Open and refresh **SMS** before exporting it to include recent deliveries. The export uses the newest entries retained by the app and sets `limited` if the inbox reached its limit. Missing parts of a long SMS remain marked within its text. The message exports cover received texts. The files are unencrypted, and the original records and unread flags stay on the device. [vCard format](https://www.rfc-editor.org/rfc/rfc6350.html) · [JSON format](https://www.rfc-editor.org/rfc/rfc8259.html)

## Web reader experiment

Select **Web** or press **Shift + E** from Home to open the HTTPS reader after Wi-Fi connects and the clock synchronizes. If NTP is blocked, set the date and time in Settings first. Tap an article, or use **W/S** and **Enter**. Read with **Prev/Next** or **Q/P**. Open **Links** with a tap, **L**, or **Enter**, then choose a related article. **Back** or **Del** returns to the previous view or restores the previous article at its original page. Back also cancels a download. The reader keeps up to three previous articles in memory.

Tap **Find** or press **F** on the bookmark or results list. Type the start of an article title on the keyboard without accents and press **Enter** or tap **Find**. Use **Del** to erase a character and **Back** or the left bezel button to leave the editor. Choose one of up to six results. **Back** from a result article restores the results list. [MediaWiki Prefixsearch API](https://www.mediawiki.org/wiki/API:Prefixsearch)

The Wikipedia view reads introductions and related titles from the Czech Wikipedia API and caps each JSON response at 8 KiB. USB serial **E** opens the reader from Home, and `?` reports its current page or list. [Czech Wikipedia](https://cs.wikipedia.org/) · [TextExtracts API](https://www.mediawiki.org/wiki/Extension:TextExtracts)

Tap **U URL** or press **U** on the bookmark or results list. The editor starts with `https://`. Type the hostname and path, then tap **Open** or press **Enter**. Hold **Shift** for the numbers and punctuation printed on the physical keys. **Alt** switches letter case and **Sym** cycles through letters, printed symbols, and extra symbols. **Del** erases a character. Tap **Reset URL** or press **Mic** to start again from the prefix.

Tap **Links**, or press **L** or **Enter** while reading, to open the list of links extracted from the page. Select a link by touch or with **W/S** and **Enter**. Use **Q/P** to page through longer lists. **Back** or **Del** returns to the previous page at its original reading position using up to three in-memory snapshots. Relative links resolve against the loaded URL. The reader skips in-page anchors.

The built-in hostnames are **example.com**, **www.iana.org**, **www.rfc-editor.org**, and **en.wikipedia.org**. Enter an address or follow a link to a new hostname to open the approval prompt before any request. Approval covers that exact HTTPS hostname and persists across restarts. Web can save eight custom hostnames. Open **Domains** on the start screen or press **A** to remove an approval. The list stores hostnames. Full URLs and history stay in RAM.

The reader displays up to 8 KiB of extracted text and up to 12 links from a response of at most 32 KiB. It verifies TLS certificates and connects to the approved HTTPS host on port 443. HTTP redirects, scripts, forms, and automatic resource loading are blocked. [IANA help page](https://www.iana.org/help/example-domains) · [RFC 1149](https://www.rfc-editor.org/rfc/rfc1149.txt)

For a direct English Wikipedia article URL such as `https://en.wikipedia.org/wiki/Electronic_paper`, the reader requests a short plain-text introduction from the MediaWiki API on the same host. Built-in bookmarks and **Find** use Czech Wikipedia. [Electronic paper](https://en.wikipedia.org/wiki/Electronic_paper)

## Gemini experiment

Open **Gemini** from its Home tile or press **E** or **X**, then choose **URL** or press **U** and enter the capsule address. The editor starts with `gemini://`. On the first visit, check the hostname and the SHA-256 fingerprint, then tap **Trust** or press **T**. The device saves the fingerprint and opens the page. Trust on first use (TOFU) relies on the certificate seen on that first connection. Tap **Capsule address** for a shortcut to the first saved capsule. The physical keyboard uses the same controls as Web. IPv4 addresses can be used for local capsules.

The client uses TLS 1.2 over TCP port 1965. It checks the saved leaf fingerprint and certificate dates before sending the URL. If the certificate changes, the reader blocks the page and keeps the saved fingerprint. On the start screen, **Trust** lists saved capsules. Select one to view its fingerprint and optionally confirm **Forget**. After verifying a replacement fingerprint independently, choose **G Setup** or press **G** and enter the hostname and verified SHA-256 fingerprint. The editor accepts 64 hexadecimal digits, with or without colons. The device stores up to 12 capsule pins.

On a Gemtext page, tap **Links** or press **L** or **Enter**, then select a Gemini link by touch or with **W/S** and **Enter**. Use **Q/P** to page through the list. Relative links resolve against the loaded page and links to a new capsule use the same trust prompt as a typed address. **Back** or **Del** restores the previous page at its original reading position. The reader keeps up to three previous pages in memory.

On an open Gemini page, tap **Bookmark** or press **B** to save its title and address. From the Gemini start screen, open **Bookmarks** or press **B**. Tap an entry or select it with **W/S** and **Enter** to reopen the page. Select **D Remove** or press **D**, then confirm to remove a bookmark. Up to 12 bookmarks are kept in internal storage across restarts. Opening a bookmark downloads the page and applies the usual Gemini certificate checks.

The reader accepts UTF‑8 Gemtext and UTF‑8 or ASCII plain text up to 8 KiB. It displays headings and link labels, blocks redirects, and stops at input requests or requests for a client certificate. HTTPS pages use the Web reader's HTTPS allowlist and certificate bundle. [Gemini specification](https://geminiprotocol.net/docs/protocol-specification.gmi) · [Gemtext specification](https://geminiprotocol.net/docs/gemtext-specification.gmi)

### Offline reading

With a page or article open in Web or Gemini, tap **Save offline** or press **S** to save its title and readable text to the microSD card. Open **Saved pages** or press **O** on the app's start screen. Choose a copy by touch or with **W/S** and **Enter**, then turn pages with **Q/P**. To delete a copy, select it, tap **D Delete** or press **D**, and confirm. **Rescan** remounts the card after reinserting it. Copies can be read with Wi-Fi off, and each app has room for 16 copies in `/offline`.

## Internet Radio

Open **Internet Radio** from Home or press **M**. With Wi-Fi connected, tap a station or select it with **W/S** and **Enter**. Available stations are Radiožurnál, Dvojka, Vltava, and Jazz. Use **−/+** or **A/D** to change the shared volume during playback. Tap the active station or press **Del** to stop. Leaving Internet Radio also stops playback. The same radio keys work over USB serial.

## Audio settings

Open **Settings → Audio** to adjust the saved volume, choose **Speaker / Headphones**, or play a **Test tone**. The keyboard shortcuts on this page are **A/D** for volume, **O** for output, and **E** for the test tone. Recorder and Internet Radio use the same preferences. USB serial `x` shows the audio status.

## Messages

Open **Messages** from Home or press **K**. The **SMS** and **LoRa** cards each show their unread count. Tap a card or use **W/S** and **Enter** to open it. **J** goes directly to SMS from Home or Messages. In either inbox, tap the back arrow or press **Del** to return to Messages. USB serial `?` reports both counts from the Messages screen.

## LoRa messages

Open **Messages → LoRa** to read Meshtastic text received over the SX1262. Use **W/S** or **Q/P** to browse the last 12 received messages. The inbox and read status are saved in internal flash and restored after a restart. The newest public message is also shown on the Normal lock screen if **Lock preview** is enabled. Received Czech characters are shown without accents on the built-in font.

The composer has 24 monochrome emoji. Open **Emoji** or press **Sym**, use **Q/P** to change pages, and tap an icon or choose it with **A/D** and **Enter**. On a received public message or an encrypted direct message, choose **React** or press **R**, select an emoji and confirm **Send reaction**. The tapback travels on the message's channel or encrypted direct conversation. It follows the same transmit setting and airtime limits as a text message.

Reactions appear below their original messages and do not increase the unread count. **V Sent** opens the last six outgoing texts so you can also see reactions to messages you sent. The Sent view and reactions are kept for the current session. [Meshtastic Tapbacks](https://meshtastic.org/docs/software/apple/user/messages/#tapback-reactions)

The default public profile is **EU_868**, **MediumFast**, **869.525 MHz** (automatic slot or explicit slot 1), with the standard public key `AQ==`. Additional presets are **ShortFast**, **ShortSlow**, **MediumSlow**, **LongFast**, **LongMod**, and **LongSlow**. **Frequency slot** supports **Auto** and the valid numbered slots for the selected preset. Match both the preset and frequency slot to the other node. [Meshtastic radio settings](https://meshtastic.org/docs/overview/radio-settings/) · [Channel settings](https://meshtastic.org/docs/configuration/radio/channels/)

To join a private group, open **Settings → LoRa → Private channel**, or press **C** in LoRa settings. Choose **Configure**, enter the channel name exactly as it appears on the other node, and enter its shared 16-byte or 32-byte key as Base64 or hexadecimal. The last typed character is briefly visible. Tap **Show** or press **Mic** to reveal the key you are entering, then use **Hide** to mask it again. Use a randomly generated key from your Meshtastic group. Configure the other node's channel as **Secondary**, match its region, modem preset and RF slot, and set **Use AEAD** to **Off** for AES-CTR compatibility. Both channels use the same radio profile. [Meshtastic channel configuration](https://meshtastic.org/docs/configuration/radio/channels/)

In the LoRa composer, tap **Channel** or press **Mic** to switch between the public channel and the configured private channel. The destination appears above the message. Private group texts and reactions use the secondary key. Received private texts stay in the local inbox and are omitted from lock previews and microSD exports. Use **Remove** in Private channel settings to remove its key.

Open **Settings → LoRa → Channel mute**, or press **M** in LoRa settings, to save separate mute preferences for the public and private channel slots. Muted channel texts stay unread in the inbox and skip sound, vibration, and the lock-screen preview. Direct messages keep their alerts.

Tap **T Info** or press **T** in Inbox or Sent for message details. RSSI and SNR describe the last RF link, and **Hops** counts relays already traversed. Older inbox records can lack SNR and hops. Sent texts show whether transmission completed, a relay was heard, a direct ACK arrived, or the send failed. A relay confirms rebroadcast by another radio. If signal measurements appear on a sent text, they describe the relay echo or the response heard by the T-Deck. [Meshtastic mesh routing](https://meshtastic.org/docs/overview/mesh-algo/)

Open **Settings → LoRa** to set the long and short device names, switch the radio or transmission on/off, and adjust the outgoing hop limit, minimum send gap, name announcement interval, transmit power, receiver gain, and lock preview. Leave with **Save/Back**, **Del**, or **H** to apply and save.

The built-in antenna is selected by default. Choose **Antenna → Ext.** when an external 868 MHz antenna is attached. **Ignore MQTT** hides public packets marked as having passed through an MQTT gateway. **Radio details** shows the region, slot, frequency, bandwidth, spreading factor, coding rate, sync word, preamble, and antenna.

Transmission starts disabled. With it enabled, use **Public** or **Enter** to compose a channel broadcast. **NodeInfo** or **I** announces the device names and its public key. Automatic announcements are off by default. Manual messages and NodeInfo announcements share the configured minimum send gap (60 seconds by default), and every transmission checks channel availability and airtime. The default hop limit is 2. For a test with two nodes in radio range, a hop limit of 0 keeps the packets off relays.

Use **Direct** or **D** to select a node whose public key the T-Deck received in NodeInfo. The first boot creates a persistent X25519 identity. After both nodes have exchanged NodeInfo, the direct message uses Meshtastic PKI with AES-256-CCM. Known peer keys are kept across restarts in a local cache. A mismatched key for a known node is ignored while its original key remains cached. The lock screen shows a direct-message notification and keeps its text behind the lock. With TX enabled, the T-Deck answers requested receipts for incoming encrypted and public-channel direct messages. Outgoing direct messages show whether a peer receipt arrived and whether it could be verified. [Meshtastic encryption](https://meshtastic.org/docs/overview/encryption/)

A sender confirms a public broadcast when it hears the packet relayed. Enable **Public relay** and **Transmit** on the T-Deck to forward public text it hears directly when the packet allows another hop. The relay option starts off, and each eligible packet is forwarded at most once. [Meshtastic broadcast routing](https://meshtastic.org/docs/overview/mesh-algo/)

USB serial `j` shows the radio state and counters, including when locked in **Normal**. It does not log the message text.

## Contacts

Open **Contacts** from Home or press **V**. The device stores up to 48 contacts in internal flash without using a SIM or network. Choose **New contact** or press **N**. Type the name, press **Enter** to move to the number, and press **Enter** again to save. The number field maps the keyboard's number symbols directly. In names, use **Shift** for capital letters and **Sym** to add or cycle a Czech accent on the last letter.

Use **F** to search by name or number. Name search ignores case and Czech accents. Number search ignores common formatting and recognizes Czech local numbers with or without the `+420` prefix. **Enter** keeps the filter and returns to list navigation. Use **W/S** and **Enter** to open a result or **E** to edit it. In a contact's details, tap **Delete** or press **D**, then use **Confirm delete** or **Enter**.

## Phone

Open **Phone** from Home or press the physical **Y** key. **Dial** in a contact's details, or **C** on that screen, opens Phone with the number filled in. Enter or edit a number with the touch keypad or the keyboard's number symbols. Tap **Call** or press **Enter** to start a voice call. Unlock a PIN-protected SIM when prompted. The modem audio uses the shared speaker or headphone jack according to the current audio output preference. Voice availability depends on the modem and carrier.

Open **Recents** in Phone with **Sym** or by touch. The device retains up to 32 calls across restarts, including answered and missed incoming calls and connected and unconnected outgoing calls. It records incoming calls while the modem stays powered and the SIM is unlocked, including while another app is open. An entry with a known number fills the dialer when tapped or selected with **Enter**. Press **Call** separately to dial. Entries show the local time if the clock was set at the start of the call and the duration if the call connected. History starts with calls observed by this firmware.

To save a number, enter it in Phone or select a call with **W/S** in Recents. Tap **N Contact** or press **N**. Enter a name, check the prefilled number and tap **Save** or press **Enter** twice. **Cancel** or **Shift + Del** returns without saving. A matching number opens the existing contact for editing. Contact names appear in the dialer, on incoming and active calls including the lock screen, in Recents and in SMS. A local Czech number matches the same number with +420 or 00420. Shared numbers show the number alone to avoid identifying the wrong person.

In **Recents**, tap **Clear** or press **D**, then confirm to clear the saved call history.

Incoming calls appear over the current screen while the modem is active, including on the lock screen in **Normal** mode. Tap **Answer** or press **Enter** to take the call. Tap **Decline** or press **Del** to decline, or use **Del** during the call to end it. The previous screen reappears after the call.

## SMS

Open **Messages → SMS** or press the physical **J** key from Home. Unlock the SIM when prompted. The inbox displays up to 24 recent messages stored by the modem or SIM and updates when the active modem signals a new message. A dot marks each unread message. Tap the message or select it with **W/S** and **Enter** to read it and update the notification count. **Refresh** reloads the inbox and preserves unread status. The reader combines received GSM and UCS-2 SMS parts into one entry, shows gaps when a part is missing, and offers **Prev/Next** or **Q/P** to page through the text when it spans more than one screen.

Choose **New** or press **N**. Type the recipient's number or use **Sym** to choose a recipient from Contacts. **Reply** fills the sender's number when it is dialable. Type the message on the physical keyboard. **Alt** switches to symbols, **Sym** adds a Czech accent, and **Shift + Enter** inserts a line break. A single outgoing UCS-2 message supports up to 70 characters. **Review** opens a confirmation screen before **Send** submits the message to the modem. USB status shows counts and send results without printing message bodies or phone numbers.

Tap **Delete** or press **D** while reading an SMS, then confirm to delete the message and all its received parts. In the inbox, tap **Delete all** or press **D**, then confirm to remove every stored SMS from both the modem and SIM.

## Calculator

Open **Calculator** or press **C** from Home. Use the touch buttons or the number and operator symbols printed on the keyboard. The calculator works offline and supports decimals, parentheses, and the four basic operations. Press **Enter** to calculate, **Del** to erase a character, and **Shift + Del** to clear. Press an operator after a result to continue with that value. Over USB serial, send `c` from Home to open it, then use an expression followed by `=` and `?` to read the result.

## Touch buttons

The three buttons below the display are **Back** on the left, **Home** in the middle, and **Enter** on the right. Back exits the current step, such as a folder or an editor. Home returns directly to the launcher. Enter acts like the keyboard key on the current screen. Use the physical **U** key to unlock. USB serial reports the button ID and action.

## Hardware diagnostics

Open Diagnostics from Home or press **D** from the Wi-Fi list or IP screen. Press **Enter**, **Del**, or **H** to return home. Tap **R Tests**, press **R** in diagnostics, or send `r` over USB serial to run the tests again. Sending `r` also triggers a Wi-Fi scan when the network list is open.

### Storage

Open **Diagnostics → K Storage** to see capacity, used and free space, and usage bars. Press **R** or tap **Refresh** to read the values again. **Del** returns to Diagnostics. Over USB, send `dk` from Home and `?` for the last reading.

- **microSD** shows usable filesystem space and the size of the active battery log. If the card is missing, use **Files → Rescan** after inserting it.
- **Organizer** holds notes and calendar data. **Settings (NVS)** counts storage entries. A setting can occupy several entries.
- **Firmware slot** shows the running application and its partition limit. The chip also reserves space for other partitions, so free firmware space cannot be used for notes or files.

### Automatic low-battery shutdown

On battery power, v00.64.00 enters the same deep sleep as **Power off** when the measured voltage stays at or below 3.40 V for 15 seconds. At or below 3.20 V the confirmation time is one second. These are firmware thresholds under load. The charger settings are unchanged. The check uses voltage even when the percentage is unavailable. External power, a positive charge current, an invalid voltage or a recovered voltage cancels the pending shutdown.

The timer starts when the firmware first measures low voltage. Power saver can take up to the next scheduled wake to notice it. During confirmation the device stays awake and checks about once a second. USB serial `b` reports **Battery guard** as **Idle** or **Confirming**.

At normal low-battery shutdown the device attempts one final microSD log entry and shows **Low battery** on the e-paper. At 3.20 V or below it skips the extra log entry and screen refresh. On startup, three low readings over one second put the device back to sleep before the display, card and radios start. The previous screen can remain visible. Unsaved work may be lost.

**Connect USB to charge, then press the physical RESET button to restart.** Deep sleep leaves the battery and charging circuit connected. The firmware does not schedule an automatic restart.

### Battery history

Open **Diagnostics → B Battery** to see six readings at a time, newest first. Tap **P Older** or **Q Newer** to change pages, or press the corresponding key. **R Latest** and **Enter** reload the latest readings. **Del** returns to Diagnostics.

Tap **G Graph** or press **G** to plot the recorded battery percentage over the last 24 hours. Tap a unit below the chart or press **M** to cycle through battery level (**%**), voltage (**mV**), signed average current (**mA**) and remaining charge (**mAh**). A double outline marks the selected unit. The percentage scale stays at 0–100. The other scales adjust to the data, with a denser dotted line at zero when the current scale includes it.

**T** cycles through 6 hours, 1 hour and 24 hours. The button shows the next range. Changing the unit keeps the time range and changing the range keeps the unit. The horizontal axis shows time before the latest refresh. The black strip below the curve marks samples taken on battery power. The curve includes readings on external power as well. A missing value breaks only the affected trace. A restart or clock adjustment can also cause a gap.

The graph shows the latest valid reading, minimum and maximum for the selected measurement and window. It refreshes after each sample. Use **R** or **Enter** to refresh immediately and **G** or **Del** to return to the list. The graph checks up to 384 recent rows. With the clock unset it uses elapsed time from the current boot only. Over USB, send `g?` from the history list to check the graph, then `m?` to switch units or `t?` to switch ranges.

With microSD mounted, the device writes a reading to `/battery.csv` at startup and every five minutes while running. The timer stays active in both lock modes. Logging while locked still needs field testing. The latest page refreshes after a sample. Older pages stay in place while you read. Logging continues across restarts in the same file. Without a card, missed readings are skipped. Use **Files → Rescan** after inserting a card. If the file has an unfamiliar header, move it to a different name on a computer before trying again.

The log keeps the **latest 8,640 samples**, about 30 days at five-minute intervals. Extra startup readings shorten that time. The first update from the older CSV format preserves the original file as `/battery-v1.csv` and migrates its latest valid samples. That backup stays on the card and does not grow. An existing backup is never overwritten.

Once the active file fills up, each new reading replaces the oldest row. **Sort a copy by the numeric `sequence` column** to see readings in chronological order on a computer. Keep the original file on the card unchanged because the firmware uses fixed-width rows. The active CSV stays below 676 KiB.

To study discharge, filter the CSV to rows with `power` set to `Battery`. The other rows distinguish charging, completed charging, external power and unknown status. Each row includes the following measurements.

| CSV fields | Meaning |
|---|---|
| `utc_s`, `uptime_s` | Unix time in seconds and elapsed seconds since boot. With no clock set, UTC is zero and the screen shows uptime. The five-minute timer is independent of wall-clock changes. |
| `voltage_mV`, `current_mA` | Battery voltage and signed average current from the gauge. |
| `remaining_mAh`, `percent` | Raw remaining charge from the chip and the percentage calculated for the status bar. From v00.62.00 the calibrated percentage uses the filtered estimate. The mAh graph still plots raw readings. |
| `gauge_percent`, `reference_mAh` | Raw gauge percentage and the calibration reference used for this reading. |
| `sequence` | Increasing sample number, independent of the clock. |

Unavailable measurements have empty CSV fields and appear as `--` on screen. Over USB, send `d` from Home, then uppercase `B` and `?` to inspect the current page. Send `r?` to read the latest samples from the card. Lowercase `b` in Diagnostics still prints the live battery reading.

### Display test

Select **V Display** in Diagnostics and press **Enter** or tap **Run test**. The screen will flash. Each pass shows a checkerboard and a moving dot, then clears the test area for two seconds. Look for faint marks left behind by the shapes. The first pass covers the 240 × 320 screen. The second updates a 160 × 120 region in the center. Tap during a pass or press **Del** to cancel. Incoming calls interrupt the test.

The results show the full refresh time and the average and slowest of five partial refreshes. The frame rate covers a cycle of one full refresh and five partial refreshes, including application work between frames. The inspection pauses are excluded. This test generates its own graphics without reading a video file or playing audio. To repeat it over USB, send `d` from Home, then `v` and a line feed. Send `?` on the test screen to print the result again.

### Radio and modem tests

- **A7682E modem.** Checks `AT` and reads the SIM state with `AT+CPIN?`. It retries if the modem reports that the SIM is unreadable or busy during startup. A missing SIM appears as `SIM: Not inserted` and `LTE: SIM required`. A locked card reports `SIM PIN`. With a ready SIM, `AT+CEREG?` reports LTE registration.

When Diagnostics shows `SIM PIN`, tap **S Unlock** or press **S**. Use the touch keypad or the keyboard's number symbols, then tap **Unlock** or press **Enter**. The editor masks the digits. Each confirmation sends one attempt, and the PIN is cleared on submission or exit. The PIN stays out of storage and USB serial. After a successful unlock, Diagnostics shows `SIM: READY` and updates LTE registration while the screen is open. The modem stays powered in Normal mode. Power saver lock or Power off shuts it down, so a PIN-protected SIM needs unlocking again the next time it powers on.

Diagnostics shows the current radio technology alongside LTE registration so an active 2G connection is visible even when LTE is unavailable. With a ready SIM, send `m` over USB while Diagnostics is open to read the modem's signal, network preference, band mask, operator selection mode, and last extended error. This check also reads both LTE and circuit-switched registration. A transition to `Registration denied` automatically logs the modem's extended error when available.

Open **Diagnostics → Cellular** or press **L** in Diagnostics. Unlock a PIN-protected SIM first. Choose **LTE only** with **L** to try 4G without a 2G fallback, or **Auto** with **A** to let the modem choose. The modem saves the selected preference and the screen reads it back after each change. The screen updates registration and displays an IP address when the modem's default LTE data context is active. **Refresh** or **Enter** reads the current state again. Internet applications still use Wi-Fi.

**SIM number** shows the line number when the modem can read it from the SIM. Some SIMs leave this field empty. The number is shown on the device and omitted from USB serial output.
- **SX1262 LoRa radio.** Checks initialization over SPI at 868 MHz and powers the radio down after the check. The test sends no LoRa packets.
- **MIA-M10Q GPS.** The receiver starts at boot and updates Diagnostics with the fix status and the number of satellites used in the navigation solution. A valid fix displays latitude and longitude in decimal degrees. Coordinates clear when the fix is lost. For the first fix, place the device where it has a clear view of the sky. Send `n` over USB serial for the fix status and satellite count.
- **Wi-Fi status.** Send `i` over USB serial to see the current IPv4 address and whether the device connected manually or from a saved profile.
- **Status bar.** Send `b` over USB serial to read the current bar values and identify the charger.

### Network tests

Open **Diagnostics → Network**, or press **C** from Diagnostics. Tap **P Ping gateway** or press **P** to send four ICMP echo requests to the default IPv4 gateway. The result shows replies, packet loss, and average round-trip time. Ping can run before the clock is set.

Tap **U HTTPS headers** or press **U**. Enter a full HTTPS URL on a [Web reader host](#web-reader-experiment) and press **Enter** or tap **Send HEAD**. This sends a certificate-verified HEAD request like `curl -I`. The result shows the HTTP status, elapsed time, media type, and content length when provided. A redirect is reported as an HTTP status and stays unfollowed. The test fetches only headers. Set the date and time first when NTP is blocked.

Use **Back** to cancel a running test. USB serial accepts the same shortcuts and prints results with the `Net |` prefix. It reports the approved HTTPS hostname without the entered path, query, or local gateway address.
