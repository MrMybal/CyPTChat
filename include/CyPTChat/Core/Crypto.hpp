#pragma once
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace cyptchat {
using Bytes = std::vector<std::uint8_t>;
using PublicKey = std::array<std::uint8_t, 32>;
using Signature = std::array<std::uint8_t, 64>;
using ChannelKey = std::array<std::uint8_t, 32>;
/// Hex conversion rejects malformed input; digest is BLAKE2b-256 (attachment hashes use BLAKE3).
[[nodiscard]] std::string hex(std::span<const std::uint8_t> bytes);
[[nodiscard]] Bytes unhex(const std::string& text);
[[nodiscard]] std::string digest(std::span<const std::uint8_t> bytes);
void secureRandom(std::span<std::uint8_t> bytes);
/// Erase caller-owned sensitive buffers through Monocypher's optimizer-resistant wipe.
void secureWipe(std::span<std::uint8_t> bytes) noexcept;
/// Move-only Ed25519 identity. Secret memory is wiped on destruction. Persist seeds in a host keystore.
class Identity {
  public:
    Identity();
    explicit Identity(std::array<std::uint8_t, 32> seed);
    ~Identity();
    Identity(Identity&&) noexcept;
    Identity& operator=(Identity&&) noexcept;
    Identity(const Identity&) = delete;
    Identity& operator=(const Identity&) = delete;
    [[nodiscard]] const PublicKey& publicKey() const noexcept { return public_; }
    [[nodiscard]] std::string peerId() const { return hex(public_); }
    [[nodiscard]] Signature sign(std::span<const std::uint8_t> message) const;
    [[nodiscard]] static bool verify(const PublicKey&, std::span<const std::uint8_t>, const Signature&);
    /// Anonymous X25519 sealed envelope bound to the recipient's Ed25519 identity and context.
    [[nodiscard]] static Bytes sealTo(const PublicKey&, std::span<const std::uint8_t>,
                                      const std::string& context);
    [[nodiscard]] Bytes openSealed(std::span<const std::uint8_t>, const std::string& context) const;

  private:
    std::array<std::uint8_t, 64> secret_{};
    PublicKey public_{};
};
/// XChaCha20-Poly1305 envelope: nonce[24], MAC[16], ciphertext. Throws on authentication failure.
[[nodiscard]] Bytes encrypt(const ChannelKey&, std::span<const std::uint8_t>,
                            std::span<const std::uint8_t> ad = {});
[[nodiscard]] Bytes decrypt(const ChannelKey&, std::span<const std::uint8_t>,
                            std::span<const std::uint8_t> ad = {});
} // namespace cyptchat
