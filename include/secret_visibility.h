#pragma once

#include <stdint.h>

class SecretVisibility {
public:
    bool showingAll() const { return showingAll_; }
    bool reveals(bool last) const { return showingAll_ || (last && showingLast_); }
    void typed(uint32_t now)
    {
        showingLast_ = !showingAll_;
        typedAt_ = now;
    }
    bool update(uint32_t now)
    {
        if (!showingLast_ || now - typedAt_ < 1500) return false;
        showingLast_ = false;
        return true;
    }
    void hideLast() { showingLast_ = false; }
    void toggle()
    {
        showingAll_ = !showingAll_;
        hideLast();
    }
    bool hide()
    {
        const bool changed = showingAll_ || showingLast_;
        showingAll_ = showingLast_ = false;
        return changed;
    }

private:
    bool showingAll_ = false;
    bool showingLast_ = false;
    uint32_t typedAt_ = 0;
};
