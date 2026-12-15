#pragma once

#include <windows.h>
#include <bcrypt.h>
#include <array>
#include <cstdint>
#include <string>

inline bool fingerprint_hex(const void *data, size_t size, char (&digest)[65])
{
    if (!data || !size || size > UINT32_MAX)
        return false;
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        return false;
    std::array<unsigned char, 32> bytes;
    auto input = const_cast<unsigned char *>(static_cast<const unsigned char *>(data));
    const auto result = BCryptHash(algorithm, nullptr, 0, input, static_cast<ULONG>(size), bytes.data(), bytes.size());
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (result < 0)
        return false;

    const char alphabet[] = "0123456789abcdef";
    for (size_t i = 0; i < bytes.size(); ++i) {
        digest[i * 2] = alphabet[bytes[i] >> 4];
        digest[i * 2 + 1] = alphabet[bytes[i] & 15];
    }
    digest[64] = '\0';
    return true;
}

inline std::string fingerprint(const void *data, size_t size)
{
    char digest[65];
    if (!fingerprint_hex(data, size, digest))
        return {};
    return digest;
}
