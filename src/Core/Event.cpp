#include "Codec.hpp"
#include <CyPTChat/Core/Event.hpp>
#include <algorithm>
#include <type_traits>

namespace cyptchat {
using detail::Json;
namespace {
Json payloadJson(const EventPayload& p) {
    return std::visit(
        [](const auto& v) -> Json {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, GuildUpsert>)
                return Json::array({v.name});
            else if constexpr (std::is_same_v<T, ChannelUpsert>)
                return detail::channel(v.channel);
            else if constexpr (std::is_same_v<T, RoleUpsert>)
                return detail::role(v.role);
            else if constexpr (std::is_same_v<T, MemberRoleAssign>)
                return Json::array({v.member, v.roleId, v.assigned});
            else if constexpr (std::is_same_v<T, MsgCreate>)
                return Json::array(
                    {v.channelId, Json::binary(v.body), v.encrypted, v.keyEpoch, v.hasAttachments});
            else if constexpr (std::is_same_v<T, MsgEdit>)
                return Json::array({v.messageId, v.channelId, Json::binary(v.body), v.encrypted, v.keyEpoch,
                                    v.hasAttachments});
            else if constexpr (std::is_same_v<T, MsgDelete>)
                return Json::array({v.messageId, v.channelId});
            else if constexpr (std::is_same_v<T, ReactionToggle>)
                return Json::array({v.messageId, v.channelId, v.emoji, v.enabled});
            else
                return Json::array({v.channelId, v.recipient, v.epoch, Json::binary(v.envelope)});
        },
        p);
}
EventPayload payload(unsigned kind, const Json& j) {
    switch (kind) {
    case 0:
        return GuildUpsert{detail::text(j.at(0))};
    case 1:
        return ChannelUpsert{detail::channel(j)};
    case 2:
        return RoleUpsert{detail::role(j)};
    case 3:
        return MemberRoleAssign{detail::text(j.at(0)), detail::text(j.at(1)), j.at(2).get<bool>()};
    case 4:
        return MsgCreate{detail::text(j.at(0)), detail::bytes(j.at(1)), j.at(2).get<bool>(),
                         j.at(3).get<std::uint32_t>(), j.at(4).get<bool>()};
    case 5:
        return MsgEdit{detail::text(j.at(0)), detail::text(j.at(1)),        detail::bytes(j.at(2)),
                       j.at(3).get<bool>(),   j.at(4).get<std::uint32_t>(), j.at(5).get<bool>()};
    case 6:
        return MsgDelete{detail::text(j.at(0)), detail::text(j.at(1))};
    case 7:
        return ReactionToggle{detail::text(j.at(0)), detail::text(j.at(1)), detail::text(j.at(2), 128),
                              j.at(3).get<bool>()};
    case 8:
        return ChannelKeyShare{detail::text(j.at(0)), detail::text(j.at(1)), j.at(2).get<std::uint32_t>(),
                               detail::bytes(j.at(3))};
    default:
        throw std::invalid_argument("Unknown event kind");
    }
}
Json unsignedEvent(const Event& e) {
    return Json::array({"CyPTChat/event/1", e.guildId, e.authorId(), detail::hlc(e.time), e.sequence,
                        e.payload.index(), payloadJson(e.payload)});
}
std::string eventId(const Event& e) {
    auto bytes = signingBytes(e);
    bytes.insert(bytes.end(), e.signature.begin(), e.signature.end());
    return digest(bytes);
}
} // namespace
std::string Event::channelId() const {
    return std::visit(
        [](const auto& v) -> std::string {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, ChannelUpsert>)
                return v.channel.id;
            else if constexpr (std::is_same_v<T, RoleUpsert>)
                return v.role.channelId;
            else if constexpr (requires { v.channelId; })
                return v.channelId;
            else
                return {};
        },
        payload);
}
bool Event::isControl() const noexcept { return payload.index() < 4 || payload.index() == 8; }
Bytes signingBytes(const Event& e) { return Json::to_cbor(unsignedEvent(e)); }
Bytes encodeEvent(const Event& e) {
    Json receipt = nullptr;
    if (e.authority) {
        const auto& a = *e.authority;
        receipt = Json::array({a.order, a.revision, a.controlHead, a.approved,
                               Json::binary(Bytes(a.signature.begin(), a.signature.end()))});
    }
    auto result = Json::to_cbor(Json::array(
        {unsignedEvent(e), Json::binary(Bytes(e.signature.begin(), e.signature.end())), receipt}));
    if (result.size() > MaxEventBytes)
        throw std::invalid_argument("Event exceeds size limit");
    return result;
}
Event decodeEvent(std::span<const std::uint8_t> data) {
    if (data.size() > MaxEventBytes)
        throw std::invalid_argument("Event exceeds size limit");
    const auto outer = detail::parseCbor(data);
    if (!outer.is_array() || (outer.size() != 2 && outer.size() != 3))
        throw std::invalid_argument("Event envelope shape");
    const auto& j = outer.at(0);
    if (j.size() != 7 || j.at(0) != "CyPTChat/event/1")
        throw std::invalid_argument("Event version mismatch");
    Event e;
    e.guildId = detail::text(j.at(1), 256);
    auto key = unhex(detail::text(j.at(2), 64));
    auto sig = detail::bytes(outer.at(1));
    if (key.size() != 32 || sig.size() != 64)
        throw std::invalid_argument("Key/signature length");
    std::copy(key.begin(), key.end(), e.author.begin());
    std::copy(sig.begin(), sig.end(), e.signature.begin());
    e.time = detail::hlc(j.at(3));
    e.sequence = j.at(4).get<std::uint64_t>();
    e.payload = payload(j.at(5).get<unsigned>(), j.at(6));
    e.id = eventId(e);
    if (outer.size() == 3 && !outer.at(2).is_null()) {
        const auto& a = outer.at(2);
        if (!a.is_array() || a.size() != 5)
            throw std::invalid_argument("Authority receipt shape");
        AuthorityReceipt r;
        r.order = a.at(0).get<std::uint64_t>();
        r.revision = a.at(1).get<std::uint64_t>();
        r.controlHead = detail::text(a.at(2), 64);
        r.approved = a.at(3).get<bool>();
        auto signature = detail::bytes(a.at(4));
        if (signature.size() != 64)
            throw std::invalid_argument("Authority signature length");
        std::copy(signature.begin(), signature.end(), r.signature.begin());
        e.authority = r;
    }
    // Reject alternate encodings; the signature always covers the one canonical representation.
    if (outer.size() == 3 && encodeEvent(e) != Bytes(data.begin(), data.end()))
        throw std::invalid_argument("Noncanonical event encoding");
    return e;
}
void signEvent(Event& e, const Identity& id) {
    e.authority.reset();
    e.author = id.publicKey();
    e.signature = id.sign(signingBytes(e));
    e.id = eventId(e);
}
Bytes authoritySigningBytes(const Event& e, const AuthorityReceipt& r) {
    return Json::to_cbor(Json::array({"CyPTChat/authority/2", e.guildId, e.id, e.isControl(), r.order,
                                      r.revision, r.controlHead, r.approved}));
}
bool verifyAuthority(const Event& e, const PublicKey& root) {
    if (!e.authority)
        return false;
    const auto& r = *e.authority;
    if (r.order == 0 || r.order > INT64_MAX || r.revision > INT64_MAX ||
        (r.revision == 0 && !r.controlHead.empty()))
        return false;
    if (!r.controlHead.empty()) {
        try {
            if (unhex(r.controlHead).size() != 32)
                return false;
        } catch (...) {
            return false;
        }
    }
    return Identity::verify(root, authoritySigningBytes(e, r), r.signature);
}
bool verifyEvent(const Event& e) {
    try {
        return !e.guildId.empty() && e.sequence > 0 && e.sequence <= INT64_MAX && e.time.physicalMs >= 0 &&
               e.time.physicalMs < INT64_MAX && encodeEvent(e).size() <= MaxEventBytes &&
               e.id == eventId(e) && Identity::verify(e.author, signingBytes(e), e.signature);
    } catch (...) {
        return false;
    }
}
Bytes encodeMessageBody(const std::string& markdown, const std::vector<AttachmentRef>& refs) {
    if (markdown.size() > 256 * 1024 || refs.size() > 32)
        throw std::invalid_argument("Message content limit");
    Json arr = Json::array();
    for (const auto& a : refs) {
        if (a.id.empty() || a.blake3Hash.size() != 64 || unhex(a.blake3Hash).size() != 32 ||
            a.name.size() > 256 || a.mime.size() > 128 || a.thumbnail.size() > 16 * 1024)
            throw std::invalid_argument("Invalid attachment metadata");
        arr.push_back(Json::array({a.id, a.blake3Hash, a.name, a.mime, a.size, Json::binary(a.thumbnail)}));
    }
    return Json::to_cbor(Json::array({markdown, arr}));
}
void decodeMessageBody(std::span<const std::uint8_t> data, std::string& markdown,
                       std::vector<AttachmentRef>& refs) {
    const auto j = detail::parseCbor(data);
    markdown = detail::text(j.at(0), 256 * 1024);
    refs.clear();
    if (!j.at(1).is_array() || j.at(1).size() > 32)
        throw std::invalid_argument("Attachment count");
    for (const auto& a : j.at(1))
        refs.push_back({detail::text(a.at(0)), detail::text(a.at(1), 64), detail::text(a.at(2), 256),
                        detail::text(a.at(3), 128), a.at(4).get<std::uint64_t>(), detail::bytes(a.at(5))});
    (void)encodeMessageBody(markdown, refs);
}
bool contains(const StateVector& state, const std::string& author, std::uint64_t seq) {
    const auto it = state.find(author);
    if (it == state.end())
        return false;
    return std::any_of(it->second.begin(), it->second.end(),
                       [&](auto r) { return r.first <= seq && seq <= r.last; });
}
} // namespace cyptchat
