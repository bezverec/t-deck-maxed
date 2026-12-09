#include "sms_pdu.h"

#include <stdio.h>
#include <string.h>

namespace {
bool digit(char ch) { return ch >= '0' && ch <= '9'; }

bool readUtf8(const char*& text, uint16_t& character)
{
    const uint8_t first = static_cast<uint8_t>(*text++);
    if (first < 0x80) {
        character = first;
        return true;
    }
    const bool twoBytes = first >= 0xc2 && first <= 0xdf;
    if (!twoBytes && (first < 0xe0 || first > 0xef)) return false;
    character = first & (twoBytes ? 0x1f : 0x0f);
    for (unsigned remaining = twoBytes ? 1 : 2; remaining; --remaining) {
        const uint8_t next = static_cast<uint8_t>(*text);
        if ((next & 0xc0) != 0x80) return false;
        character = (character << 6) | (next & 0x3f);
        ++text;
    }
    return (twoBytes || character >= 0x800) && (character < 0xd800 || character > 0xdfff);
}

void appendUtf8(uint16_t code, char* output, size_t capacity, size_t& used)
{
    if ((code < 32 && code != '\n' && code != '\r') || (code >= 0xd800 && code <= 0xdfff)) code = '?';
    if (code == '\r') code = '\n';
    const unsigned count = code < 0x80 ? 1 : code < 0x800 ? 2 : 3;
    if (used + count >= capacity) return;
    if (count == 3) output[used++] = static_cast<char>(0xe0 | (code >> 12));
    if (count >= 2) output[used++] = static_cast<char>((count == 2 ? 0xc0 : 0x80) | ((code >> 6) & 0x3f));
    output[used++] = static_cast<char>(count == 1 ? code : 0x80 | (code & 0x3f));
    output[used] = '\0';
}

int hexDigit(char ch)
{
    if (digit(ch)) return ch - '0';
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    return -1;
}

constexpr uint16_t GsmAlphabet[] = {
    0x0040, 0x00a3, 0x0024, 0x00a5, 0x00e8, 0x00e9, 0x00f9, 0x00ec, 0x00f2, 0x00c7, '\n', 0x00d8, 0x00f8, '\r', 0x00c5, 0x00e5,
    0x0394, '_', 0x03a6, 0x0393, 0x039b, 0x03a9, 0x03a0, 0x03a8, 0x03a3, 0x0398, 0x039e, '?', 0x00c6, 0x00e6, 0x00df, 0x00c9,
    ' ', '!', '"', '#', 0x00a4, '%', '&', '\'', '(', ')', '*', '+', ',', '-', '.', '/',
    '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', ':', ';', '<', '=', '>', '?',
    0x00a1, 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O',
    'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', 0x00c4, 0x00d6, 0x00d1, 0x00dc, 0x00a7,
    0x00bf, 'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i', 'j', 'k', 'l', 'm', 'n', 'o',
    'p', 'q', 'r', 's', 't', 'u', 'v', 'w', 'x', 'y', 'z', 0x00e4, 0x00f6, 0x00f1, 0x00fc, 0x00e0,
};
static_assert(sizeof(GsmAlphabet) / sizeof(*GsmAlphabet) == 128, "GSM basic alphabet size");

uint16_t extension(uint8_t code)
{
    switch (code) {
    case 0x0a: return '\n';
    case 0x14: return '^';
    case 0x28: return '{';
    case 0x29: return '}';
    case 0x2f: return '\\';
    case 0x3c: return '[';
    case 0x3d: return '~';
    case 0x3e: return ']';
    case 0x40: return '|';
    case 0x65: return 0x20ac;
    default: return '?';
    }
}

void decodeGsm(const uint8_t* data, unsigned bytes, unsigned skip, unsigned septets, char* output, size_t capacity)
{
    size_t written = 0;
    bool escaped = false;
    for (unsigned i = skip; i < septets; ++i) {
        const unsigned bit = i * 7;
        const unsigned index = bit / 8;
        const unsigned shift = bit % 8;
        unsigned value = data[index] >> shift;
        if (shift > 1 && index + 1 < bytes) value |= data[index + 1] << (8 - shift);
        value &= 0x7f;
        if (escaped) appendUtf8(extension(value), output, capacity, written);
        else if (value != 0x1b) appendUtf8(GsmAlphabet[value], output, capacity, written);
        escaped = !escaped && value == 0x1b;
    }
}

unsigned decimal(uint8_t value) { return (value & 15) * 10U + (value >> 4); }

void readTimestamp(const uint8_t* stamp, Sms::Message& message)
{
    const unsigned year = decimal(stamp[0]);
    const unsigned month = decimal(stamp[1]);
    const unsigned day = decimal(stamp[2]);
    const unsigned hour = decimal(stamp[3]);
    const unsigned minute = decimal(stamp[4]);
    const unsigned second = decimal(stamp[5]);
    const unsigned offset = decimal(stamp[6] & 0xf7);
    if (year >= 100 || month < 1 || month > 12 || day < 1 || day > 31 ||
        hour >= 24 || minute >= 60 || second >= 60 || offset > 96) return;
    snprintf(message.timestamp, sizeof(message.timestamp), "%04u-%02u-%02u %02u:%02u",
             2000U + year, month, day, hour, minute);

    constexpr unsigned MonthStart[] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    // Seconds since 2000-01-01. The timestamp's offset is signed in quarter-hours.
    const unsigned days = year * 365 + (year + 3) / 4 + MonthStart[month - 1] +
                          (year % 4 == 0 && month > 2) + day - 1;
    const int64_t local = static_cast<int64_t>(days) * 86400 + hour * 3600 + minute * 60 + second;
    const int64_t utc = local + (stamp[6] & 0x08 ? 1 : -1) * static_cast<int>(offset) * 900;
    if (utc > 0) message.receivedAt = static_cast<uint32_t>(utc);
}

enum class Alphabet { Gsm, Ucs2, Unknown };

Alphabet alphabet(uint8_t dcs)
{
    if ((dcs & 0xc0) == 0 || (dcs & 0xc0) == 0x40) {
        if (dcs & 0x20) return Alphabet::Unknown;
        if ((dcs & 0x0c) == 0) return Alphabet::Gsm;
        if ((dcs & 0x0c) == 8) return Alphabet::Ucs2;
    }
    if ((dcs & 0xf0) == 0xc0 || (dcs & 0xf0) == 0xd0 || (dcs & 0xf4) == 0xf0) return Alphabet::Gsm;
    if ((dcs & 0xf0) == 0xe0) return Alphabet::Ucs2;
    return Alphabet::Unknown;
}

bool readHeader(const uint8_t* data, unsigned bytes, unsigned& header, Sms::Message& message)
{
    if (!bytes) return false;
    header = data[0] + 1U;
    if (header > bytes) return false;
    for (unsigned i = 1; i < header;) {
        if (header - i < 2) return false;
        const uint8_t kind = data[i++];
        const unsigned length = data[i++];
        if (length > header - i) return false;
        if ((kind == 0 && length == 3) || (kind == 8 && length == 4)) {
            const uint8_t total = data[i + length - 2];
            const uint8_t part = data[i + length - 1];
            if (part && part <= total) {
                message.wideReference = kind == 8;
                message.reference = kind == 8 ? (data[i] << 8) | data[i + 1] : data[i];
                message.part = part;
                message.totalParts = total;
            }
        }
        i += length;
    }
    return true;
}
}

namespace Sms {
bool normalizeNumber(const char* source, char (&number)[NumberBytes])
{
    unsigned length = 0;
    unsigned digits = 0;
    for (; *source; ++source) {
        const char ch = *source;
        if (digit(ch)) {
            if (++digits > 20) return false;
            number[length++] = ch;
        } else if (ch == '+' && !length) {
            number[length++] = ch;
        } else if (!strchr(" -().", ch)) {
            return false;
        }
    }
    number[length] = '\0';
    return digits > 0;
}

int characterCount(const char* text)
{
    int count = 0;
    while (*text) {
        uint16_t character;
        if (!readUtf8(text, character) || (character < 32 && character != '\n')) return -1;
        ++count;
    }
    return count;
}

bool encodeSubmit(const char* destination, const char* text, char (&hex)[PduHexBytes], unsigned& tpduBytes)
{
    char number[NumberBytes]{};
    const int count = characterCount(text);
    if (count <= 0 || count > static_cast<int>(MaxComposeCharacters) || !normalizeNumber(destination, number)) return false;
    const bool international = number[0] == '+';
    const char* digits = number + international;
    const unsigned digitCount = strlen(digits);
    uint8_t pdu[MaxPduBytes];
    unsigned length = 0;
    pdu[length++] = 0;      // Use the modem's service centre.
    pdu[length++] = 0x01;   // SMS-SUBMIT, no validity period.
    pdu[length++] = 0;      // The modem assigns the message reference.
    pdu[length++] = digitCount;
    pdu[length++] = international ? 0x91 : 0x81;
    for (unsigned i = 0; i < digitCount; i += 2) {
        const unsigned high = i + 1 < digitCount ? digits[i + 1] - '0' : 15;
        pdu[length++] = (high << 4) | (digits[i] - '0');
    }
    pdu[length++] = 0;      // Default protocol identifier.
    pdu[length++] = 0x08;   // UCS-2.
    pdu[length++] = count * 2;
    while (*text) {
        uint16_t character;
        if (!readUtf8(text, character)) return false;
        pdu[length++] = character >> 8;
        pdu[length++] = character & 0xff;
    }
    constexpr char Hex[] = "0123456789ABCDEF";
    for (unsigned i = 0; i < length; ++i) {
        hex[2 * i] = Hex[pdu[i] >> 4];
        hex[2 * i + 1] = Hex[pdu[i] & 15];
    }
    hex[2 * length] = '\0';
    tpduBytes = length - 1;
    return true;
}

bool decodeDeliver(const char* hex, Message& message)
{
    const size_t hexLength = strnlen(hex, PduHexBytes);
    if (hexLength < 2 || hexLength % 2 || hexLength >= PduHexBytes) return false;
    uint8_t pdu[MaxPduBytes];
    const unsigned size = hexLength / 2;
    for (unsigned i = 0; i < size; ++i) {
        const int hi = hexDigit(hex[i * 2]);
        const int lo = hexDigit(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        pdu[i] = (hi << 4) | lo;
    }

    unsigned offset = pdu[0] + 1U;
    if (offset > size || size - offset < 13) return false;
    const uint8_t first = pdu[offset++];
    if ((first & 3) != 0) return false; // SMS-DELIVER only.
    const unsigned addressLength = pdu[offset++];
    const uint8_t toa = pdu[offset++];
    const unsigned addressBytes = (addressLength + 1) / 2;
    if (addressBytes + 10 > size - offset) return false;

    message = {};
    if ((toa & 0x70) == 0x50) {
        decodeGsm(pdu + offset, addressBytes, 0, addressLength * 4 / 7, message.sender, sizeof(message.sender));
    } else {
        unsigned written = 0;
        if ((toa & 0x70) == 0x10) message.sender[written++] = '+';
        constexpr char Bcd[] = "0123456789*#abc?";
        for (unsigned i = 0; i < addressLength && written + 1 < sizeof(message.sender); ++i) {
            message.sender[written++] = Bcd[(pdu[offset + i / 2] >> ((i % 2) * 4)) & 15];
        }
    }
    offset += addressBytes + 1; // Skip the protocol identifier.
    message.coding = pdu[offset++];
    const auto encoding = alphabet(message.coding);
    readTimestamp(pdu + offset, message);
    offset += 7;
    const unsigned count = pdu[offset++];
    const unsigned bytes = encoding == Alphabet::Gsm ? (count * 7 + 7) / 8 : count;
    if (bytes > 140 || bytes > size - offset) return false;
    const auto* data = pdu + offset;
    unsigned header = 0;
    if ((first & 0x40) && !readHeader(data, bytes, header, message)) return false;
    if (encoding == Alphabet::Gsm) {
        const unsigned skip = (header * 8 + 6) / 7;
        if (skip > count) return false;
        decodeGsm(data, bytes, skip, count, message.text, sizeof(message.text));
    } else if (encoding == Alphabet::Ucs2) {
        if ((bytes - header) % 2) return false;
        size_t used = 0;
        for (unsigned i = header; i < bytes; i += 2) {
            appendUtf8((data[i] << 8) | data[i + 1], message.text, sizeof(message.text), used);
        }
    } else {
        snprintf(message.text, sizeof(message.text), "Unsupported SMS encoding");
    }
    return true;
}

bool sameDelivery(const Message& first, const Message& second)
{
    return first.receivedAt == second.receivedAt && first.reference == second.reference &&
           first.part == second.part && first.totalParts == second.totalParts &&
           first.coding == second.coding && first.wideReference == second.wideReference &&
           strcmp(first.sender, second.sender) == 0 && strcmp(first.timestamp, second.timestamp) == 0 &&
           strcmp(first.text, second.text) == 0;
}
}
