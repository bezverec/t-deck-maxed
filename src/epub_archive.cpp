#include "epub_archive.h"

#include <algorithm>
#include <string.h>

#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include <esp32s3/rom/miniz.h>

namespace {
using Epub::Result;
constexpr uint32_t MaxArchive = 32 * 1024 * 1024;
constexpr uint32_t MaxDirectory = 256 * 1024;
constexpr unsigned EndSize = 22;
constexpr unsigned DirectoryHeader = 46;
constexpr unsigned LocalHeader = 30;

uint16_t little16(const uint8_t* bytes)
{
    return bytes[0] | (static_cast<uint16_t>(bytes[1]) << 8);
}

uint32_t little32(const uint8_t* bytes)
{
    return little16(bytes) | (static_cast<uint32_t>(little16(bytes + 2)) << 16);
}

uint32_t recordSize(const uint8_t* entry)
{
    return DirectoryHeader + little16(entry + 28) + little16(entry + 30) + little16(entry + 32);
}
}

namespace Epub {
Result Archive::open(const char* path)
{
    close();
    file_ = fopen(path, "rb");
    if (!file_) return Result::IoError;
    const long size = fseek(file_, 0, SEEK_END) == 0 ? ftell(file_) : -1;
    Result result = Result::IoError;
    if (size >= 0) {
        result = size > MaxArchive ? Result::TooLarge : readDirectory(static_cast<uint32_t>(size));
    }
    if (result != Result::Ok) close();
    return result;
}

void Archive::close()
{
    if (file_) fclose(file_);
    file_ = nullptr;
    directory_.reset();
    directoryOffset_ = directorySize_ = 0;
}

bool Archive::readAt(uint32_t offset, void* data, size_t length)
{
    return fseek(file_, offset, SEEK_SET) == 0 && fread(data, 1, length, file_) == length;
}

Result Archive::readDirectory(uint32_t fileSize)
{
    if (fileSize < EndSize) return Result::Invalid;
    uint8_t end[EndSize];
    uint32_t offset = fileSize - EndSize;
    if (!readAt(offset, end, sizeof(end))) return Result::IoError;
    if (little32(end) != 0x06054b50 || little16(end + 20) != 0) {
        // A ZIP comment can be up to 65535 bytes after the end record.
        const uint32_t length = std::min<uint32_t>(fileSize, EndSize + 65535U);
        const std::unique_ptr<uint8_t[]> tail(new (std::nothrow) uint8_t[length]);
        if (!tail) return Result::NoMemory;
        if (!readAt(fileSize - length, tail.get(), length)) return Result::IoError;
        bool found = false;
        for (int i = length - EndSize; i >= 0; --i) {
            if (little32(tail.get() + i) == 0x06054b50 && i + EndSize + little16(tail.get() + i + 20) == length) {
                memcpy(end, tail.get() + i, sizeof(end));
                offset = fileSize - length + i;
                found = true;
                break;
            }
        }
        if (!found) return Result::Invalid;
    }
    const unsigned entries = little16(end + 10);
    if (little16(end + 4) || little16(end + 6) || little16(end + 8) != entries || entries == 0xFFFF) {
        return Result::Unsupported;
    }
    directorySize_ = little32(end + 12);
    directoryOffset_ = little32(end + 16);
    if (!entries || directoryOffset_ > offset || directorySize_ != offset - directoryOffset_) return Result::Invalid;
    if (directorySize_ > MaxDirectory) return Result::TooLarge;

    directory_.reset(new (std::nothrow) uint8_t[directorySize_]);
    if (!directory_) return Result::NoMemory;
    if (!readAt(directoryOffset_, directory_.get(), directorySize_)) return Result::IoError;
    uint32_t position = 0;
    for (unsigned i = 0; i < entries; ++i) {
        const uint8_t* entry = directory_.get() + position;
        if (directorySize_ - position < DirectoryHeader || little32(entry) != 0x02014b50) return Result::Invalid;
        const uint32_t length = recordSize(entry);
        if (length > directorySize_ - position || !little16(entry + 28)) return Result::Invalid;
        if (little16(entry + 8) & 1U) return Result::Protected;
        if (little16(entry + 34) || little32(entry + 42) >= directoryOffset_) return Result::Invalid;
        position += length;
    }
    return position == directorySize_ ? Result::Ok : Result::Invalid;
}

uint32_t Archive::find(const char* name) const
{
    const size_t length = strlen(name);
    for (uint32_t offset = 0; offset < directorySize_;) {
        const uint8_t* entry = directory_.get() + offset;
        if (little16(entry + 28) == length && memcmp(entry + DirectoryHeader, name, length) == 0) return offset;
        offset += recordSize(entry);
    }
    return Missing;
}

Result Archive::read(uint32_t entry, size_t limit, std::unique_ptr<char[]>& output, size_t& length)
{
    if (entry >= directorySize_ || directorySize_ - entry < DirectoryHeader) return Result::Invalid;
    const uint8_t* info = directory_.get() + entry;
    const uint32_t size = little32(info + 24);
    const uint32_t compressedSize = little32(info + 20);
    const unsigned method = little16(info + 10);
    if (method != 0 && method != 8) return Result::Unsupported;
    if (size > limit || compressedSize > limit + 1024) return Result::TooLarge;
    const uint32_t localOffset = little32(info + 42);
    uint8_t header[LocalHeader];
    if (directoryOffset_ - localOffset < sizeof(header)) return Result::Invalid;
    if (!readAt(localOffset, header, sizeof(header))) return Result::IoError;
    if (little32(header) != 0x04034b50 || little16(header + 8) != method ||
        little16(header + 26) != little16(info + 28)) return Result::Invalid;
    if (little16(header + 6) & 1U) return Result::Protected;
    const uint32_t data = localOffset + LocalHeader + little16(header + 26) + little16(header + 28);
    if (data > directoryOffset_ || compressedSize > directoryOffset_ - data) return Result::Invalid;

    std::unique_ptr<char[]> decoded(new (std::nothrow) char[size + 1]);
    if (!decoded) return Result::NoMemory;
    if (method == 0) {
        if (compressedSize != size) return Result::Invalid;
        if (!readAt(data, decoded.get(), size)) return Result::IoError;
    } else {
        const std::unique_ptr<uint8_t[]> compressed(new (std::nothrow) uint8_t[compressedSize]);
        if (!compressed) return Result::NoMemory;
        if (!readAt(data, compressed.get(), compressedSize)) return Result::IoError;
        // The ROM convenience wrapper puts the inflater state on the Arduino loop stack.
        const std::unique_ptr<tinfl_decompressor> inflater(new (std::nothrow) tinfl_decompressor);
        if (!inflater) return Result::NoMemory;
        tinfl_init(inflater.get());
        size_t inputBytes = compressedSize;
        size_t outputBytes = size;
        auto* outputStart = reinterpret_cast<uint8_t*>(decoded.get());
        const auto status = tinfl_decompress(inflater.get(), compressed.get(), &inputBytes,
                                             outputStart, outputStart, &outputBytes,
                                             TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
        if (status != TINFL_STATUS_DONE || outputBytes != size) {
            return Result::Invalid;
        }
    }
    if (mz_crc32(0, reinterpret_cast<const uint8_t*>(decoded.get()), size) != little32(info + 16)) {
        return Result::Invalid;
    }
    decoded[size] = '\0';
    output = std::move(decoded);
    length = size;
    return Result::Ok;
}
}
