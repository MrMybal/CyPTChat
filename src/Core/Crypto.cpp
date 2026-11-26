#include <CyPTChat/Core/Crypto.hpp>
#include <algorithm>
#include <fstream>
#include <limits>
#include <monocypher.h>
#include <optional/monocypher-ed25519.h>
#include <stdexcept>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#endif

namespace cyptchat {
std::string hex(std::span<const std::uint8_t> bytes) {
    constexpr char digits[] = "0123456789abcdef";
    std::string out(bytes.size() * 2, '0');
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        out[2 * i] = digits[bytes[i] >> 4];
        out[2 * i + 1] = digits[bytes[i] & 15];
    }
    return out;
}
Bytes unhex(const std::string& text) {
    if (text.size() % 2)
        throw std::invalid_argument("Odd hex length");
    auto digit = [](char c) -> unsigned {
        if (c >= '0' && c <= '9')
            return static_cast<unsigned>(c - '0');
        if (c >= 'a' && c <= 'f')
            return static_cast<unsigned>(c - 'a' + 10);
        throw std::invalid_argument("Expected lowercase hex");
    };
    Bytes out(text.size() / 2);
    for (std::size_t i = 0; i < out.size(); ++i)
        out[i] = static_cast<std::uint8_t>(digit(text[2 * i]) * 16 + digit(text[2 * i + 1]));
    return out;
}
std::string digest(std::span<const std::uint8_t> bytes) {
    std::array<std::uint8_t, 32> hash{};
    crypto_blake2b(hash.data(), hash.size(), bytes.data(), bytes.size());
    return hex(hash);
}
void secureRandom(std::span<std::uint8_t> bytes) {
#ifdef _WIN32
    if (bytes.size() > std::numeric_limits<ULONG>::max() ||
        BCryptGenRandom(nullptr, bytes.data(), static_cast<ULONG>(bytes.size()),
                        BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
        throw std::runtime_error("OS random generator failed");
#else
    std::ifstream input("/dev/urandom", std::ios::binary);
    if (!input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
        throw std::runtime_error("OS random generator failed");
#endif
}
void secureWipe(std::span<std::uint8_t> bytes) noexcept { crypto_wipe(bytes.data(), bytes.size()); }
Identity::Identity() {
    std::array<std::uint8_t, 32> seed{};
    secureRandom(seed);
    crypto_ed25519_key_pair(secret_.data(), public_.data(), seed.data());
}
Identity::Identity(std::array<std::uint8_t, 32> seed) {
    crypto_ed25519_key_pair(secret_.data(), public_.data(), seed.data());
}
Identity::~Identity() { crypto_wipe(secret_.data(), secret_.size()); }
Identity::Identity(Identity&& other) noexcept : secret_(other.secret_), public_(other.public_) {
    crypto_wipe(other.secret_.data(), other.secret_.size());
}
Identity& Identity::operator=(Identity&& other) noexcept {
    if (this != &other) {
        crypto_wipe(secret_.data(), secret_.size());
        secret_ = other.secret_;
        public_ = other.public_;
        crypto_wipe(other.secret_.data(), other.secret_.size());
    }
    return *this;
}
Signature Identity::sign(std::span<const std::uint8_t> message) const {
    Signature result{};
    crypto_ed25519_sign(result.data(), secret_.data(), message.data(), message.size());
    return result;
}
bool Identity::verify(const PublicKey& key, std::span<const std::uint8_t> message, const Signature& sig) {
    return crypto_ed25519_check(sig.data(), key.data(), message.data(), message.size()) == 0;
}
Bytes encrypt(const ChannelKey& key, std::span<const std::uint8_t> plain, std::span<const std::uint8_t> ad) {
    Bytes out(plain.size() + 40);
    secureRandom(std::span(out).first(24));
    crypto_aead_lock(out.data() + 40, out.data() + 24, key.data(), out.data(), ad.data(), ad.size(),
                     plain.data(), plain.size());
    return out;
}
Bytes decrypt(const ChannelKey& key, std::span<const std::uint8_t> cipher, std::span<const std::uint8_t> ad) {
    if (cipher.size() < 40)
        throw std::invalid_argument("Truncated encrypted envelope");
    Bytes out(cipher.size() - 40);
    if (crypto_aead_unlock(out.data(), cipher.data() + 24, key.data(), cipher.data(), ad.data(), ad.size(),
                           cipher.data() + 40, out.size()) != 0)
        throw std::runtime_error("Encrypted envelope authentication failed");
    return out;
}
namespace {
ChannelKey derive(const std::array<std::uint8_t, 32>& secret, const PublicKey& remote,
                  const PublicKey& ephemeral, const PublicKey& recipient, const std::string& context) {
    std::array<std::uint8_t, 32> raw{};
    crypto_x25519(raw.data(), secret.data(), remote.data());
    if (std::all_of(raw.begin(), raw.end(), [](auto v) { return v == 0; }))
        throw std::invalid_argument("Low-order X25519 key");
    const std::string domain = "CyPTChat/sealed/1/" + hex(ephemeral) + hex(recipient) + context;
    ChannelKey key{};
    crypto_blake2b_keyed(key.data(), key.size(), raw.data(), raw.size(),
                         reinterpret_cast<const std::uint8_t*>(domain.data()), domain.size());
    crypto_wipe(raw.data(), raw.size());
    return key;
}
} // namespace
Bytes Identity::sealTo(const PublicKey& recipient, std::span<const std::uint8_t> data,
                       const std::string& context) {
    std::array<std::uint8_t, 32> ephemeralSecret{};
    secureRandom(ephemeralSecret);
    PublicKey ephemeral{}, remote{};
    crypto_x25519_public_key(ephemeral.data(), ephemeralSecret.data());
    crypto_eddsa_to_x25519(remote.data(), recipient.data());
    auto key = derive(ephemeralSecret, remote, ephemeral, recipient, context);
    crypto_wipe(ephemeralSecret.data(), ephemeralSecret.size());
    auto encrypted =
        encrypt(key, data, {reinterpret_cast<const std::uint8_t*>(context.data()), context.size()});
    crypto_wipe(key.data(), key.size());
    encrypted.insert(encrypted.begin(), ephemeral.begin(), ephemeral.end());
    return encrypted;
}
Bytes Identity::openSealed(std::span<const std::uint8_t> envelope, const std::string& context) const {
    if (envelope.size() < 72)
        throw std::invalid_argument("Truncated sealed envelope");
    std::array<std::uint8_t, 64> hash{};
    crypto_sha512(hash.data(), secret_.data(), 32);
    std::array<std::uint8_t, 32> scalar{};
    std::copy_n(hash.begin(), 32, scalar.begin());
    crypto_wipe(hash.data(), hash.size());
    PublicKey ephemeral{};
    std::copy_n(envelope.begin(), 32, ephemeral.begin());
    auto key = derive(scalar, ephemeral, ephemeral, public_, context);
    crypto_wipe(scalar.data(), scalar.size());
    try {
        auto result = decrypt(key, envelope.subspan(32),
                              {reinterpret_cast<const std::uint8_t*>(context.data()), context.size()});
        crypto_wipe(key.data(), key.size());
        return result;
    } catch (...) {
        crypto_wipe(key.data(), key.size());
        throw;
    }
}
} // namespace cyptchat
