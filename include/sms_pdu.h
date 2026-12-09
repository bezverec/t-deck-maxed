#pragma once

#include <stddef.h>
#include <stdint.h>

namespace Sms {
constexpr unsigned MaxComposeCharacters = 70;
constexpr unsigned MaxPduBytes = 192;
constexpr unsigned PduHexBytes = MaxPduBytes * 2 + 1;
constexpr unsigned NumberBytes = 30;
constexpr unsigned TextBytes = 160 * 3 + 1;

struct Message {
    char sender[NumberBytes]{};
    char timestamp[17]{};
    char text[TextBytes]{};
    uint32_t receivedAt = 0;
    uint16_t reference = 0;
    uint8_t part = 0;
    uint8_t totalParts = 0;
    uint8_t coding = 0;
    bool wideReference = false;
};

bool normalizeNumber(const char* source, char (&number)[NumberBytes]);
int characterCount(const char* text);
bool encodeSubmit(const char* number, const char* text, char (&hex)[PduHexBytes], unsigned& tpduBytes);
bool decodeDeliver(const char* hex, Message& message);
bool sameDelivery(const Message& first, const Message& second);
}
