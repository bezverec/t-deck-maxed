#include "weather_menu.h"

#include <algorithm>

namespace {
constexpr int VisibleItems = 5;
constexpr const char* KeyboardRows[] = {"1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm-,'"};
constexpr const char* SourceLabels[] = {"Search city", "Preset cities", "GPS location", "Saved city"};
constexpr Ui::Rect Back{12, 267, 55, 33};
constexpr Ui::Rect Previous{71, 267, 72, 33};
constexpr Ui::Rect Next{147, 267, 81, 33};
constexpr Ui::Rect Space{71, 267, 65, 33};
constexpr Ui::Rect Erase{140, 267, 34, 33};
constexpr Ui::Rect Find{178, 267, 50, 33};

Ui::Rect choiceRow(int row)
{
    return {12, 72 + row * 34, 216, 31};
}

Ui::Rect keyCell(int row, int column)
{
    return {12 + column * 22, 107 + row * 32, 20, 29};
}

void line(Adafruit_GFX& display, int x, int y, const char* text, int limit = 36)
{
    display.setCursor(x, y);
    display.printf("%.*s", limit, text);
}
}

void WeatherMenu::open()
{
    length_ = 0;
    query_[0] = '\0';
    symbols_ = false;
    show(Page::Sources);
}

void WeatherMenu::close()
{
    show(Page::Sources);
}

void WeatherMenu::show(Page page)
{
    page_ = page;
    selected_ = firstVisible_ = 0;
    notice_ = "";
    redraw_ = true;
}

int WeatherMenu::itemCount() const
{
    if (page_ == Page::Presets) {
        return Weather::presetCount();
    }
    if (page_ == Page::Results) {
        return results_.count;
    }
    return Weather::savedCityName() ? 4 : 3;
}

void WeatherMenu::move(int selected)
{
    const int next = std::max(0, std::min(itemCount() - 1, selected));
    if (next != selected_) {
        selected_ = next;
        firstVisible_ = std::min(selected_, std::max(firstVisible_, selected_ - VisibleItems + 1));
        redraw_ = true;
    }
}

void WeatherMenu::activate()
{
    bool saved = false;
    switch (page_) {
    case Page::Sources:
        if (selected_ == 0) {
            symbols_ = false;
            show(Page::Query);
            return;
        }
        if (selected_ == 1) {
            show(Page::Presets);
            return;
        }
        saved = selected_ == 2 ? Weather::selectGps() : Weather::selectSavedCity();
        break;
    case Page::Presets:
        saved = Weather::selectPreset(selected_);
        break;
    case Page::Results:
        saved = Weather::saveCity(results_.matches[selected_].city);
        break;
    default:
        return;
    }
    if (saved) {
        show(Page::Sources);
        notice_ = "Location saved.";
        Weather::printSource();
    } else {
        notice_ = "Could not save location.";
    }
    redraw_ = true;
}

void WeatherMenu::append(char ch)
{
    if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
        (ch >= '0' && ch <= '9') || ch == ' ' || ch == '-' || ch == ',' ||
        ch == '.' || ch == '\'') {
        if (length_ < sizeof(query_) - 1) {
            query_[length_++] = ch;
            query_[length_] = '\0';
            notice_ = "";
        } else {
            notice_ = "City name is too long.";
        }
        redraw_ = true;
    }
}

void WeatherMenu::search(bool online)
{
    String query(query_);
    query.trim();
    if (query.length() < 2) {
        notice_ = "Enter at least two characters.";
    } else if (!online) {
        notice_ = "Connect to Wi-Fi to search.";
    } else if (!Weather::startCitySearch(query.c_str())) {
        notice_ = "Network busy. Try again shortly.";
    } else {
        show(Page::Searching);
        return;
    }
    redraw_ = true;
}

void WeatherMenu::update()
{
    if (!Weather::takeCitySearchResult(results_) || page_ != Page::Searching) {
        return;
    }
    if (results_.success && results_.count) {
        show(Page::Results);
        Serial.printf("City search | %u matches\n", static_cast<unsigned>(results_.count));
    } else {
        show(Page::Query);
        notice_ = results_.success ? "No matching cities." : "Search failed. Try again.";
        Serial.printf("City search | %s\n", notice_);
    }
}

bool WeatherMenu::goBack()
{
    switch (page_) {
    case Page::Sources: return true;
    case Page::Presets:
    case Page::Query: show(Page::Sources); break;
    case Page::Searching:
    case Page::Results: show(Page::Query); break;
    }
    return false;
}

bool WeatherMenu::handleKey(Keypad::Key key, bool shifted, bool online)
{
    if (editing()) {
        switch (key.normal) {
        case Keypad::Enter: search(online); break;
        case Keypad::Alt:
        case 27: return goBack();
        case Keypad::Sym: symbols_ = !symbols_; redraw_ = true; break;
        case Keypad::Delete:
            length_ = shifted ? 0 : (length_ ? length_ - 1 : 0);
            query_[length_] = '\0';
            notice_ = "";
            redraw_ = true;
            break;
        default: append(symbols_ || shifted ? key.symbol : key.normal); break;
        }
        return false;
    }
    switch (key.normal) {
    case Keypad::Alt:
    case 27:
    case Keypad::Delete: return goBack();
    }
    if (page_ == Page::Searching) {
        return false;
    }
    if (page_ == Page::Presets && (key.normal == 'q' || key.normal == 'p')) {
        const int offset = key.normal == 'q' ? -VisibleItems : VisibleItems;
        const int next = std::max(0, std::min(itemCount() - VisibleItems, firstVisible_ + offset));
        if (next != firstVisible_) {
            selected_ = firstVisible_ = next;
            redraw_ = true;
        }
    } else if (key.normal == 'w') {
        move(selected_ - 1);
    } else if (key.normal == 's') {
        move(selected_ + 1);
    } else if (key.normal == Keypad::Enter) {
        activate();
    }
    return false;
}

bool WeatherMenu::handleTap(int x, int y, bool online)
{
    if (Back.contains(x, y)) {
        return goBack();
    }
    if (editing()) {
        if (Space.contains(x, y)) {
            append(' ');
        } else if (Erase.contains(x, y)) {
            handleKey({Keypad::Delete, 0, 0}, false, online);
        } else if (Find.contains(x, y)) {
            search(online);
        } else {
            for (int row = 0; row < 4; ++row) {
                for (int col = 0; KeyboardRows[row][col]; ++col) {
                    if (keyCell(row, col).contains(x, y)) {
                        append(KeyboardRows[row][col]);
                        return false;
                    }
                }
            }
        }
    } else if (page_ != Page::Searching) {
        if (page_ == Page::Presets && (Previous.contains(x, y) || Next.contains(x, y))) {
            handleKey({Previous.contains(x, y) ? 'q' : 'p', 0, 0}, false, online);
        } else if (page_ == Page::Results && Next.contains(x, y)) {
            activate();
        } else {
            for (int row = 0; row < VisibleItems && firstVisible_ + row < itemCount(); ++row) {
                if (choiceRow(row).contains(x, y)) {
                    move(firstVisible_ + row);
                    if (page_ != Page::Results) {
                        activate();
                    }
                    return false;
                }
            }
        }
    }
    return false;
}

bool WeatherMenu::takeRedraw()
{
    const bool pending = redraw_;
    redraw_ = false;
    return pending;
}

void WeatherMenu::draw(Adafruit_GFX& display) const
{
    display.setTextSize(1);
    if (editing()) {
        line(display, 12, 50, "City name");
        display.drawRect(12, 64, 216, 29, GxEPD_BLACK);
        display.setCursor(17, 75);
        if (length_ > 33) {
            display.print("...");
        }
        display.print(query_ + (length_ > 33 ? length_ - 30 : 0));
        for (int row = 0; row < 4; ++row) {
            for (int col = 0; KeyboardRows[row][col]; ++col) {
                const char text[] = {KeyboardRows[row][col], '\0'};
                Ui::button(display, keyCell(row, col), text);
            }
        }
        line(display, 12, 242, notice_);
        Ui::button(display, Back, "Back");
        Ui::button(display, Space, "Space");
        Ui::button(display, Erase, "<");
        Ui::button(display, Find, "Find");
        line(display, 12, 307, symbols_ ? "Sym Letters   Enter Search" : "Sym Symbols   Enter Search");
        return;
    }

    if (page_ == Page::Searching) {
        line(display, 12, 56, "Searching...");
        Ui::button(display, Back, "Back");
        return;
    }

    if (page_ == Page::Sources) {
        display.setCursor(12, 51);
        display.printf("Current: %.27s", Weather::selectedPlaceName());
    } else {
        line(display, 12, 51, page_ == Page::Results ? "Choose a search result" : "Choose a preset city");
    }
    for (int i = firstVisible_; i < itemCount() && i < firstVisible_ + VisibleItems; ++i) {
        const auto row = choiceRow(i - firstVisible_);
        display.drawRect(row.x, row.y, row.width, row.height, GxEPD_BLACK);
        if (i == selected_) {
            display.fillRect(row.x + 1, row.y + 1, 4, row.height - 2, GxEPD_BLACK);
        }
        const char* title = page_ == Page::Results ? results_.matches[i].city.name :
                            page_ == Page::Presets ? Weather::presetName(i) : SourceLabels[i];
        const char* detail = page_ == Page::Results ? results_.matches[i].area :
                             page_ == Page::Sources && i == 3 ? Weather::savedCityName() : nullptr;
        line(display, row.x + 10, row.y + (detail ? 6 : 12), title, 33);
        if (detail) {
            line(display, row.x + 10, row.y + 18, detail, 33);
        }
    }
    line(display, 12, 248, notice_);
    Ui::button(display, Back, page_ == Page::Results ? "Edit" : "Back");
    if (page_ == Page::Presets) {
        if (firstVisible_ > 0) {
            Ui::button(display, Previous, "Q Prev");
        }
        if (firstVisible_ + VisibleItems < itemCount()) {
            Ui::button(display, Next, "P Next");
        }
    } else if (page_ == Page::Results) {
        Ui::button(display, Next, "Save");
    }
    line(display, 12, 307, page_ == Page::Sources ? "W/S Move   Enter Open" : "W/S Move   Enter Save");
}
