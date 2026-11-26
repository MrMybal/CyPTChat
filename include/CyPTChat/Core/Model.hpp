#pragma once
#include <CyPTChat/Core/Crypto.hpp>
#include <CyPTChat/Core/Hlc.hpp>
#include <map>
#include <optional>

namespace cyptchat {
using PermissionsBitmask = std::uint64_t;
namespace permissions {
inline constexpr PermissionsBitmask VIEW_CHANNEL = 1ULL << 0;
inline constexpr PermissionsBitmask SEND_MESSAGES = 1ULL << 1;
inline constexpr PermissionsBitmask ATTACH_FILES = 1ULL << 2;
inline constexpr PermissionsBitmask MANAGE_MESSAGES = 1ULL << 3;
inline constexpr PermissionsBitmask MANAGE_CHANNELS = 1ULL << 4;
inline constexpr PermissionsBitmask MANAGE_ROLES = 1ULL << 5;
inline constexpr PermissionsBitmask CONNECT_VOICE = 1ULL << 6;
inline constexpr PermissionsBitmask SCREEN_SHARE = 1ULL << 7;
inline constexpr PermissionsBitmask ADMINISTRATOR = 1ULL << 8;
inline constexpr PermissionsBitmask ALL = (1ULL << 9) - 1;
} // namespace permissions
/// References contain metadata only. blake3Hash is a full 32-byte lowercase hex content hash.
struct AttachmentRef {
    std::string id, blake3Hash, name, mime;
    std::uint64_t size{};
    Bytes thumbnail; ///< Bounded to 16 KiB; encrypted together with private message content.
};
struct Guild {
    std::string id, name, owner;
};
enum class ChannelKind : std::uint8_t { Text, Voice };
struct Channel {
    std::string id, guildId, name;
    ChannelKind kind{ChannelKind::Text};
    bool privateChannel{};
    std::uint32_t keyEpoch{}; ///< Increment on member removal; distribute a fresh random key.
};
/// Empty channelId scopes a role to the whole guild. No implicit everyone privileges.
struct Role {
    std::string id, guildId, name, channelId;
    PermissionsBitmask permissions{};
};
struct Message {
    std::string id, channelId, author, markdown;
    Hlc created{}, modified{};
    bool deleted{}, encrypted{}, locked{};
    std::vector<AttachmentRef> attachments;
    std::map<std::string, std::vector<std::string>> reactions;
};
/// Stable exclusive cursor; event ID breaks equal-HLC ties without skipping messages.
struct HistoryCursor {
    Hlc time{Hlc::maximum()};
    std::string messageId;
};
struct HistoryPage {
    std::vector<Message> messages;
    std::optional<HistoryCursor> next;
};
struct AttachmentLocation {
    std::string guildId, channelId, messageId;
    AttachmentRef attachment;
};
/// Inclusive author sequence ranges retain holes after selective history replication.
struct SequenceRange {
    std::uint64_t first{}, last{};
    auto operator<=>(const SequenceRange&) const = default;
};
using StateVector = std::map<std::string, std::vector<SequenceRange>>;
[[nodiscard]] bool contains(const StateVector&, const std::string& author, std::uint64_t sequence);
} // namespace cyptchat
