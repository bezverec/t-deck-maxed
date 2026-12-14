#include "files_menu.h"

#include <Arduino.h>
#include <dirent.h>
#include <errno.h>
#include <strings.h>

#include "audio_menu.h"
#include "card_recordings.h"
#include "keypad_layout.h"
#include "ui_layout.h"

namespace {
constexpr Ui::Rect Back{12, 253, 48, 34};
constexpr Ui::Rect Prev{68, 253, 48, 34};
constexpr Ui::Rect Next{124, 253, 48, 34};
constexpr Ui::Rect Rescan{180, 253, 48, 34};
constexpr Ui::Rect Export{135, 291, 93, 26};

Ui::Rect fileRow(unsigned index)
{
    return {12, 70 + static_cast<int>(index) * 29, 216, 26};
}

bool hasExtension(const char* name, const char* extension)
{
    const char* suffix = strrchr(name, '.');
    return suffix && suffix != name && strcasecmp(suffix, extension) == 0;
}

void printName(Adafruit_GFX& display, const char* name, size_t width, bool showTail = false)
{
    const size_t length = strlen(name);
    if (showTail && length > width) {
        display.print("...");
        name += length - width + 3;
    }
    const size_t count = length <= width ? length : width - 3;
    for (size_t i = 0; i < count; ++i) {
        const unsigned char ch = name[i];
        display.write(ch >= ' ' && ch <= '~' ? ch : '?');
    }
    if (!showTail && length > width) {
        display.print("...");
    }
}
}

void FilesMenu::open(bool videosOnly)
{
    videosOnly_ = videosOnly;
    audio_.updateStorage();
    refresh(false);
    printStatus();
}

void FilesMenu::close()
{
    video_.close();
    epub_.close();
    audio_.stopWav();
}

void FilesMenu::stopVideo(const char* notice)
{
    video_.close();
    notice_ = notice;
    Serial.printf("Video | %s\n", notice);
    redraw_ = true;
}

void FilesMenu::refresh(bool remount)
{
    CardRecordings::mount(remount);
    strlcpy(folder_, CardRecordings::MountPath, sizeof(folder_));
    loadPage(0);
}

void FilesMenu::loadPage(unsigned first)
{
    redraw_ = true;
    showPlayback_ = false;
    notice_ = "";
    count_ = selected_ = 0;
    more_ = false;
    first_ = first;
    if (!CardRecordings::mounted()) {
        notice_ = "Insert a microSD card and rescan.";
        return;
    }

    DIR* directory = opendir(folder_);
    if (!directory) {
        notice_ = "Could not open folder. Try Rescan.";
        return;
    }
    unsigned skipped = 0;
    for (;;) {
        errno = 0;
        const dirent* item = readdir(directory);
        if (!item) {
            if (errno) {
                notice_ = "Could not read folder. Try Rescan.";
                count_ = 0;
            }
            break;
        }
        if (strcmp(item->d_name, ".") == 0 || strcmp(item->d_name, "..") == 0) {
            continue;
        }
        if (videosOnly_ && item->d_type != DT_DIR && !hasExtension(item->d_name, ".tmv")) continue;
        if (skipped < first) {
            ++skipped;
            continue;
        }
        if (count_ == PageSize) {
            more_ = true;
            break;
        }
        Entry& entry = entries_[count_++];
        strlcpy(entry.name, item->d_name, sizeof(entry.name));
        entry.folder = item->d_type == DT_DIR;
    }
    closedir(directory);
}

void FilesMenu::move(int direction)
{
    if (!count_) {
        return;
    }
    if (direction < 0 && selected_ == 0) {
        if (first_) {
            loadPage(first_ - PageSize);
            selected_ = count_ ? count_ - 1 : 0;
        }
    } else if (direction > 0 && selected_ + 1 == count_) {
        if (more_) {
            loadPage(first_ + PageSize);
        }
    } else {
        selected_ += direction;
        redraw_ = true;
        showPlayback_ = false;
        notice_ = "";
    }
}

void FilesMenu::activate()
{
    if (audio_.playingWav()) {
        audio_.stopWav();
        return;
    }
    if (!count_) {
        if (!CardRecordings::mounted()) {
            refresh(true);
        }
        return;
    }
    redraw_ = true;
    showPlayback_ = false;
    const Entry& entry = entries_[selected_];
    const bool book = hasExtension(entry.name, ".epub");
    const bool video = hasExtension(entry.name, ".tmv");
    if (!entry.folder && !book && !video && !hasExtension(entry.name, ".wav")) {
        notice_ = "Choose a WAV, EPUB or TMV file.";
        return;
    }
    char path[PathSize];
    const int length = snprintf(path, sizeof(path), "%s/%s", folder_, entry.name);
    if (length < 0 || static_cast<size_t>(length) >= sizeof(path)) {
        notice_ = "Path is too long.";
        return;
    }
    if (entry.folder) {
        strlcpy(folder_, path, sizeof(folder_));
        loadPage(0);
    } else if (video) {
        notice_ = video_.open(path);
        if (*notice_) Serial.printf("Video | %s\n", notice_);
    } else if (book) {
        const auto result = epub_.open(path);
        notice_ = Epub::message(result);
        if (epub_.active()) epub_.printStatus();
    } else {
        showPlayback_ = true;
        audio_.playWav(path);
    }
}

bool FilesMenu::back()
{
    if (audio_.playingWav()) {
        audio_.stopWav();
        return false;
    }
    if (strcmp(folder_, CardRecordings::MountPath) == 0) {
        return true;
    }
    *strrchr(folder_, '/') = '\0';
    loadPage(0);
    return false;
}

FilesMenu::Action FilesMenu::handleKey(char key)
{
    if (video_.active()) {
        if (key == Keypad::Delete || key == 27) stopVideo("Video stopped.");
        else video_.handleKey(key);
        return Action::Stay;
    }
    if (epub_.active()) {
        if (key == Keypad::Delete) {
            epub_.close();
        } else {
            epub_.handleKey(key);
        }
        redraw_ = true;
        return Action::Stay;
    }
    if (key == Keypad::Delete) {
        return back() ? Action::Close : Action::Stay;
    }
    if (key == Keypad::Enter) {
        activate();
    } else if (!audio_.playingWav()) {
        switch (key) {
        case 'w': move(-1); break;
        case 's': move(1); break;
        case 'q': if (first_) loadPage(first_ - PageSize); break;
        case 'p': if (more_) loadPage(first_ + PageSize); break;
        case 'r': refresh(true); printStatus(); break;
        case 'x': return videosOnly_ ? Action::Stay : Action::Export;
        }
    }
    return Action::Stay;
}

FilesMenu::Action FilesMenu::handleTap(int x, int y)
{
    if (video_.active()) {
        video_.handleTap(x, y);
        return Action::Stay;
    }
    if (epub_.active()) {
        if (epub_.handleTap(x, y)) epub_.close();
        redraw_ = true;
        return Action::Stay;
    }
    if (Back.contains(x, y)) return handleKey(Keypad::Delete);
    if (Prev.contains(x, y)) return handleKey('q');
    if (Next.contains(x, y)) return handleKey('p');
    if (Rescan.contains(x, y)) return handleKey('r');
    if (Export.contains(x, y)) return handleKey('x');
    for (unsigned i = 0; i < count_; ++i) {
        if (fileRow(i).contains(x, y) && (!audio_.playingWav() || i == selected_)) {
            selected_ = i;
            activate();
            break;
        }
    }
    return Action::Stay;
}

void FilesMenu::draw(Adafruit_GFX& display) const
{
    if (epub_.active()) {
        epub_.draw(display);
        return;
    }
    display.setTextSize(1);
    display.setCursor(12, 52);
    display.print("SD: ");
    const char* path = folder_ + strlen(CardRecordings::MountPath);
    printName(display, *path ? path : "/", 32, true);
    for (unsigned i = 0; i < count_; ++i) {
        const auto row = fileRow(i);
        const auto& entry = entries_[i];
        display.drawRect(row.x, row.y, row.width, row.height, GxEPD_BLACK);
        if (i == selected_) {
            display.drawRect(row.x + 2, row.y + 2, row.width - 4, row.height - 4, GxEPD_BLACK);
        }
        display.setCursor(row.x + 8, row.y + 9);
        display.print(entry.folder ? "> " : hasExtension(entry.name, ".wav") ? "* " :
                      hasExtension(entry.name, ".epub") ? "E " :
                      hasExtension(entry.name, ".tmv") ? "V " : "  ");
        printName(display, entry.name, 31);
    }
    display.setCursor(12, count_ ? 244 : 84);
    display.print(showPlayback_ ? audio_.message() : *notice_ ? notice_ : count_ ? "" :
                  videosOnly_ ? "No TMV videos in this folder." : "Empty folder.");
    Ui::button(display, Back, audio_.playingWav() ? "Stop" : "Back");
    if (!audio_.playingWav()) {
        if (first_) Ui::button(display, Prev, "Prev");
        if (more_) Ui::button(display, Next, "Next");
        Ui::button(display, Rescan, "Rescan");
        if (!videosOnly_) Ui::button(display, Export, "X Export");
    }
    display.setCursor(12, 300);
    display.print(videosOnly_ ? "W/S Select   Enter Open TMV" : "W/S Select");
}

void FilesMenu::printStatus() const
{
    if (video_.active()) {
        video_.printStatus();
        return;
    }
    if (epub_.active()) {
        epub_.printStatus();
        return;
    }
    Serial.printf("%s | %s | Entries: %u\n", videosOnly_ ? "Video" : "Files",
                  !CardRecordings::mounted() ? "Card unavailable" : !count_ && *notice_ ? "Folder unavailable" :
                  "Folder open", count_);
}

bool FilesMenu::takeRedraw()
{
    const bool changed = redraw_;
    redraw_ = false;
    return changed;
}
