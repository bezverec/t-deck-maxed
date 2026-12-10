#pragma once

#include <array>
#include <time.h>
#include <mbedtls/x509_crt.h>

namespace ReaderTls {
inline uint32_t dateFlags(const mbedtls_x509_crt& cert, time_t epoch)
{
    tm utc{};
    if (!gmtime_r(&epoch, &utc)) return MBEDTLS_X509_BADCERT_OTHER;
    const std::array<int, 6> now{utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday, utc.tm_hour, utc.tm_min,
                                 utc.tm_sec};
    const auto asArray = [](const mbedtls_x509_time& value) {
        return std::array<int, 6>{value.year, value.mon, value.day, value.hour, value.min, value.sec};
    };
    if (now < asArray(cert.valid_from)) return MBEDTLS_X509_BADCERT_FUTURE;
    if (now > asArray(cert.valid_to)) return MBEDTLS_X509_BADCERT_EXPIRED;
    return 0;
}
}
