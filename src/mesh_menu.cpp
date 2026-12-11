#include "mesh_menu.h"

#include <ctype.h>

#include "mesh_text.h"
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
constexpr Ui::Rect EmojiButton{162, 214, 66, 27};
constexpr Ui::Rect RevealKey{152, 214, 76, 27};
constexpr Ui::Rect ChannelButton{12, 214, 100, 27};
constexpr Ui::Rect RemoveChannel{12, 199, 100, 30};
constexpr Ui::Rect EmojiPrevious{12, 201, 60, 30};
constexpr Ui::Rect EmojiNext{168, 201, 60, 30};
constexpr Ui::Rect NewerMessage{12, 210, 51, 30};
constexpr Ui::Rect MessageInfoButton{67, 210, 51, 30};
constexpr Ui::Rect ReactButton{122, 210, 51, 30};
constexpr Ui::Rect OlderMessage{177, 210, 51, 30};
constexpr Ui::Rect SentToggle{166, 42, 62, 22};
constexpr Ui::Rect MutePublic{12, 83, 216, 32};
constexpr Ui::Rect MutePrivate{12, 126, 216, 32};
constexpr unsigned EmojiColumns = 4;
constexpr unsigned EmojiPageSize = EmojiColumns * 2;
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

Ui::Rect emojiChoice(unsigned index)
{
    return {12 + static_cast<int>(index % EmojiColumns) * 55,
            85 + static_cast<int>(index / EmojiColumns) * 49, 51, 44};
}

void drawEmoji(Adafruit_GFX& display, const MeshText::Emoji& emoji, int x, int y, int scale = 1)
{
    for (int row = 0; row < 7; ++row) {
        for (int column = 0; column < 7; ++column) {
            if (emoji.rows[row] & (0x40 >> column)) {
                display.fillRect(x + column * scale, y + row * scale, scale, scale, GxEPD_BLACK);
            }
        }
    }
}

int glyphWidth(uint32_t code)
{
    if (code == 0xfe0f || code == 0xfe0e || code == 0x200d || (code >= 0x1f3fb && code <= 0x1f3ff)) return 0;
    return MeshText::emoji(code) ? 8 : 6;
}

const char* lineEnd(const char* at, int width, bool wrapWords)
{
    const char* lastSpace = nullptr;
    int used = 0;
    while (*at && *at != '\n' && *at != '\r') {
        const char* next = at;
        const auto code = MeshText::next(next);
        const int span = glyphWidth(code);
        if (used + span > width) return wrapWords && lastSpace ? lastSpace : at;
        if (code == ' ' && used >= width / 2) lastSpace = at;
        used += span;
        at = next;
    }
    return at;
}

void lines(Adafruit_GFX& display, int x, int y, const char* text, size_t width, int rows, int pitch)
{
    const int pixels = static_cast<int>(width) * 6;
    for (int row = 0; row < rows && *text; ++row) {
        const bool lastRow = row + 1 == rows;
        const char* end = lineEnd(text, pixels, !lastRow);
        const bool truncated = lastRow && *end;
        if (truncated) end = lineEnd(text, pixels - 18, false);
        int cursor = x;
        while (text < end) {
            const auto code = MeshText::next(text);
            const auto span = glyphWidth(code);
            if (!span) continue;
            if (const auto* icon = MeshText::emoji(code)) {
                drawEmoji(display, *icon, cursor, y);
            } else {
                display.setCursor(cursor, y);
                display.write(static_cast<uint8_t>(MeshText::ascii(code)));
            }
            cursor += span;
        }
        if (truncated) {
            line(display, cursor, y, "...");
            return;
        }
        while (*text == ' ') ++text;
        if (*text == '\r') ++text;
        if (*text == '\n') {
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
    emojiPicker_ = false;
    sentView_ = false;
    channelSetup_ = confirmRemoval_ = false;
    muteSettings_ = messageInfo_ = false;
    choosingPeer_ = false;
    row_ = first_ = 0;
    selected_ = 0;
    recipient_ = MeshPacket::Broadcast;
    notice_ = "";
    redraw_ = true;
}

bool MeshMenu::close()
{
    redraw_ |= keyVisibility_.hide();
    if (settings_ && changed_ && !MeshRadio::save(draft_)) {
        notice_ = "Could not save LoRa settings";
        redraw_ = true;
        return false;
    }
    if (editor_ == Editor::ChannelKey) memset(text_, 0, sizeof(text_));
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
    case Preset: {
        const int count = static_cast<int>(MeshRadio::Preset::Count);
        draft_.preset = static_cast<MeshRadio::Preset>((static_cast<int>(draft_.preset) + count + step) % count);
        if (draft_.frequencySlot > MeshRadio::slotCount(draft_.preset)) draft_.frequencySlot = 0;
        break;
    }
    case Name: openEditor(Editor::Name, draft_.name); return;
    case ShortName: openEditor(Editor::ShortName, draft_.shortName); return;
    case Transmit: setToggle(draft_.transmit); break;
    case Hops: draft_.hops = (draft_.hops + 8 + step) % 8; break;
    case SendGap: draft_.minSendSeconds = stepValue(draft_.minSendSeconds, step, Gaps); break;
    case Announce: draft_.announceMinutes = stepValue(draft_.announceMinutes, step, Announcements); break;
    case Power: draft_.power = stepValue(draft_.power, step, PowerLevels); break;
    case Boost: setToggle(draft_.boosted); break;
    case FrequencySlot: {
        const int choices = MeshRadio::slotCount(draft_.preset) + 1;
        draft_.frequencySlot = (draft_.frequencySlot + choices + step) % choices;
        break;
    }
    case PublicRelay: setToggle(draft_.publicRelay); break;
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
    case PrivateChannel:
        channelSetup_ = redraw_ = true;
        notice_ = "";
        Serial.println("Mesh | Private settings opened");
        return;
    case ChannelMute:
        muteSettings_ = redraw_ = true;
        notice_ = "";
        Serial.println("Mesh | Channel mute opened");
        return;
    }
    changed_ = redraw_ = true;
}

void MeshMenu::openEditor(Editor editor, const char* initial)
{
    keyVisibility_.hide();
    editor_ = editor;
    strlcpy(text_, initial, sizeof(text_));
    emojiPicker_ = false;
    symbols_ = false;
    notice_ = "";
    redraw_ = true;
}

void MeshMenu::startBroadcast()
{
    recipient_ = MeshPacket::Broadcast;
    sendChannel_ = draftChannel_;
    if (sendChannel_ && sendChannel_ != MeshRadio::secondary().token) {
        compose_[0] = '\0';
        sendChannel_ = draftChannel_ = 0;
    }
    openEditor(Editor::Message, compose_);
}

void MeshMenu::toggleChannel()
{
    const uint32_t token = MeshRadio::secondary().token;
    if (!token || recipient_ != MeshPacket::Broadcast) return;
    sendChannel_ = sendChannel_ ? 0 : token;
    notice_ = "";
    redraw_ = true;
    Serial.println(sendChannel_ ? "Mesh | Compose | Private" : "Mesh | Compose | Public");
}

void MeshMenu::channelSetupKey(char key)
{
    if (key == Keypad::Delete || key == 27) {
        if (confirmRemoval_) confirmRemoval_ = false;
        else channelSetup_ = false;
        notice_ = "";
    } else if (confirmRemoval_) {
        if (key == Keypad::Enter) {
            if (MeshRadio::removeSecondary()) {
                confirmRemoval_ = false;
                notice_ = "Private channel removed";
            } else {
                notice_ = "Could not remove private channel";
            }
        }
    } else if (key == 'c' || key == Keypad::Enter) {
        openEditor(Editor::ChannelName, MeshRadio::secondary().name);
    } else if (key == 'r' && MeshRadio::secondary().token) {
        confirmRemoval_ = true;
        notice_ = "";
    }
    redraw_ = true;
}

void MeshMenu::muteKey(char key)
{
    if (key == Keypad::Delete || key == 27) {
        muteSettings_ = false;
        notice_ = "";
    } else if (key == 'p' || key == 's') {
        const bool secondary = key == 's';
        const bool next = !MeshRadio::channelMuted(secondary);
        if (MeshRadio::setChannelMuted(secondary, next)) {
            notice_ = next ? "Channel muted" : "Channel alerts enabled";
            Serial.printf("Mesh mute | %s set %s\n", secondary ? "Private" : "Public", next ? "On" : "Off");
        } else {
            notice_ = "Could not save channel mute";
        }
    }
    redraw_ = true;
}

void MeshMenu::insertEmoji(unsigned index)
{
    if (index >= MeshText::EmojiCount) return;
    const char* emoji = MeshText::Emojis[index].utf8;
    if (editor_ == Editor::Reaction) {
        notice_ = MeshRadio::queueReaction(reactionTarget_, emoji);
        if (!notice_) cancelPicker();
        redraw_ = true;
        return;
    }
    const size_t length = strlen(text_);
    if (length + strlen(emoji) > MeshPacket::MaxText) {
        notice_ = "Message is full";
    } else {
        strlcpy(text_ + length, emoji, sizeof(text_) - length);
        notice_ = "";
    }
    emojiPicker_ = false;
    redraw_ = true;
}

const MeshRadio::Message* MeshMenu::visibleMessage() const
{
    return sentView_ ? MeshRadio::sentMessage(selected_) : MeshRadio::message(selected_);
}

unsigned MeshMenu::visibleCount() const
{
    return sentView_ ? MeshRadio::sentMessageCount() : MeshRadio::messageCount();
}

void MeshMenu::openMessageInfo()
{
    if (const auto* item = visibleMessage()) {
        detailSnapshot_ = *item;
        messageInfo_ = true;
        printMessageInfo();
        redraw_ = true;
    } else {
        Serial.println("Mesh | No message detail");
    }
}

const MeshRadio::Message& MeshMenu::detailMessage() const
{
    if (sentView_) {
        for (unsigned i = 0; i < MeshRadio::sentMessageCount(); ++i) {
            const auto* item = MeshRadio::sentMessage(i);
            if (item->packetId == detailSnapshot_.packetId) return *item;
        }
    }
    return detailSnapshot_;
}

void MeshMenu::printMessageInfo() const
{
    const auto& item = detailMessage();
    const auto& signal = item.signal;
    Serial.printf("Mesh detail | %s | %s | RSSI: ", sentView_ ? "Sent" : "Inbox", MeshRadio::deliveryLabel(item.delivery));
    if (signal.available) Serial.printf("%d dBm", signal.rssi);
    else Serial.print("--");
    Serial.print(" | SNR: ");
    if (signal.snrQuarter != MeshRadio::Signal::UnknownSnr) Serial.printf("%+.2f dB", signal.snrQuarter / 4.0);
    else Serial.print("--");
    Serial.print(" | Hops: ");
    if (signal.hops != MeshRadio::Signal::UnknownHops) Serial.printf("%u\n", static_cast<unsigned>(signal.hops));
    else Serial.println("--");
}

void MeshMenu::startReaction()
{
    const auto* item = visibleMessage();
    if (sentView_ || !item || !MeshRadio::canReact(*item)) {
        notice_ = "Reaction unavailable for message";
    } else {
        reactionTarget_ = *item;
        openEditor(Editor::Reaction, "");
        emojiSelection_ = 0;
        emojiPicker_ = true;
    }
    redraw_ = true;
}

void MeshMenu::cancelPicker()
{
    emojiPicker_ = false;
    if (editor_ == Editor::Reaction) {
        editor_ = Editor::None;
        notice_ = "";
    }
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
    if (editor_ == Editor::ChannelKey) keyVisibility_.hide();
    size_t length = strlen(text_);
    while (length && text_[length - 1] == ' ') {
        text_[--length] = '\0';
    }
    if (!length) {
        notice_ = "Enter text first";
    } else if (editor_ == Editor::ChannelName) {
        if (!MeshChannel::validName(text_)) {
            notice_ = "Use 1-11 chars, avoid reserved names";
        } else {
            strlcpy(channelName_, text_, sizeof(channelName_));
            openEditor(Editor::ChannelKey, "");
        }
    } else if (editor_ == Editor::ChannelKey) {
        MeshPacket::GroupKey key;
        if (!MeshChannel::parseKey(text_, key)) {
            notice_ = "Use a 16 or 32 byte private key";
        } else if (!MeshRadio::saveSecondary(channelName_, key)) {
            notice_ = "Could not save private channel";
        } else {
            memset(text_, 0, sizeof(text_));
            editor_ = Editor::None;
            notice_ = "Private channel saved";
        }
        memset(&key, 0, sizeof(key));
    } else if (editor_ == Editor::Message) {
        const bool direct = recipient_ != MeshPacket::Broadcast;
        notice_ = direct ? MeshRadio::queueDirect(recipient_, recipientKey_, text_) :
                           MeshRadio::queueText(text_, sendChannel_);
        if (!notice_) {
            if (!direct) {
                compose_[0] = '\0';
                draftChannel_ = 0;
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
    if (messageInfo_) {
        if (ch == Keypad::Enter || ch == Keypad::Delete || ch == 27) {
            messageInfo_ = false;
            redraw_ = true;
        } else if (ch == '?') {
            printMessageInfo();
        }
        return false;
    }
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
        if (emojiPicker_) {
            if (ch == Keypad::Enter) insertEmoji(emojiSelection_);
            else if (ch == Keypad::Delete || ch == Keypad::Sym) cancelPicker();
            else if (ch == 'a' || ch == 'd' || ch == 'w' || ch == 's' || ch == 'q' || ch == 'p') {
                const int step = ch == 'a' ? -1 : ch == 'd' ? 1 :
                                 ch == 'w' ? -static_cast<int>(EmojiColumns) :
                                 ch == 's' ? static_cast<int>(EmojiColumns) :
                                 ch == 'q' ? -static_cast<int>(EmojiPageSize) : static_cast<int>(EmojiPageSize);
                const int count = MeshText::EmojiCount;
                emojiSelection_ = (static_cast<int>(emojiSelection_) + count + step) % count;
            }
            redraw_ = true;
            return false;
        }
        const size_t length = strlen(text_);
        const size_t limit = editor_ == Editor::Name ? MeshPacket::MaxName :
                             editor_ == Editor::ShortName ? MeshPacket::MaxCallsign :
                             editor_ == Editor::ChannelName ? MeshChannel::MaxName :
                             editor_ == Editor::ChannelKey ? MeshChannel::MaxKeyInput : MeshPacket::MaxText;
        if (ch == Keypad::Enter) {
            finishEditor();
        } else if ((ch == Keypad::Delete && shifted) || ch == 27) {
            if (editor_ == Editor::Message && recipient_ == MeshPacket::Broadcast) {
                strlcpy(compose_, text_, sizeof(compose_));
                draftChannel_ = sendChannel_;
            }
            memset(text_, 0, sizeof(text_));
            editor_ = Editor::None;
            notice_ = "";
            keyVisibility_.hide();
        } else if (ch == Keypad::Delete) {
            MeshText::eraseLast(text_);
            keyVisibility_.hideLast();
        } else if (ch == Keypad::Sym && editor_ == Editor::Message) {
            emojiPicker_ = true;
            emojiSelection_ = 0;
        } else if (ch == Keypad::Mic && editor_ == Editor::Message) {
            toggleChannel();
        } else if (ch == Keypad::Mic && editor_ == Editor::ChannelKey) {
            keyVisibility_.toggle();
        } else if (ch == Keypad::Alt || ch == Keypad::Sym) {
            symbols_ = !symbols_;
        } else {
            const char input = symbols_ ? key.symbol : shifted ? toupper(static_cast<unsigned char>(ch)) : ch;
            if (input >= ' ' && input <= '~' && length < limit && (length || input != ' ')) {
                text_[length] = input;
                text_[length + 1] = '\0';
                if (editor_ == Editor::ChannelKey) keyVisibility_.typed(millis());
            }
        }
        redraw_ = true;
        return false;
    }

    if (channelSetup_) {
        channelSetupKey(ch);
        return false;
    }
    if (muteSettings_) {
        muteKey(ch);
        return false;
    }
    if (ch == Keypad::Delete) {
        return true;
    }
    if (settings_) {
        if (ch == 'c') {
            select(PrivateChannel);
            adjust(0);
        } else if (ch == 'm') {
            select(ChannelMute);
            adjust(0);
        } else if (ch == 'q' && first_ > 0) {
            select(first_ - 1);
        } else if (ch == 'p' && first_ + VisibleRows < RowCount) {
            select(first_ + VisibleRows);
        } else if (ch == 'w' || ch == 's') {
            select(row_ + (ch == 's' ? 1 : -1));
        } else if (ch == Keypad::Enter || ch == 'a' || ch == 'd') {
            adjust(ch == 'a' ? -1 : ch == 'd' ? 1 : 0);
        }
    } else if (ch == 'n' || ch == Keypad::Enter) {
        startBroadcast();
    } else if (ch == 'd') {
        openPeers();
    } else if (ch == 'i') {
        notice_ = MeshRadio::queueNodeInfo();
        redraw_ = true;
    } else if (ch == 'r') {
        startReaction();
    } else if (ch == 't') {
        openMessageInfo();
    } else if (ch == 'v') {
        sentView_ = !sentView_;
        selected_ = 0;
        notice_ = "";
        redraw_ = true;
    } else if (ch == 'w' || ch == 's' || ch == 'q' || ch == 'p') {
        const int oldest = max(0, static_cast<int>(visibleCount()) - 1);
        selected_ = constrain(static_cast<int>(selected_) + (ch == 's' || ch == 'p' ? 1 : -1), 0, oldest);
        redraw_ = true;
    }
    return false;
}

bool MeshMenu::handleTap(int x, int y)
{
    if (messageInfo_) {
        if (Back.contains(x, y)) handleKey({Keypad::Delete, 0, 0}, false);
        return false;
    }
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
        if (emojiPicker_) {
            if (Back.contains(x, y)) cancelPicker();
            else if (Accept.contains(x, y)) insertEmoji(emojiSelection_);
            else if (EmojiPrevious.contains(x, y) || EmojiNext.contains(x, y)) {
                handleKey({EmojiPrevious.contains(x, y) ? 'q' : 'p', 0, 0}, false);
            } else {
                const unsigned first = emojiSelection_ / EmojiPageSize * EmojiPageSize;
                for (unsigned index = first; index < first + EmojiPageSize && index < MeshText::EmojiCount; ++index) {
                    if (emojiChoice(index - first).contains(x, y)) {
                        if (editor_ == Editor::Reaction) emojiSelection_ = index;
                        else insertEmoji(index);
                        break;
                    }
                }
            }
            redraw_ = true;
        } else if (editor_ == Editor::Message && EmojiButton.contains(x, y)) {
            handleKey({Keypad::Sym, 0, 0}, false);
        } else if (editor_ == Editor::Message && ChannelButton.contains(x, y)) {
            toggleChannel();
        } else if (editor_ == Editor::ChannelKey && RevealKey.contains(x, y)) {
            handleKey({Keypad::Mic, 0, 0}, false);
        } else if (Back.contains(x, y)) {
            handleKey({Keypad::Delete, Keypad::Delete, Keypad::Delete}, true);
        } else if (Accept.contains(x, y)) {
            finishEditor();
        }
        return false;
    }
    if (channelSetup_) {
        if (Back.contains(x, y)) channelSetupKey(Keypad::Delete);
        else if (Accept.contains(x, y)) channelSetupKey(Keypad::Enter);
        else if (RemoveChannel.contains(x, y)) channelSetupKey('r');
        return false;
    }
    if (muteSettings_) {
        if (MutePublic.contains(x, y)) muteKey('p');
        else if (MutePrivate.contains(x, y)) muteKey('s');
        else if (Back.contains(x, y)) muteKey(Keypad::Delete);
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
                if (first_ + slot < RowCount && row.contains(x, y)) {
                    select(first_ + slot);
                    adjust(reduceButton(row).contains(x, y) ? -1 : raiseButton(row).contains(x, y) ? 1 : 0);
                    break;
                }
            }
        }
    } else if (Compose.contains(x, y)) {
        startBroadcast();
    } else if (Direct.contains(x, y)) {
        openPeers();
    } else if (AnnounceName.contains(x, y)) {
        notice_ = MeshRadio::queueNodeInfo();
        redraw_ = true;
    } else if (SentToggle.contains(x, y)) {
        handleKey({'v', 0, 0}, false);
    } else if (MessageInfoButton.contains(x, y)) {
        openMessageInfo();
    } else if (ReactButton.contains(x, y)) {
        startReaction();
    } else if (NewerMessage.contains(x, y)) {
        handleKey({'w', 'w', 'w'}, false);
    } else if (OlderMessage.contains(x, y)) {
        handleKey({'s', 's', 's'}, false);
    }
    return false;
}

void MeshMenu::drawEmojiPicker(Adafruit_GFX& display) const
{
    const bool reacting = editor_ == Editor::Reaction;
    line(display, 12, 47, reacting ? reactionTarget_.channelToken ? "React on private channel" :
                                      "React to message" : "Choose an emoji");
    if (reacting) {
        char name[MeshPacket::MaxName + 1];
        MeshRadio::senderName(reactionTarget_.from, name, sizeof(name));
        line(display, 12, 63, name);
    }
    const unsigned first = emojiSelection_ / EmojiPageSize * EmojiPageSize;
    for (unsigned index = first; index < first + EmojiPageSize && index < MeshText::EmojiCount; ++index) {
        const auto cell = emojiChoice(index - first);
        const auto& emoji = MeshText::Emojis[index];
        display.drawRect(cell.x, cell.y, cell.width, cell.height, GxEPD_BLACK);
        if (index == emojiSelection_) {
            display.drawRect(cell.x + 2, cell.y + 2, cell.width - 4, cell.height - 4, GxEPD_BLACK);
        }
        drawEmoji(display, emoji, cell.x + (cell.width - 21) / 2, cell.y + 7, 3);
        line(display, cell.x + (cell.width - static_cast<int>(strlen(emoji.label)) * 6) / 2,
             cell.y + 31, emoji.label);
    }
    Ui::button(display, EmojiPrevious, "Q Prev");
    Ui::button(display, EmojiNext, "P Next");
    display.setCursor(106, 213);
    display.printf("%u/%u", first / EmojiPageSize + 1,
                   static_cast<unsigned>((MeshText::EmojiCount + EmojiPageSize - 1) / EmojiPageSize));
    Ui::button(display, Back, "Back");
    Ui::button(display, Accept, reacting ? "Send reaction" : "Insert emoji");
    if (notice_ && notice_[0]) line(display, 12, 289, notice_);
    line(display, 12, 305, "A/D Choose    Q/P Page");
}

void MeshMenu::drawEditor(Adafruit_GFX& display) const
{
    if (emojiPicker_) {
        drawEmojiPicker(display);
        return;
    }
    const bool composing = editor_ == Editor::Message;
    const bool key = editor_ == Editor::ChannelKey;
    const bool channelName = editor_ == Editor::ChannelName;
    const bool canSwitch = composing && recipient_ == MeshPacket::Broadcast && MeshRadio::secondary().token;
    if (composing && recipient_ != MeshPacket::Broadcast) {
        char name[MeshPacket::MaxName + 1];
        MeshRadio::senderName(recipient_, name, sizeof(name));
        display.setCursor(12, 53);
        display.printf("Encrypted DM: %.21s", name);
    } else if (composing && sendChannel_) {
        display.setCursor(12, 53);
        display.printf("Private: %.11s", MeshRadio::secondary().name);
    } else {
        line(display, 12, 53, composing ? "Public channel message" : key ? "Private channel key" :
                              channelName ? "Private channel name (1-11 chars)" :
                              editor_ == Editor::ShortName ? "Short name (up to 4 chars)" : "Device name");
    }
    display.drawRoundRect(12, 75, 216, 132, 4, GxEPD_BLACK);
    if (key) {
        const unsigned length = strlen(text_);
        for (unsigned i = 0; i < length; ++i) {
            if (i % 32 == 0) display.setCursor(19, 88 + (i / 32) * 15);
            display.write(keyVisibility_.reveals(i + 1 == length) ? text_[i] : '*');
        }
        display.setCursor(19, 129);
        display.printf("%u characters", length);
        line(display, 19, 154, "Base64 or hex, AES-128/256");
        line(display, 19, 170, "Use your group's shared key");
    } else {
        lines(display, 19, 88, text_, 33, 7, 15);
    }
    if (canSwitch) {
        Ui::button(display, ChannelButton, "Mic Channel");
        line(display, 118, 223, symbols_ ? "Sym" : "Text");
    } else {
        line(display, 12, 223, symbols_ ? "Symbols mode" : "Type on keyboard");
    }
    if (composing) Ui::button(display, EmojiButton, "Sym Emoji");
    if (key) Ui::button(display, RevealKey, keyVisibility_.showingAll() ? "Hide" : "Show");
    Ui::button(display, Back, "Cancel");
    Ui::button(display, Accept, composing ? "Send" : key ? "Save channel" : channelName ? "Next" : "Use name");
    if (notice_ && notice_[0]) line(display, 12, 289, notice_);
    line(display, 12, 305, key ? "Alt Symbols   Mic Show/Hide" : "Alt Symbols   Shift+Del Cancel");
}

void MeshMenu::drawChannelSetup(Adafruit_GFX& display) const
{
    const auto& channel = MeshRadio::secondary();
    line(display, 12, 49, "Private secondary channel");
    if (confirmRemoval_) {
        line(display, 12, 78, "Remove this private channel?");
        line(display, 12, 100, channel.name);
        line(display, 12, 133, "Previously received texts stay.");
    } else {
        line(display, 12, 78, channel.token ? channel.name : "Off");
        line(display, 12, 107, "Use the same name and key.");
        line(display, 12, 124, "Match modem preset and RF slot.");
        line(display, 12, 141, "Meshtastic Use AEAD must be Off.");
        if (channel.token) Ui::button(display, RemoveChannel, "R Remove");
    }
    Ui::button(display, Back, "Back");
    Ui::button(display, Accept, confirmRemoval_ ? "Remove" : "C Configure");
    if (notice_ && notice_[0]) line(display, 12, 289, notice_);
}

void MeshMenu::drawMuteSettings(Adafruit_GFX& display) const
{
    line(display, 12, 49, "Channel mute");
    Ui::button(display, MutePublic, MeshRadio::channelMuted(false) ? "P Public    Muted" : "P Public    Alerts on");
    Ui::button(display, MutePrivate, MeshRadio::channelMuted(true) ? "S Private   Muted" : "S Private   Alerts on");
    line(display, 12, 178, "Messages stay in the inbox.");
    Ui::button(display, Back, "Back");
    if (*notice_) line(display, 12, 289, notice_);
}

void MeshMenu::drawMessageInfo(Adafruit_GFX& display) const
{
    const auto& item = detailMessage();
    const auto& signal = item.signal;
    line(display, 12, 49, "Message detail");
    display.setCursor(12, 71);
    display.printf("%s | %s", sentView_ ? "Sent" : "Inbox",
                   item.direct ? "Direct" : item.channelToken ? "Private" : "Public");
    line(display, 12, 100, "Delivery");
    line(display, 12, 116, MeshRadio::deliveryLabel(item.delivery));
    display.setCursor(12, 149);
    if (signal.available) display.printf("RSSI    %d dBm", signal.rssi);
    else display.print("RSSI    --");
    display.setCursor(12, 165);
    if (signal.snrQuarter != MeshRadio::Signal::UnknownSnr) display.printf("SNR     %+.2f dB", signal.snrQuarter / 4.0);
    else display.print("SNR     --");
    display.setCursor(12, 181);
    if (signal.hops != MeshRadio::Signal::UnknownHops) {
        display.printf("Hops    %u relays", static_cast<unsigned>(signal.hops));
    } else {
        display.print("Hops    --");
    }
    if (signal.available) {
        line(display, 12, 209, sentView_ ? item.delivery == MeshRadio::Delivery::Relayed ? "Measured on relay echo" :
                                          "Measured on peer reply" : "Measured at this receiver");
    }
    Ui::button(display, Back, "Back");
}

void MeshMenu::drawSettings(Adafruit_GFX& display) const
{
    constexpr const char* Labels[] = {"LoRa radio", "Modem preset", "Device name", "Short name", "Transmit",
                                      "Hop limit", "Min. TX gap", "Announce name", "TX power", "Boost RX gain",
                                      "Lock preview", "Antenna", "Ignore MQTT", "Frequency slot", "Public relay", "Radio details",
                                      "Private channel", "Channel mute"};
    const String values[] = {draft_.enabled ? "On" : "Off", MeshRadio::channelName(draft_.preset),
                            draft_.name, draft_.shortName, draft_.transmit ? "On" : "Off",
                            String(draft_.hops), String(draft_.minSendSeconds) + " s",
                            draft_.announceMinutes ? String(draft_.announceMinutes) + " min" : "Off",
                            String(draft_.power) + " dBm", draft_.boosted ? "On" : "Off",
                            draft_.lockPreview ? "Show" : "Hide", draft_.externalAntenna ? "Ext." : "Int.",
                            draft_.ignoreMqtt ? "On" : "Off",
                            draft_.frequencySlot ? String(draft_.frequencySlot) : String("Auto"),
                            draft_.publicRelay ? "On" : "Off", "Open",
                            MeshRadio::secondary().token ? MeshRadio::secondary().name : "Off", "Open"};
    line(display, 12, 45, "EU_868   869.525 MHz");
    for (int slot = 0; slot < VisibleRows && first_ + slot < RowCount; ++slot) {
        const int index = first_ + slot;
        const auto row = settingRow(slot);
        display.drawRect(row.x, row.y, row.width, row.height, GxEPD_BLACK);
        if (index == row_) {
            display.fillRect(row.x + 1, row.y + 1, 4, row.height - 2, GxEPD_BLACK);
        }
        const int y = row.y + 9;
        line(display, row.x + 11, y, Labels[index]);
        if (index == Name || index == ShortName || index == Preset || index == RadioDetails ||
            index == PrivateChannel || index == ChannelMute) {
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
    char heading[26];
    snprintf(heading, sizeof(heading), "%s | %s", MeshRadio::channelName(MeshRadio::settings().preset), MeshRadio::status());
    line(display, 12, 48, heading);
    Ui::button(display, SentToggle, sentView_ ? "V Inbox" : "V Sent");
    display.drawRoundRect(12, 70, 216, 136, 4, GxEPD_BLACK);
    if (const auto* item = visibleMessage()) {
        char sender[MeshPacket::MaxName + 1];
        if (sentView_ && !item->direct) {
            line(display, 19, 81, item->channelToken ? "Sent to private channel" : "Sent to public channel");
        } else {
            MeshRadio::senderName(sentView_ ? item->peer : item->from, sender, sizeof(sender));
            display.setCursor(19, 81);
            display.printf("%s%.29s", sentView_ ? "To: " : "", sender);
        }
        display.setCursor(19, 94);
        const char* type = item->reaction ? "Reaction" : item->encrypted ? "Encrypted DM" :
                           item->direct ? "Channel DM" : MeshRadio::channelName(item->preset);
        if (item->channelToken) {
            const auto& channel = MeshRadio::secondary();
            display.printf("Priv %.11s", channel.token == item->channelToken ? channel.name : "(old)");
        } else {
            display.print(type);
        }
        if (!sentView_) display.printf("  %d dBm", item->signal.rssi);
        display.printf("  %u/%u", selected_ + 1, visibleCount());
        uint32_t glyphs[8];
        const unsigned glyphCapacity = sizeof(glyphs) / sizeof(*glyphs);
        const unsigned reactions = MeshRadio::reactionGlyphs(*item, glyphs, glyphCapacity);
        lines(display, 19, 115, item->text, 33, 7, 11);
        if (reactions) {
            line(display, 19, 194, "Reactions");
            int x = 81;
            for (unsigned index = 0; index < reactions && index < glyphCapacity; ++index, x += 12) {
                if (const auto* glyph = MeshText::emoji(glyphs[index])) drawEmoji(display, *glyph, x, 194);
                else line(display, x, 194, "?");
            }
            if (reactions > glyphCapacity) {
                display.setCursor(x, 194);
                display.printf("+%u", reactions - glyphCapacity);
            }
        }
        Ui::button(display, MessageInfoButton, "T Info");
        if (!sentView_ && MeshRadio::canReact(*item)) Ui::button(display, ReactButton, "R React");
    } else {
        line(display, 19, 91, sentView_ ? "No recent sent messages" : "No received messages");
    }
    if (selected_ > 0) {
        Ui::button(display, NewerMessage, "Q Prev");
    }
    if (selected_ + 1 < visibleCount()) {
        Ui::button(display, OlderMessage, "P Next");
    }
    Ui::button(display, Compose, "N Write");
    Ui::button(display, Direct, "D Direct");
    Ui::button(display, AnnounceName, "I NodeInfo");
    line(display, 12, 293, notice_ && notice_[0] ? notice_ : MeshRadio::sendStatus());
    line(display, 12, 307, "W/S Browse   Enter Write");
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
    const auto modem = MeshRadio::profile(draft_.preset, draft_.frequencySlot);
    const auto& active = MeshRadio::settings();
    display.setCursor(12, 49);
    display.printf("EU_868 | Slot %u (%s)", modem.slot, draft_.frequencySlot ? "fixed" : "auto");
    const bool pending = draft_.preset != active.preset || draft_.externalAntenna != active.externalAntenna ||
                         draft_.power != active.power || draft_.boosted != active.boosted ||
                         draft_.ignoreMqtt != active.ignoreMqtt || draft_.enabled != active.enabled ||
                         draft_.frequencySlot != active.frequencySlot || draft_.publicRelay != active.publicRelay ||
                         draft_.transmit != active.transmit;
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

void MeshMenu::markVisibleRead() const
{
    if (!sentView_ && !settings_ && !details_ && !messageInfo_ && !choosingPeer_ && !editing()) MeshRadio::markRead(selected_);
}

void MeshMenu::draw(Adafruit_GFX& display) const
{
    display.setTextSize(1);
    if (messageInfo_) {
        drawMessageInfo(display);
    } else if (details_) {
        drawDetails(display);
    } else if (choosingPeer_) {
        drawPeers(display);
    } else if (editing()) {
        drawEditor(display);
    } else if (channelSetup_) {
        drawChannelSetup(display);
    } else if (muteSettings_) {
        drawMuteSettings(display);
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
    const MeshRadio::Message* latest = nullptr;
    if (config.lockPreview) {
        for (unsigned i = 0; i < MeshRadio::messageCount(); ++i) {
            const auto* message = MeshRadio::message(i);
            if (MeshRadio::alertsFor(*message)) {
                latest = message;
                break;
            }
        }
    }
    if (latest) {
        display.drawRoundRect(12, 272, 216, 32, 4, GxEPD_BLACK);
        if (latest->channelToken) {
            line(display, 18, 275, "Private LoRa message");
            line(display, 18, 285, "Unlock to read");
        } else {
            char sender[MeshPacket::MaxName + 1];
            MeshRadio::senderName(latest->from, sender, sizeof(sender));
            const bool longLabel = saving || latest->direct;
            line(display, 18, 275, latest->direct ? "Direct:" : saving ? "Last LoRa:" : "LoRa:", 10);
            line(display, longLabel ? 84 : 54, 275, sender, longLabel ? 22 : 27);
            lines(display, 18, 285, latest->direct ? "Unlock to read" : latest->text, 34, 2, 9);
        }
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
    if (editor_ == Editor::ChannelKey) redraw_ |= keyVisibility_.update(millis());
    const bool pending = redraw_;
    redraw_ = false;
    return pending;
}
