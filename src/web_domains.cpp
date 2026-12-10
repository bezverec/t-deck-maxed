#include "web_domains.h"

#include <Preferences.h>
#include <cstring>
#include <memory>

namespace {
constexpr char Space[] = "tdeck-web";
constexpr char Key[] = "domains-v1";
}

void WebDomains::load()
{
    saved_ = {};
    Preferences storage;
    if (!storage.begin(Space, true) || !storage.isKey(Key)) return;
    const size_t bytes = storage.getBytesLength(Key);
    if (bytes == sizeof(saved_)) {
        // The first v00.46.00 test image stored a fixed-width table.
        if (storage.getBytes(Key, &saved_, bytes) != bytes || saved_.count > Capacity) {
            saved_ = {};
            return;
        }
        for (unsigned index = 0; index < saved_.count; ++index) {
            if (!saved_.names[index][0] || saved_.names[index][ReaderWeb::HostBytes - 1]) {
                saved_ = {};
                return;
            }
        }
        return;
    }
    if (!bytes || bytes > sizeof(saved_.names)) return;
    std::unique_ptr<char[]> names(new (std::nothrow) char[bytes]);
    if (!names || storage.getBytes(Key, names.get(), bytes) != bytes) return;
    for (size_t offset = 0; offset < bytes;) {
        const char* name = names.get() + offset;
        const size_t length = strnlen(name, bytes - offset);
        if (!length || length == bytes - offset || length >= ReaderWeb::HostBytes || saved_.count == Capacity) {
            saved_ = {};
            return;
        }
        memcpy(saved_.names[saved_.count++], name, length + 1);
        offset += length + 1;
    }
}

bool WebDomains::approved(const char* host) const
{
    if (ReaderWeb::builtInHost(host)) return true;
    for (unsigned index = 0; index < saved_.count; ++index) {
        if (strcmp(host, saved_.names[index]) == 0) return true;
    }
    return false;
}

bool WebDomains::store(const Saved& next)
{
    Preferences storage;
    if (!storage.begin(Space)) return false;
    if (next.count) {
        size_t bytes = 0;
        for (unsigned index = 0; index < next.count; ++index) bytes += strlen(next.names[index]) + 1;
        std::unique_ptr<char[]> names(new (std::nothrow) char[bytes]);
        if (!names) return false;
        size_t offset = 0;
        for (unsigned index = 0; index < next.count; ++index) {
            const size_t length = strlen(next.names[index]) + 1;
            memcpy(names.get() + offset, next.names[index], length);
            offset += length;
        }
        if (storage.putBytes(Key, names.get(), bytes) != bytes) return false;
    } else if (storage.isKey(Key) && !storage.remove(Key)) {
        return false;
    }
    saved_ = next;
    return true;
}

bool WebDomains::add(const char* host)
{
    if (approved(host)) return true;
    if (saved_.count == Capacity || !*host || strlen(host) >= ReaderWeb::HostBytes) return false;
    auto next = saved_;
    strcpy(next.names[next.count++], host);
    return store(next);
}

bool WebDomains::remove(unsigned index)
{
    if (index >= saved_.count) return false;
    auto next = saved_;
    --next.count;
    memmove(next.names + index, next.names + index + 1, (next.count - index) * ReaderWeb::HostBytes);
    memset(next.names[next.count], 0, ReaderWeb::HostBytes);
    return store(next);
}
