#pragma once

#include <array>
#include <memory>
#include <string>
#include <vector>

#include "sms_pdu.h"

namespace Sms {
enum class Store { Modem, Sim };

struct StoredPart {
    Message message;
    Store store;
    uint16_t index;
};

class Inbox {
public:
    struct Entry {
        std::vector<uint16_t> records;
        uint16_t latest;
        unsigned receivedParts;
    };

    void reset();
    void add(const Message& message, Store store, uint16_t index);
    void finish();
    unsigned size() const { return count_; }
    bool limited() const { return limited_; }
    const Entry& at(unsigned index) const { return entries_[index]; }
    const StoredPart& part(unsigned record) const { return parts_[record]; }
    std::string text(const Entry& entry) const;
    uint32_t signature() const;

private:
    static constexpr unsigned InboxLimit = 24;
    std::unique_ptr<StoredPart[]> parts_;
    unsigned capacity_ = 0;
    unsigned stored_ = 0;
    std::array<Entry, InboxLimit> entries_{};
    unsigned count_ = 0;
    bool limited_ = false;
};
}
