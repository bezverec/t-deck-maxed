#pragma once

#include <memory>
#include <stdint.h>
#include <stdio.h>

namespace Epub {
enum class Result { Ok, IoError, Invalid, Unsupported, Protected, TooLarge, NoMemory, NoText };

class Archive {
public:
    static constexpr uint32_t Missing = UINT32_MAX;

    ~Archive() { close(); }
    Result open(const char* path);
    void close();
    uint32_t find(const char* name) const;
    Result read(uint32_t entry, size_t limit, std::unique_ptr<char[]>& output, size_t& length);

private:
    bool readAt(uint32_t offset, void* data, size_t length);
    Result readDirectory(uint32_t fileSize);

    FILE* file_ = nullptr;
    uint32_t directoryOffset_ = 0;
    uint32_t directorySize_ = 0;
    std::unique_ptr<uint8_t[]> directory_;
};
}
