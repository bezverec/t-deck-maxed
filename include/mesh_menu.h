#pragma once

#include <Adafruit_GFX.h>

#include "keypad_layout.h"
#include "mesh_radio.h"

class MeshMenu {
public:
    void open(bool settings);
    bool close();
    bool editing() const { return editor_ != Editor::None; }
    bool handleKey(Keypad::Key key, bool shifted);
    bool handleTap(int x, int y);
    void draw(Adafruit_GFX& display) const;
    static void drawLock(Adafruit_GFX& display, bool saving);
    bool takeRedraw();

private:
    enum class Editor : uint8_t { None, Name, ShortName, Message };
    enum Row : uint8_t { Enabled, Preset, Name, ShortName, Transmit, Hops, SendGap, Announce,
                         Power, Boost, Preview, Antenna, MqttFilter, RadioDetails, RowCount };
    void select(int row);
    void adjust(int direction);
    void openEditor(Editor editor, const char* initial);
    void finishEditor();
    void drawEditor(Adafruit_GFX& display) const;
    void drawSettings(Adafruit_GFX& display) const;
    void drawDetails(Adafruit_GFX& display) const;
    void drawInbox(Adafruit_GFX& display) const;

    MeshRadio::Settings draft_{};
    Editor editor_ = Editor::None;
    bool settings_ = false;
    bool changed_ = false;
    bool redraw_ = false;
    bool details_ = false;
    bool symbols_ = false;
    int row_ = 0;
    int first_ = 0;
    unsigned selected_ = 0;
    char text_[MeshPacket::MaxText + 1]{};
    char compose_[MeshPacket::MaxText + 1]{};
    const char* notice_ = "";
};
