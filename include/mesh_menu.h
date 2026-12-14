#pragma once

#include <Adafruit_GFX.h>

#include "keypad_layout.h"
#include "mesh_radio.h"
#include "secret_visibility.h"

class MeshMenu {
public:
    void open(bool settings);
    bool close();
    bool editing() const { return editor_ != Editor::None; }
    bool handleKey(Keypad::Key key, bool shifted);
    bool handleTap(int x, int y);
    void draw(Adafruit_GFX& display) const;
    void markVisibleRead() const;
    static void drawLock(Adafruit_GFX& display, bool saving);
    bool takeRedraw();
    int firstRowOnPage() const { return first_; }

private:
    enum class Editor : uint8_t { None, Name, ShortName, Message, Reaction, ChannelName, ChannelKey };
    enum Row : uint8_t { Enabled, Preset, Name, ShortName, Transmit, Hops, SendGap, Announce,
                         Power, Boost, Preview, Antenna, MqttFilter, FrequencySlot, PublicRelay, RadioDetails,
                         PrivateChannel, ChannelMute, RowCount };
    void select(int row);
    void adjust(int direction);
    void openEditor(Editor editor, const char* initial);
    void openPeers();
    void selectPeer(int offset);
    void composeDirect();
    void finishEditor();
    void startBroadcast();
    void toggleChannel();
    void channelSetupKey(char key);
    void drawChannelSetup(Adafruit_GFX& display) const;
    void muteKey(char key);
    void drawMuteSettings(Adafruit_GFX& display) const;
    void openMessageInfo();
    void printMessageInfo() const;
    const MeshRadio::Message& detailMessage() const;
    void drawMessageInfo(Adafruit_GFX& display) const;
    void startReaction();
    void cancelPicker();
    void insertEmoji(unsigned index);
    const MeshRadio::Message* visibleMessage() const;
    unsigned visibleCount() const;
    void drawEmojiPicker(Adafruit_GFX& display) const;
    void drawEditor(Adafruit_GFX& display) const;
    void drawSettings(Adafruit_GFX& display) const;
    void drawDetails(Adafruit_GFX& display) const;
    void drawInbox(Adafruit_GFX& display) const;
    void drawPeers(Adafruit_GFX& display) const;

    MeshRadio::Settings draft_{};
    Editor editor_ = Editor::None;
    bool settings_ = false;
    bool changed_ = false;
    bool redraw_ = false;
    bool details_ = false;
    bool choosingPeer_ = false;
    bool symbols_ = false;
    bool emojiPicker_ = false;
    bool sentView_ = false;
    bool channelSetup_ = false;
    bool muteSettings_ = false;
    bool messageInfo_ = false;
    bool confirmRemoval_ = false;
    unsigned emojiSelection_ = 0;
    MeshRadio::Message reactionTarget_{};
    MeshRadio::Message detailSnapshot_{};
    int row_ = 0;
    int first_ = 0;
    unsigned selected_ = 0;
    int peerSelection_ = 0;
    int firstPeer_ = 0;
    int peerCount_ = 0;
    uint32_t peerList_[MeshRadio::PeerCapacity]{};
    uint32_t recipient_ = MeshPacket::Broadcast;
    uint32_t sendChannel_ = 0;
    uint32_t draftChannel_ = 0;
    MeshCrypto::Key recipientKey_{};
    char channelName_[MeshChannel::MaxName + 1]{};
    SecretVisibility keyVisibility_;
    char text_[MeshPacket::MaxText + 1]{};
    char compose_[MeshPacket::MaxText + 1]{};
    const char* notice_ = "";
};
