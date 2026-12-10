#pragma once

#include <atomic>
#include <stddef.h>

namespace ReaderWeb {
constexpr size_t UrlBytes = 256;
constexpr size_t HostBytes = 254;
constexpr unsigned MaxLinks = 12;
constexpr char HttpsScheme[] = "https://";
constexpr char GeminiScheme[] = "gemini://";

struct Address {
    char url[UrlBytes + 1];  // Room for a slash before an optional query.
    char host[HostBytes]{};
};

struct Link {
    char title[80];
    char url[UrlBytes + 1];
};

struct Page {
    char host[HostBytes]{};
    char title[160]{};
    char url[UrlBytes + 1]{};
    char text[8193]{};
    Link links[MaxLinks]{};
    unsigned linkCount = 0;
};

const char* parseAddress(const char* input, Address& address);
const char* parseHttpsAddress(const char* input, Address& address);
bool builtInHost(const char* host);
const char* parseGeminiAddress(const char* input, Address& address);
bool resolveLink(const Address& base, const char* href, Address& target);
void addLink(Page& page, const Address& target, const char* title);
const char* fetch(const Address& address, const std::atomic<bool>& cancelled, Page& page);
}
