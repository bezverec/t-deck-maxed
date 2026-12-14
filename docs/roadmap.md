# T-Deck MAXed roadmap

## Development priorities

1. Audio through the ES8311. The Audio app provides a speaker test, volume, and short recordings in RAM.
2. microSD. Recorder saves and opens WAV clips on the card. Files browses folders and streams PCM WAV from the list. Verify pagination, navigation, and playback with a physical card.
   - Files can export contacts, call history, and the received SMS and LoRa inboxes. Consider an opt-in microSD storage option, import, and export for notes and calendar events.
   - Add shared microSD storage for apps that need extra capacity or offline data. Enable it per app, keep essential settings in internal flash, and report when a configured card is missing.
3. Power and field testing. Measure battery use while locked and verify GPS and GPS time sync outdoors.
   - Use **Diagnostics → B Battery history** and the five-minute samples in `/battery.csv` to compare discharge in Normal and Power saver locks. Check elapsed time and remaining charge across a full cycle away from USB.
   - Plan the locked power policy alongside incoming LoRa messages and cellular calls. In normal mode, keep the LoRa receiver listening and the cellular modem registered when those services are enabled. Verify on hardware that a LoRa receive interrupt and the modem's ring indication can wake the ESP32 and deliver an alert while the keypad stays locked. Keep the processor awake for an enabled service until that wake path passes testing.
   - Lock mode now offers **Normal** and **Power saver**. LoRa can stay online in **Normal**. Extend the mode status when cellular reception is added.
   - Settings can power off GPS independently and pause it while locked in **Normal**. Compare battery use with GPS on and off during a Normal lock.
4. Weather. The lock screen shows cached current conditions and a three-day forecast for a city found by name, a preset city, or GPS location. [Open-Meteo Forecast API](https://open-meteo.com/en/docs) · [Geocoding API](https://open-meteo.com/en/docs/geocoding-api)
5. Internet radio. Audio streams four built-in Czech Radio stations over Wi-Fi using the shared volume and output controls.
6. Games and experiments.
   - E-paper video. **Diagnostics → Display test** compares full-area and small-window updates. Files supports 1 fps TMV1 and experimental 2 fps TMV2 with optional 16 kHz mono sound, volume controls and seeking. A 90-second hardware test showed better frame timing with 400 ms of extra lead for audible TMV2. Check perceived sync and ghosting on the display with other clips.
   - Web reader. The prototype opens articles and plain text or simple HTML, follows links, keeps a short back history, and supports custom HTTPS domains. Explore extracting the main article from more layouts, handling controlled redirects, and reading longer documents.
   - Gemini. The reader displays Gemtext and plain text, follows Gemini links, and keeps a short back history. First-visit trust and certificate change warnings also apply when opening links.
   - Offline reading. Web and Gemini can save, open, and delete copies on microSD. Explore streaming larger documents to the card and paging from disk within explicit download and storage limits.
   - E-books. Files opens DRM-free EPUB text offline using the same pagination as Web. Verify reading and page turns with a physical microSD card.
   - Doom. Portrait display testing is on hold after the initial e-paper experiment.
   - Snake. Build our own grid-based game for the thumb keyboard, with a paced mode and redraws limited to the changed cells where possible.
   - Falling blocks (Tetris-inspired). Build our own puzzle game with an original set of pieces and scoring. Try a turn-based mode where each move or rotation also advances the fall by one row.
7. LoRa and cellular. Public Meshtastic messages are available on the SX1262. Test A7682E registration, SMS, calls, and data with a SIM.
   - Verify emoji reactions, the private secondary AES-CTR channel, relay echoes, and direct acknowledgements with a second Meshtastic node. Explore peer compatibility with AEAD and more link diagnostics.
   - Phone. Use the local contacts to show the caller's name. Add calling by contact or number and verify answer, decline, and hang-up.
