#pragma once

#include <Adafruit_GFX.h>

#include "epub_reader.h"
#include "video_player.h"

class AudioMenu;

class FilesMenu {
public:
    enum class Action { Stay, Close, Export };
    explicit FilesMenu(AudioMenu& audio) : audio_(audio), video_(audio) {}
    VideoPlayer& video() { return video_; }
    void stopVideo(const char* notice);

    void open(bool videosOnly = false);
    void close();
    Action handleKey(char key);
    Action handleTap(int x, int y);
    void draw(Adafruit_GFX& display) const;
    void printStatus() const;
    bool takeRedraw();

private:
    static constexpr unsigned PageSize = 6;
    static constexpr size_t PathSize = 768;
    struct Entry {
        char name[256];
        bool folder;
    };

    void refresh(bool remount);
    void loadPage(unsigned first);
    void move(int direction);
    void activate();
    bool back();

    AudioMenu& audio_;
    VideoPlayer video_;
    EpubReader epub_;
    char folder_[PathSize];
    Entry entries_[PageSize];
    unsigned first_ = 0;
    unsigned count_ = 0;
    unsigned selected_ = 0;
    bool videosOnly_ = false;
    bool more_ = false;
    bool redraw_ = false;
    bool showPlayback_ = false;
    const char* notice_ = "";
};
