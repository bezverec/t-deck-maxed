#pragma once

#include <array>
#include <functional>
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
    bool unread;
};

class Inbox {
public:
    struct Entry {
        std::vector<uint16_t> records;
        uint16_t latest;
        unsigned receivedParts;
        bool unread;
    };

    void begin();
    void reset();
    void add(const Message& message, Store store, uint16_t index, bool modemUnread);
    bool finish(bool complete);
    bool markRead(unsigned index);
    unsigned unreadCount() const { return unreadCount_; }
    unsigned size() const { return count_; }
    bool limited() const { return limited_; }
    const Entry& at(unsigned index) const { return entries_[index]; }
    const StoredPart& part(unsigned record) const { return parts_[record]; }
    void visitText(const Entry& entry, const std::function<void(const char*)>& write) const;
    std::string text(const Entry& entry) const;
    uint32_t signature() const;

private:
    static constexpr unsigned InboxLimit = 24;
    static constexpr unsigned PartLimit = 384;
    bool saveUnread(const std::vector<uint64_t>& keys, unsigned count);
    bool updateUnread(bool complete);
    std::unique_ptr<StoredPart[]> parts_;
    unsigned capacity_ = 0;
    unsigned stored_ = 0;
    std::array<Entry, InboxLimit> entries_{};
    unsigned count_ = 0;
    std::vector<uint64_t> unreadParts_;
    unsigned unreadCount_ = 0;
    bool limited_ = false;
    bool unreadSaved_ = true;
};
}
