#pragma once

#include <atomic>
#include <stdint.h>
#include <memory>

namespace ReaderHttp {
enum class Type { Unknown, Json, PlainText, Html };

struct Response {
    std::unique_ptr<char[]> body;
    size_t length = 0;
    Type type = Type::Unknown;
};

struct Headers {
    int status = 0;
    int contentLength = -1;
    uint32_t elapsedMs = 0;
    char contentType[36]{};
};

const char* get(const char* url, const char* accept, size_t limit,
                const std::atomic<bool>& cancelled, Response& response);
const char* head(const char* url, const std::atomic<bool>& cancelled, Headers& headers);
}
