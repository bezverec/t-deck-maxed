#include "mesh_menu.h"

#include <ctype.h>

#include "ui_layout.h"

namespace {
constexpr int VisibleRows = 6;
constexpr Ui::Rect Previous{12, 237, 60, 31};
constexpr Ui::Rect Next{168, 237, 60, 31};
constexpr Ui::Rect Compose{12, 254, 68, 32};
constexpr Ui::Rect Direct{86, 254, 68, 32};
constexpr Ui::Rect AnnounceName{160, 254, 68, 32};
constexpr Ui::Rect Back{12, 251, 99, 32};
constexpr Ui::Rect Accept{129, 251, 99, 32};
constexpr Ui::Rect SettingsBack{80, 237, 80, 31};
constexpr int VisiblePeers = 5;

Ui::Rect peerRow(int slot)
{
    return {12, 61 + slot * 34, 216, 31};
}

Ui::Rect settingRow(int slot)
{
    return {12, 61 + 29 * slot, 216, 26};
}

Ui::Rect reduceButton(Ui::Rect row)
{
    return {row.x + 113, row.y + 2, 20, row.height - 4};
}

Ui::Rect raiseButton(Ui::Rect row)
{
    return {row.x + 192, row.y + 2, 21, row.height - 4};
}

void line(Adafruit_GFX& display, int x, int y, const char* text, size_t maxChars = 36)
{
    display.setCursor(x, y);
    display.write(reinterpret_cast<const uint8_t*>(text), strnlen(text, maxChars));
}

void lines(Adafruit_GFX& display, int x, int y, const char* text, size_t width, int rows, int pitch)
{
    for (int i = 0; i < rows && *text; ++i) {
        const size_t size = strlen(text);
        size_t count = min(width, size);
        if (size > width && i + 1 < rows) {
            size_t split = count;
            while (split > width / 2 && text[split] != ' ') {
                --split;
            }
            if (text[split] == ' ') {
                count = split;
            }
        }
        if (i + 1 == rows && size > width) {
            line(display, x, y, text, count - 3);
            display.print("...");
            return;
        }
        line(display, x, y, text, count);
        text += count;
        if (*text == ' ') {
            ++text;
        }
        y += pitch;
    }
}

template<typename T, size_t Size>
T stepValue(T current, int direction, const T (&choices)[Size])
{
    for (size_t i = 0; i < Size; ++i) {
        if (choices[i] == current) {
            return choices[(i + Size + direction) % Size];
        }
    }
    return choices[0];
}
}

void MeshMenu::open(bool settings)
{
    settings_ = settings;
    draft_ = MeshRadio::settings();
    editor_ = Editor::None;
    changed_ = false;
    details_ = false;
    choosingPeer_ = false;
    row_ = first_ = 0;
    selected_ = 0;
    recipient_ = MeshPacket::Broadcast;
    notice_ = "";
    redraw_ = true;
}

bool MeshMenu::close()
{
    if (settings_ && changed_ && !MeshRadio::save(draft_)) {
        notice_ = "Could not save LoRa settings";
        redraw_ = true;
        return false;
    }
    return true;
}

void MeshMenu::select(int row)
{
    row_ = constrain(row, 0, static_cast<int>(RowCount) - 1);
    first_ = constrain(first_, row_ - VisibleRows + 1, row_);
    redraw_ = true;
}

void MeshMenu::adjust(int direction)
{
    constexpr uint16_t Gaps[] = {30, 60, 120, 300};
    constexpr uint16_t Announcements[] = {0, 30, 60, 180, 360};
    constexpr uint8_t PowerLevels[] = {5, 10, 14, 17, 20};
    const auto setToggle = [direction](uint8_t& value) {
        value = direction ? direction > 0 : !value;
    };
    const int step = direction < 0 ? -1 : 1;
    switch (row_) {
    case Enabled: setToggle(draft_.enabled); break;
    case Preset:
        draft_.preset = draft_.preset == MeshRadio::Preset::MediumFast ? MeshRadio::Preset::LongFast :
                                                                         MeshRadio::Preset::MediumFast;
        break;
    case Name: openEditor(Editor::Name, draft_.name); return;
    case ShortName: openEditor(Editor::ShortName, draft_.shortName); return;
    case Transmit: setToggle(draft_.transmit); break;
    case Hops: draft_.hops = (draft_.hops + 8 + step) % 8; break;
    case SendGap: draft_.minSendSeconds = stepValue(draft_.minSendSeconds, step, Gaps); break;
    case Announce: draft_.announceMinutes = stepValue(draft_.announceMinutes, step, Announcements); break;
    case Power: draft_.power = stepValue(draft_.power, step, PowerLevels); break;
    case Boost: setToggle(draft_.boosted); break;
    case Preview: setToggle(draft_.lockPreview); break;
    case Antenna:
        setToggle(draft_.externalAntenna);
        notice_ = draft_.externalAntenna ? "Connect an external antenna" : "";
        break;
    case MqttFilter: setToggle(draft_.ignoreMqtt); break;
    case RadioDetails:
        details_ = redraw_ = true;
        Serial.println("Mesh | Radio details opened");
        return;
    }
    changed_ = redraw_ = true;
}

void MeshMenu::openEditor(Editor editor, const char* initial)
{
    editor_ = editor;
    strlcpy(text_, initial, sizeof(text_));
    symbols_ = false;
    notice_ = "";
    redraw_ = true;
}

void MeshMenu::openPeers()
{
    choosingPeer_ = true;
    firstPeer_ = peerSelection_ = 0;
    peerCount_ = MeshRadio::peerCount();
    for (int i = 0; i < peerCount_; ++i) {
        peerList_[i] = MeshRadio::peerNode(i);
    }
    if (const auto* item = MeshRadio::message(selected_)) {
        for (int i = 0; i < peerCount_; ++i) {
            if (peerList_[i] == item->from) {
                selectPeer(i);
                break;
            }
        }
    }
    redraw_ = true;
}

void MeshMenu::selectPeer(int offset)
{
    const int last = max(0, peerCount_ - 1);
    peerSelection_ = constrain(offset, 0, last);
    firstPeer_ = constrain(firstPeer_, peerSelection_ - VisiblePeers + 1, peerSelection_);
    redraw_ = true;
}

void MeshMenu::composeDirect()
{
    if (peerSelection_ < peerCount_ && MeshRadio::peerPublicKey(peerList_[peerSelection_], recipientKey_)) {
        choosingPeer_ = false;
        recipient_ = peerList_[peerSelection_];
        openEditor(Editor::Message, "");
    }
}

void MeshMenu::finishEditor()
{
    size_t length = strlen(text_);
    while (length && text_[length - 1] == ' ') {
        text_[--length] = '\0';
    }
    if (!length) {
        notice_ = "Enter text first";
    } else if (editor_ == Editor::Message) {
        const bool direct = recipient_ != MeshPacket::Broadcast;
        notice_ = direct ? MeshRadio::queueDirect(recipient_, recipientKey_, text_) : MeshRadio::queueText(text_);
        if (!notice_) {
            if (!direct) {
                compose_[0] = '\0';
            }
            text_[0] = '\0';
            editor_ = Editor::None;
        }
    } else {
        if (editor_ == Editor::Name) {
            strlcpy(draft_.name, text_, sizeof(draft_.name));
        } else {
            strlcpy(draft_.shortName, text_, sizeof(draft_.shortName));
        }
        changed_ = true;
        editor_ = Editor::None;
        notice_ = "";
    }
    redraw_ = true;
}

bool MeshMenu::handleKey(Keypad::Key key, bool shifted)
{
    const char ch = key.normal;
    if (details_) {
        if (ch == Keypad::Enter || ch == Keypad::Delete) {
            details_ = false;
            redraw_ = true;
        }
        return false;
    }
    if (choosingPeer_) {
        if (ch == Keypad::Delete) {
            choosingPeer_ = false;
            redraw_ = true;
        } else if (ch == Keypad::Enter) {
            composeDirect();
        } else if (ch == 'w' || ch == 's') {
            selectPeer(peerSelection_ + (ch == 'w' ? -1 : 1));
        } else if (ch == 'q' || ch == 'p') {
            selectPeer(peerSelection_ + (ch == 'q' ? -VisiblePeers : VisiblePeers));
        }
        return false;
    }
    if (editing()) {
        const size_t length = strlen(text_);
        const size_t limit = editor_ == Editor::Name ? MeshPacket::MaxName :
                             editor_ == Editor::ShortName ? MeshPacket::MaxCallsign : MeshPacket::MaxText;
        if (ch == Keypad::Enter) {
            finishEditor();
        } else if (ch == Keypad::Delete && shifted) {
            if (editor_ == Editor::Message && recipient_ == MeshPacket::Broadcast) {
                strlcpy(compose_, text_, sizeof(compose_));
            }
            text_[0] = '\0';
            editor_ = Editor::None;
        } else if (ch == Keypad::Delete && length) {
            text_[length - 1] = '\0';
        } else if (ch == Keypad::Alt || ch == Keypad::Sym) {
            symbols_ = !symbols_;
        } else {
            const char input = symbols_ ? key.symbol : shifted ? toupper(static_cast<unsigned char>(ch)) : ch;
            if (input >= ' ' && input <= '~' && length < limit && (length || input != ' ')) {
                text_[length] = input;
                text_[length + 1] = '\0';
            }
        }
        redraw_ = true;
        return false;
    }

    if (ch == Keypad::Delete) {
        return true;
    }
    if (settings_) {
        if (ch == 'q' && first_ > 0) {
            select(first_ - 1);
        } else if (ch == 'p' && first_ + VisibleRows < RowCount) {
            select(first_ + VisibleRows);
        } else if (ch == 'w' || ch == 's') {
            select(row_ + (ch == 's' ? 1 : -1));
        } else if (ch == Keypad::Enter || ch == 'a' || ch == 'd') {
            adjust(ch == 'a' ? -1 : ch == 'd' ? 1 : 0);
        }
    } else if (ch == 'n' || ch == Keypad::Enter) {
        recipient_ = MeshPacket::Broadcast;
        openEditor(Editor::Message, compose_);
    } else if (ch == 'd') {
        openPeers();
    } else if (ch == 'i') {
        notice_ = MeshRadio::queueNodeInfo();
        redraw_ = true;
    } else if (ch == 'w' || ch == 's' || ch == 'q' || ch == 'p') {
        const int oldest = max(0, static_cast<int>(MeshRadio::messageCount()) - 1);
        selected_ = constrain(static_cast<int>(selected_) + (ch == 's' || ch == 'p' ? 1 : -1), 0, oldest);
        redraw_ = true;
    }
    return false;
}

bool MeshMenu::handleTap(int x, int y)
{
    if (details_) {
        if (SettingsBack.contains(x, y)) {
            details_ = false;
            redraw_ = true;
        }
        return false;
    }
    if (choosingPeer_) {
        if (SettingsBack.contains(x, y)) {
            choosingPeer_ = false;
            redraw_ = true;
        } else if (Previous.contains(x, y) || Next.contains(x, y)) {
            selectPeer(peerSelection_ + (Previous.contains(x, y) ? -VisiblePeers : VisiblePeers));
        } else {
            for (int slot = 0; slot < VisiblePeers && firstPeer_ + slot < peerCount_; ++slot) {
                if (peerRow(slot).contains(x, y)) {
                    selectPeer(firstPeer_ + slot);
                    composeDirect();
                    break;
                }
            }
        }
        return false;
    }
    if (editing()) {
        if (Back.contains(x, y)) {
            handleKey({Keypad::Delete, Keypad::Delete, Keypad::Delete}, true);
        } else if (Accept.contains(x, y)) {
            finishEditor();
        }
        return false;
    }
    if (settings_) {
        if (SettingsBack.contains(x, y)) {
            return true;
        }
        if (Previous.contains(x, y) || Next.contains(x, y)) {
            const char key = Previous.contains(x, y) ? 'q' : 'p';
            handleKey({key, 0, 0}, false);
        } else {
            for (int slot = 0; slot < VisibleRows; ++slot) {
                const auto row = settingRow(slot);
                if (row.contains(x, y)) {
                    select(first_ + slot);
                    adjust(reduceButton(row).contains(x, y) ? -1 : raiseButton(row).contains(x, y) ? 1 : 0);
                    break;
                }
            }
        }
    } else if (Compose.contains(x, y)) {
        recipient_ = MeshPacket::Broadcast;
        openEditor(Editor::Message, compose_);
    } else if (Direct.contains(x, y)) {
        openPeers();
    } else if (AnnounceName.contains(x, y)) {
        notice_ = MeshRadio::queueNodeInfo();
        redraw_ = true;
    } else if (Ui::Rect{12, 210, 98, 30}.contains(x, y)) {
        handleKey({'w', 'w', 'w'}, false);
    } else if (Ui::Rect{130, 210, 98, 30}.contains(x, y)) {
        handleKey({'s', 's', 's'}, false);
    }
    return false;
}

void MeshMenu::drawEditor(Adafruit_GFX& display) const
{
    const bool composing = editor_ == Editor::Message;
    if (composing && recipient_ != MeshPacket::Broadcast) {
        char name[MeshPacket::MaxName + 1];
        MeshRadio::senderName(recipient_, name, sizeof(name));
        display.setCursor(12, 53);
        display.printf("Encrypted DM: %.21s", name);
    } else {
        line(display, 12, 53, composing ? "Public channel message" :
                              editor_ == Editor::ShortName ? "Short name (up to 4 chars)" : "Device name");
    }
    display.drawRoundRect(12, 75, 216, 132, 4, GxEPD_BLACK);
    lines(display, 19, 88, text_, 33, 7, 15);
    line(display, 12, 223, notice_ && notice_[0] ? notice_ : symbols_ ? "Symbols mode" : "Type on keyboard");
    Ui::button(display, Back, "Cancel");
    Ui::button(display, Accept, composing ? "Send" : "Use name");
    line(display, 12, 305, "Alt Symbols   Shift+Del Cancel");
}

void MeshMenu::drawSettings(Adafruit_GFX& display) const
{
    constexpr const char* Labels[] = {"LoRa radio", "Public channel", "Device name", "Short name", "Transmit",
                                      "Hop limit", "Min. TX gap", "Announce name", "TX power", "Boost RX gain",
                                      "Lock preview", "Antenna", "Ignore MQTT", "Radio details"};
    const String values[] = {draft_.enabled ? "On" : "Off", MeshRadio::channelName(draft_.preset),
                            draft_.name, draft_.shortName, draft_.transmit ? "On" : "Off",
                            String(draft_.hops), String(draft_.minSendSeconds) + " s",
                            draft_.announceMinutes ? String(draft_.announceMinutes) + " min" : "Off",
                            String(draft_.power) + " dBm", draft_.boosted ? "On" : "Off",
                            draft_.lockPreview ? "Show" : "Hide", draft_.externalAntenna ? "Ext." : "Int.",
                            draft_.ignoreMqtt ? "On" : "Off", "Open"};
    line(display, 12, 45, "EU_868   869.525 MHz");
    for (int slot = 0; slot < VisibleRows; ++slot) {
        const int index = first_ + slot;
        const auto row = settingRow(slot);
        display.drawRect(row.x, row.y, row.width, row.height, GxEPD_BLACK);
        if (index == row_) {
            display.fillRect(row.x + 1, row.y + 1, 4, row.height - 2, GxEPD_BLACK);
        }
        const int y = row.y + 9;
        line(display, row.x + 11, y, Labels[index]);
        if (index == Name || index == ShortName || index == Preset || index == RadioDetails) {
            line(display, row.x + 111, y, values[index].c_str(), 16);
        } else {
            Ui::button(display, reduceButton(row), "-");
            Ui::button(display, raiseButton(row), "+");
            line(display, row.x + 141, y, values[index].c_str(), 8);
        }
    }
    if (first_ > 0) {
        Ui::button(display, Previous, "Q Prev");
    }
    if (first_ + VisibleRows < RowCount) {
        Ui::button(display, Next, "P Next");
    }
    Ui::button(display, SettingsBack, "Save/Back");
    line(display, 12, 279, notice_);
    line(display, 12, 293, "W/S Move   A/D or Enter Change");
    line(display, 12, 306, "Del Save & Back   H Save & Home");
}

void MeshMenu::drawInbox(Adafruit_GFX& display) const
{
    display.setCursor(12, 48);
    display.printf("%s | %s", MeshRadio::channelName(MeshRadio::settings().preset), MeshRadio::status());
    display.drawRoundRect(12, 70, 216, 126, 4, GxEPD_BLACK);
    if (const auto* item = MeshRadio::message(selected_)) {
        char sender[MeshPacket::MaxName + 1];
        MeshRadio::senderName(item->from, sender, sizeof(sender));
        line(display, 19, 81, sender, 33);
        display.setCursor(19, 94);
        display.printf("%s  %d dBm  %u/%u", item->direct ? "Encrypted DM" : MeshRadio::channelName(item->preset), item->rssi,
                       selected_ + 1, MeshRadio::messageCount());
        lines(display, 19, 115, item->text, 33, 7, 11);
    } else {
        line(display, 19, 91, "No received messages");
    }
    if (selected_ > 0) {
        Ui::button(display, {12, 210, 98, 30}, "Q Newer");
    }
    if (selected_ + 1 < MeshRadio::messageCount()) {
        Ui::button(display, {130, 210, 98, 30}, "P Older");
    }
    Ui::button(display, Compose, "N Public");
    Ui::button(display, Direct, "D Direct");
    Ui::button(display, AnnounceName, "I NodeInfo");
    line(display, 12, 293, notice_ && notice_[0] ? notice_ : MeshRadio::sendStatus());
    line(display, 12, 307, "W/S Browse   Enter Public message");
}

void MeshMenu::drawPeers(Adafruit_GFX& display) const
{
    line(display, 12, 46, "Choose a node with a public key");
    if (!peerCount_) {
        line(display, 12, 86, "No peer keys received yet");
        line(display, 12, 103, "Ask the other node to send NodeInfo");
    }
    for (int slot = 0; slot < VisiblePeers && firstPeer_ + slot < peerCount_; ++slot) {
        const int index = firstPeer_ + slot;
        const uint32_t node = peerList_[index];
        const auto row = peerRow(slot);
        display.drawRect(row.x, row.y, row.width, row.height, GxEPD_BLACK);
        if (index == peerSelection_) {
            display.fillRect(row.x + 1, row.y + 1, 4, row.height - 2, GxEPD_BLACK);
        }
        char name[MeshPacket::MaxName + 1];
        MeshRadio::senderName(node, name, sizeof(name));
        line(display, row.x + 10, row.y + 5, name, 32);
        display.setCursor(row.x + 10, row.y + 18);
        display.printf("!%08lx", static_cast<unsigned long>(node));
    }
    if (firstPeer_ > 0) {
        Ui::button(display, Previous, "Q Prev");
    }
    if (firstPeer_ + VisiblePeers < peerCount_) {
        Ui::button(display, Next, "P Next");
    }
    Ui::button(display, SettingsBack, "Back");
    line(display, 12, 305, "W/S Choose   Enter Compose");
}

void MeshMenu::drawDetails(Adafruit_GFX& display) const
{
    const auto modem = MeshRadio::profile(draft_.preset);
    const auto& active = MeshRadio::settings();
    line(display, 12, 49, "EU_868 | public slot 1");
    const bool pending = draft_.preset != active.preset || draft_.externalAntenna != active.externalAntenna ||
                         draft_.power != active.power || draft_.boosted != active.boosted ||
                         draft_.ignoreMqtt != active.ignoreMqtt || draft_.enabled != active.enabled;
    line(display, 12, 64, pending ? "Preview of unsaved settings" : MeshRadio::status());
    display.drawRoundRect(12, 82, 216, 139, 4, GxEPD_BLACK);
    display.setCursor(21, 94);
    display.printf("Profile   %s", MeshRadio::channelName(draft_.preset));
    display.setCursor(21, 112);
    display.printf("Frequency %.3f MHz", modem.frequencyMHz);
    display.setCursor(21, 130);
    display.printf("Radio     %.0f kHz  SF%u  4/%u", modem.bandwidthKHz, modem.spreadingFactor, modem.codingRate);
    display.setCursor(21, 148);
    display.printf("Sync word 0x%02X  Preamble %u", modem.syncWord, modem.preambleSymbols);
    display.setCursor(21, 166);
    display.printf("Antenna   %s", draft_.externalAntenna ? "External" : "Internal");
    display.setCursor(21, 184);
    display.printf("TX power  %u dBm  RX boost %s", draft_.power, draft_.boosted ? "On" : "Off");
    display.setCursor(21, 202);
    display.printf("MQTT traffic  %s", draft_.ignoreMqtt ? "Ignored" : "Allowed");
    Ui::button(display, SettingsBack, "Back");
}

void MeshMenu::draw(Adafruit_GFX& display) const
{
    display.setTextSize(1);
    if (details_) {
        drawDetails(display);
    } else if (choosingPeer_) {
        drawPeers(display);
    } else if (editing()) {
        drawEditor(display);
    } else if (settings_) {
        drawSettings(display);
    } else {
        drawInbox(display);
    }
}

void MeshMenu::drawLock(Adafruit_GFX& display, bool saving)
{
    display.setTextSize(1);
    const auto& config = MeshRadio::settings();
    const auto* latest = config.lockPreview ? MeshRadio::message(0) : nullptr;
    if (latest) {
        display.drawRoundRect(12, 272, 216, 32, 4, GxEPD_BLACK);
        char sender[MeshPacket::MaxName + 1];
        MeshRadio::senderName(latest->from, sender, sizeof(sender));
        const bool longLabel = saving || latest->direct;
        line(display, 18, 275, latest->direct ? "Direct:" : saving ? "Last LoRa:" : "LoRa:", 10);
        line(display, longLabel ? 84 : 54, 275, sender, longLabel ? 22 : 27);
        lines(display, 18, 285, latest->direct ? "Unlock to read" : latest->text, 34, 2, 9);
    } else {
        display.setCursor(12, 277);
        display.printf("%s | LoRa %s", saving ? "Power saver" : "Normal",
                       saving ? "paused" : MeshRadio::status());
        line(display, 12, 291, "Space+L Hold lights");
    }
    line(display, 12, 308, "U Unlock    Space Lights");
    if (saving && latest) {
        line(display, 168, 308, "Power saver", 12);
    }
}

bool MeshMenu::takeRedraw()
{
    const bool pending = redraw_;
    redraw_ = false;
    return pending;
}
