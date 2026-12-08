#include "mesh_crypto.h"

#include <mbedtls/ccm.h>
#include <mbedtls/ecdh.h>
#include <mbedtls/md.h>
#include <mbedtls/platform_util.h>
#include <mbedtls/sha256.h>
#include <string.h>

namespace MeshCrypto {
namespace {
constexpr auto Curve = MBEDTLS_ECP_DP_CURVE25519;
constexpr size_t NonceSize = 13;

void putLe(uint8_t* bytes, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i) {
        bytes[i] = value >> (8 * i);
    }
}

void makeNonce(uint8_t* nonce, uint32_t from, uint32_t id, const uint8_t* extra)
{
    // Meshtastic PKI places the transmitted nonce word inside the packet ID slot.
    putLe(nonce, id);
    memcpy(nonce + 4, extra, sizeof(uint32_t));
    putLe(nonce + 8, from);
    nonce[12] = 0;
}

bool readPublicKey(mbedtls_ecp_group& group, mbedtls_ecp_point& point, const Key& bytes)
{
    return mbedtls_ecp_point_read_binary(&group, &point, bytes.data(), bytes.size()) == 0 &&
           mbedtls_ecp_check_pubkey(&group, &point) == 0;
}
}

bool validPublicKey(const Key& publicKey)
{
    mbedtls_ecp_group group;
    mbedtls_ecp_point point;
    mbedtls_ecp_group_init(&group);
    mbedtls_ecp_point_init(&point);
    const bool valid = mbedtls_ecp_group_load(&group, Curve) == 0 && readPublicKey(group, point, publicKey);
    mbedtls_ecp_point_free(&point);
    mbedtls_ecp_group_free(&group);
    return valid;
}

bool publicKey(const Key& privateKey, Key& result, Random random)
{
    mbedtls_ecp_keypair key;
    mbedtls_ecp_keypair_init(&key);
    size_t written = 0;
    const bool valid = mbedtls_ecp_read_key(Curve, &key, privateKey.data(), privateKey.size()) == 0 &&
                       mbedtls_ecp_mul(&key.grp, &key.Q, &key.d, &key.grp.G, random.fill, random.context) == 0 &&
                       mbedtls_ecp_point_write_binary(&key.grp, &key.Q, MBEDTLS_ECP_PF_UNCOMPRESSED, &written,
                                                      result.data(), result.size()) == 0 &&
                       written == result.size();
    mbedtls_ecp_keypair_free(&key);
    return valid;
}

bool sharedKey(const Key& privateKey, const Key& peerKey, Key& result, Random random)
{
    mbedtls_ecp_keypair key;
    mbedtls_ecp_keypair_init(&key);
    mbedtls_mpi secret;
    mbedtls_mpi_init(&secret);
    Key raw{};
    const bool valid = mbedtls_ecp_read_key(Curve, &key, privateKey.data(), privateKey.size()) == 0 &&
                       readPublicKey(key.grp, key.Q, peerKey) &&
                       mbedtls_ecdh_compute_shared(&key.grp, &secret, &key.Q, &key.d, random.fill, random.context) == 0 &&
                       mbedtls_mpi_cmp_int(&secret, 0) != 0 &&
                       mbedtls_mpi_write_binary_le(&secret, raw.data(), raw.size()) == 0 &&
                       mbedtls_sha256_ret(raw.data(), raw.size(), result.data(), 0) == 0;
    wipe(raw);
    mbedtls_mpi_free(&secret);
    mbedtls_ecp_keypair_free(&key);
    return valid;
}

void wipe(Key& key)
{
    mbedtls_platform_zeroize(key.data(), key.size());
}

bool encrypt(const Key& key, uint32_t from, uint32_t id, uint32_t extraNonce,
             const uint8_t* source, size_t length, uint8_t* encrypted)
{
    uint8_t nonce[NonceSize];
    auto* tag = encrypted + length;
    putLe(tag + TagSize, extraNonce);
    makeNonce(nonce, from, id, tag + TagSize);
    mbedtls_ccm_context ccm;
    mbedtls_ccm_init(&ccm);
    const bool valid = mbedtls_ccm_setkey(&ccm, MBEDTLS_CIPHER_ID_AES, key.data(), key.size() * 8) == 0 &&
                       mbedtls_ccm_encrypt_and_tag(&ccm, length, nonce, sizeof(nonce), nullptr, 0,
                                                   source, encrypted, tag, TagSize) == 0;
    mbedtls_ccm_free(&ccm);
    return valid;
}

bool decrypt(const Key& key, uint32_t from, uint32_t id, const uint8_t* source, size_t length, uint8_t* plain)
{
    if (length <= Overhead) {
        return false;
    }
    const size_t body = length - Overhead;
    const auto* tag = source + body;
    uint8_t nonce[NonceSize];
    makeNonce(nonce, from, id, tag + TagSize);
    mbedtls_ccm_context ccm;
    mbedtls_ccm_init(&ccm);
    const bool valid = mbedtls_ccm_setkey(&ccm, MBEDTLS_CIPHER_ID_AES, key.data(), key.size() * 8) == 0 &&
                       mbedtls_ccm_auth_decrypt(&ccm, body, nonce, sizeof(nonce), nullptr, 0,
                                                source, plain, tag, TagSize) == 0;
    mbedtls_ccm_free(&ccm);
    return valid;
}

bool ackProof(const Key& key, uint32_t from, uint32_t to, uint32_t requestId,
              const uint8_t* routing, size_t length, uint8_t* proof)
{
    uint8_t prefix[15] = {'a', 'c', 'k'};
    putLe(prefix + 3, from);
    putLe(prefix + 7, to);
    putLe(prefix + 11, requestId);
    Key digest{};
    mbedtls_md_context_t hmac;
    mbedtls_md_init(&hmac);
    const auto* hash = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    const bool valid = hash && mbedtls_md_setup(&hmac, hash, 1) == 0 &&
                       mbedtls_md_hmac_starts(&hmac, key.data(), key.size()) == 0 &&
                       mbedtls_md_hmac_update(&hmac, prefix, sizeof(prefix)) == 0 &&
                       mbedtls_md_hmac_update(&hmac, routing, length) == 0 &&
                       mbedtls_md_hmac_finish(&hmac, digest.data()) == 0;
    if (valid) {
        memcpy(proof, digest.data(), AckProofSize);
    }
    wipe(digest);
    mbedtls_md_free(&hmac);
    return valid;
}
}
