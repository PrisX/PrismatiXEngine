#include "Engine/IO/Crypto.h"

#include <algorithm>
#include <string>
#include <psa/crypto.h>

namespace px::crypto {

namespace {
constexpr std::size_t kNonceSize = 12;
constexpr std::size_t kTagSize = 16;

bool EnsureCryptoInitialized() {
    static const bool initialized = psa_crypto_init() == PSA_SUCCESS;
    return initialized;
}

bool ComputeSha256(const std::uint8_t* data, std::size_t size, std::uint8_t* out,
                   std::size_t outSize) {
    if (!EnsureCryptoInitialized()) {
        return false;
    }

    std::size_t hashSize = 0;
    return psa_hash_compute(PSA_ALG_SHA_256, data, size, out, outSize, &hashSize) ==
               PSA_SUCCESS &&
           hashSize == 32;
}

bool ImportAesKey(const Key& key, psa_key_usage_t usage, mbedtls_svc_key_id_t& keyId) {
    if (!EnsureCryptoInitialized()) {
        return false;
    }

    psa_key_attributes_t attributes = psa_key_attributes_init();
    psa_set_key_type(&attributes, PSA_KEY_TYPE_AES);
    psa_set_key_bits(&attributes, key.size() * 8);
    psa_set_key_usage_flags(&attributes, usage);
    psa_set_key_algorithm(&attributes, PSA_ALG_GCM);

    const psa_status_t status = psa_import_key(&attributes, key.data(), key.size(), &keyId);
    psa_reset_key_attributes(&attributes);
    return status == PSA_SUCCESS;
}

Bytes EncryptAuthenticated(const Bytes& input,const Key& key,const Iv& iv,
                           const std::string_view context){
    Bytes seed(iv.begin(), iv.end());
    seed.insert(seed.end(), input.begin(), input.end());
    std::array<std::uint8_t, 32> digest{};
    if (!ComputeSha256(seed.data(), seed.size(), digest.data(), digest.size())) return {};
    mbedtls_svc_key_id_t keyId = MBEDTLS_SVC_KEY_ID_INIT;
    if(!ImportAesKey(key,PSA_KEY_USAGE_ENCRYPT,keyId))return {};
    Bytes output(kNonceSize + input.size() + kTagSize);
    std::copy_n(digest.begin(), kNonceSize, output.begin());
    std::size_t written = 0;
    const psa_status_t status = psa_aead_encrypt(
        keyId, PSA_ALG_GCM, output.data(), kNonceSize, reinterpret_cast<const std::uint8_t*>(context.data()),
        context.size(), input.data(), input.size(), output.data() + kNonceSize, output.size() - kNonceSize, &written);
    psa_destroy_key(keyId);
    if (status != PSA_SUCCESS) return {};
    output.resize(kNonceSize + written);
    return output;
}
Bytes DecryptAuthenticated(const Bytes& input,const Key& key,const Iv& iv,
                           const std::string_view context){
    (void)iv;
    if (input.size() < kNonceSize + kTagSize) return {};
    mbedtls_svc_key_id_t keyId = MBEDTLS_SVC_KEY_ID_INIT;
    if (!ImportAesKey(key, PSA_KEY_USAGE_DECRYPT, keyId)) return {};
    Bytes output(input.size() - kNonceSize - kTagSize);
    std::size_t written = 0;
    const psa_status_t status = psa_aead_decrypt(
        keyId, PSA_ALG_GCM, input.data(), kNonceSize, reinterpret_cast<const std::uint8_t*>(context.data()),
        context.size(), input.data() + kNonceSize, input.size() - kNonceSize, output.data(), output.size(), &written);
    psa_destroy_key(keyId);
    if (status != PSA_SUCCESS) return {};
    output.resize(written);
    return output;
}
}

Key DeriveKey(std::string_view passphrase) {
    Key key{};
    ComputeSha256(reinterpret_cast<const std::uint8_t*>(passphrase.data()), passphrase.size(),
                  key.data(), key.size());
    return key;
}

Iv DeriveIv(std::string_view salt) {
    std::array<std::uint8_t, 32> digest{};
    ComputeSha256(reinterpret_cast<const std::uint8_t*>(salt.data()), salt.size(), digest.data(),
                  digest.size());
    Iv iv{};
    for (std::size_t i = 0; i < iv.size(); ++i) {
        iv[i] = static_cast<std::uint8_t>(digest[i] ^ digest[i + iv.size()]);
    }
    return iv;
}

Bytes Encrypt(const Bytes& plain, const Key& key, const Iv& iv) {
    return EncryptAuthenticated(plain,key,iv,{});
}

Bytes Decrypt(const Bytes& cipher, const Key& key, const Iv& iv) {
    return DecryptAuthenticated(cipher,key,iv,{});
}

Bytes EncryptRecord(const Bytes& plain, const Key& key, const Iv& iv,
                    const std::string_view context) {
    return EncryptAuthenticated(plain, key, iv, context);
}

Bytes DecryptRecord(const Bytes& cipher, const Key& key, const Iv& iv,
                    const std::string_view context) {
    return DecryptAuthenticated(cipher, key, iv, context);
}

std::uint64_t HashPath(std::string_view path) {
    std::uint64_t hash = 1469598103934665603ULL;
    for (char c : path) {
        hash ^= static_cast<std::uint8_t>(c);
        hash *= 1099511628211ULL;
    }
    return hash;
}

std::uint32_t Crc32(const std::uint8_t* data, std::size_t size) {
    return ~UpdateCrc32(0xffffffffu, data, size);
}

std::uint32_t UpdateCrc32(std::uint32_t state, const std::uint8_t* data,
                          std::size_t size) {
    // Slicing-by-8: every archive read verifies its payload, so the
    // byte-at-a-time loop was a measurable share of each asset load.
    static constexpr auto tables = [] {
        std::array<std::array<std::uint32_t, 256>, 8> values{};
        for (std::uint32_t index = 0; index < 256; ++index) {
            std::uint32_t crc = index;
            for (int bit = 0; bit < 8; ++bit)
                crc = (crc >> 1u) ^ (0xedb88320u & (0u - (crc & 1u)));
            values[0][index] = crc;
        }
        for (std::uint32_t index = 0; index < 256; ++index)
            for (std::size_t slice = 1; slice < 8; ++slice) {
                const std::uint32_t previous = values[slice - 1][index];
                values[slice][index] =
                    (previous >> 8u) ^ values[0][previous & 0xffu];
            }
        return values;
    }();
    while (size >= 8) {
        const std::uint32_t low =
            state ^ (static_cast<std::uint32_t>(data[0]) |
                     static_cast<std::uint32_t>(data[1]) << 8u |
                     static_cast<std::uint32_t>(data[2]) << 16u |
                     static_cast<std::uint32_t>(data[3]) << 24u);
        state = tables[7][low & 0xffu] ^ tables[6][(low >> 8u) & 0xffu] ^
                tables[5][(low >> 16u) & 0xffu] ^ tables[4][low >> 24u] ^
                tables[3][data[4]] ^ tables[2][data[5]] ^
                tables[1][data[6]] ^ tables[0][data[7]];
        data += 8;
        size -= 8;
    }
    for (std::size_t index = 0; index < size; ++index)
        state = (state >> 8u) ^ tables[0][(state ^ data[index]) & 0xffu];
    return state;
}

std::string Sha256Hex(const std::string_view value) {
    std::array<std::uint8_t, 32> digest{};
    if (!ComputeSha256(reinterpret_cast<const std::uint8_t*>(value.data()),
                       value.size(), digest.data(), digest.size())) {
        return {};
    }
    static constexpr char hex[] = "0123456789abcdef";
    std::string result;
    result.reserve(digest.size() * 2);
    for (const std::uint8_t byte : digest) {
        result.push_back(hex[byte >> 4u]);
        result.push_back(hex[byte & 0x0fu]);
    }
    return result;
}

}
