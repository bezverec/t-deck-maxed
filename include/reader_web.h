#pragma once

#include <atomic>
#include <stddef.h>

namespace ReaderWeb {
constexpr size_t UrlBytes = 256;
constexpr char GeminiScheme[] = "gemini://";

struct Address {
    char url[UrlBytes + 1];  // Room for a slash before an optional query.
    const char* host = nullptr;
};

struct Page {
    const char* host = nullptr;
    char title[160]{};
    char text[8193]{};
};

const char* parseAddress(const char* input, Address& address);
const char* parseGeminiAddress(const char* input, const char* capsule, Address& address);
const char* fetch(const Address& address, const std::atomic<bool>& cancelled, Page& page);
}
