#pragma once

#include <stddef.h>

namespace OrganizerStore {
void begin();
bool ready();
size_t read(const char* path, void* data, size_t capacity);
bool write(const char* path, const void* data, size_t size);
bool remove(const char* path);
}
