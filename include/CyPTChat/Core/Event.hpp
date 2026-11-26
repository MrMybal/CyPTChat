#pragma once
#include <CyPTChat/Core/Model.hpp>
#include <variant>

namespace cyptchat {
struct GuildUpsert {
    std::string name;
};
struct ChannelUpsert {
    Channel channel;
};
struct RoleUpsert {
    Role role;
};
struct MemberRoleAssign {
    std::string member, roleId;
    bool assigned{true};
};
/// For private channels body is an authenticated encrypted CBOR payload of markdown and attachments.
struct MsgCreate {
    std::string channelId;
    Bytes body;
    bool encrypted{};
    std::uint32_t keyEpoch{};
    bool hasAttachments{};
};
struct MsgEdit {
    std::string messageId, channelId;
    Bytes body;
    bool encrypted{};
    std::uint32_t keyEpoch{};
    bool hasAttachments{};
};
struct MsgDelete {
    std::string messageId, channelId;
};
/// Explicit desired state makes repeated/reordered reaction operations deterministic.
struct ReactionToggle {
    std::string messageId, channelId, emoji;
    bool enabled{true};
};
/// Signed distribution event. The recipient identity is also the encryption identity.
struct ChannelKeyShare {
    std::string channelId, recipient;
    std::uint32_t epoch{};
    Bytes envelope;
};
using EventPayload = std::variant<GuildUpsert, ChannelUpsert, RoleUpsert, MemberRoleAssign, MsgCreate,
                                  MsgEdit, MsgDelete, ReactionToggle, ChannelKeyShare>;
/// Owner-signed decision. Control revisions form a hash chain; order is monotonic per guild.
/// A message's HLC never grants authority. Offline proposals have no receipt and remain pending.
struct AuthorityReceipt {
    std::uint64_t order{}, revision{};
    std::string controlHead;
    bool approved{};
    Signature signature{};
    auto operator<=>(const AuthorityReceipt&) const = default;
};
/// Indexed replication metadata; inspecting this never decodes a message body.
struct EventSummary {
    std::string id, author, guildId, channelId;
    Hlc time{};
    std::uint64_t sequence{}, authorityOrder{};
    bool control{}, hasReceipt{}, approved{}, accepted{};
};
/// Immutable once signed. ID covers canonical unsigned bytes and the Ed25519 signature.
struct Event {
    std::string id, guildId;
    PublicKey author{};
    Hlc time{};
    std::uint64_t sequence{};
    EventPayload payload;
    Signature signature{};
    std::optional<AuthorityReceipt> authority;
    [[nodiscard]] std::string authorId() const { return hex(author); }
    [[nodiscard]] std::string channelId() const;
    [[nodiscard]] bool isControl() const noexcept;
};
inline constexpr std::size_t MaxEventBytes = 1024 * 1024;
/// Binary protocol uses bounded CBOR arrays with a versioned signature domain separator.
[[nodiscard]] Bytes signingBytes(const Event&);
[[nodiscard]] Bytes encodeEvent(const Event&);
[[nodiscard]] Event decodeEvent(std::span<const std::uint8_t>);
void signEvent(Event&, const Identity&);
[[nodiscard]] bool verifyEvent(const Event&);
[[nodiscard]] Bytes authoritySigningBytes(const Event&, const AuthorityReceipt&);
[[nodiscard]] bool verifyAuthority(const Event&, const PublicKey& root);
[[nodiscard]] Bytes encodeMessageBody(const std::string&, const std::vector<AttachmentRef>&);
void decodeMessageBody(std::span<const std::uint8_t>, std::string&, std::vector<AttachmentRef>&);
} // namespace cyptchat
