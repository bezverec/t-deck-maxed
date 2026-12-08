#pragma once

#include <array>
#include <stddef.h>
#include <stdint.h>

namespace MeshCrypto {
using Key = std::array<uint8_t, 32>;
constexpr size_t TagSize = 8;
constexpr size_t Overhead = TagSize + sizeof(uint32_t);
constexpr size_t AckProofSize = 8;

struct Random {
    int (*fill)(void*, uint8_t*, size_t);
    void* context;
};

bool validPublicKey(const Key& publicKey);
bool publicKey(const Key& privateKey, Key& result, Random random);
bool sharedKey(const Key& privateKey, const Key& peerKey, Key& result, Random random);
void wipe(Key& key);
bool encrypt(const Key& key, uint32_t from, uint32_t id, uint32_t extraNonce,
             const uint8_t* source, size_t length, uint8_t* encrypted);
bool decrypt(const Key& key, uint32_t from, uint32_t id, const uint8_t* source,
             size_t length, uint8_t* plain);
bool ackProof(const Key& key, uint32_t from, uint32_t to, uint32_t requestId,
              const uint8_t* routing, size_t length, uint8_t* proof);
}
