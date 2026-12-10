#pragma once

#include <stdint.h>

class PhoneHistory;
namespace Sms { class Inbox; }

namespace CardExport {
enum class Dataset : uint8_t { Contacts, Calls, Sms, LoRa, Count };
enum class Status { Ok, NoCard, NoRecords, SourceUnavailable, IoError, NamesExhausted };

struct Result {
    Status status;
    unsigned records = 0;
    bool limited = false;
    char name[24]{};
};

const char* label(Dataset dataset);
const char* description(Dataset dataset);
const char* statusLabel(Status status);
Result save(Dataset dataset, const PhoneHistory& calls, const Sms::Inbox* sms);
}
