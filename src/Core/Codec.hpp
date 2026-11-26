#pragma once
#include <CyPTChat/Core/Event.hpp>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace cyptchat::detail {
using Json = nlohmann::json;
inline Json hlc(Hlc h) { return Json::array({h.physicalMs, h.logical}); }
inline Hlc hlc(const Json& j) { return {j.at(0).get<std::int64_t>(), j.at(1).get<std::uint32_t>()}; }
inline Bytes bytes(const Json& j) {
    const auto& b = j.get_binary();
    return {b.begin(), b.end()};
}
inline std::string text(const Json& j, std::size_t max = 4096) {
    auto s = j.get<std::string>();
    if (s.size() > max || s.find('\0') != std::string::npos)
        throw std::invalid_argument("Text exceeds limit or contains NUL");
    return s;
}
inline Json channel(const Channel& c) {
    return Json::array(
        {c.id, c.guildId, c.name, static_cast<unsigned>(c.kind), c.privateChannel, c.keyEpoch});
}
inline Channel channel(const Json& j) {
    auto kind = j.at(3).get<unsigned>();
    if (kind > 1)
        throw std::invalid_argument("Unknown channel kind");
    return {text(j.at(0)),       text(j.at(1)),
            text(j.at(2)),       static_cast<ChannelKind>(kind),
            j.at(4).get<bool>(), j.at(5).get<std::uint32_t>()};
}
inline Json role(const Role& r) { return Json::array({r.id, r.guildId, r.name, r.channelId, r.permissions}); }
inline Role role(const Json& j) {
    return {text(j.at(0)), text(j.at(1)), text(j.at(2)), text(j.at(3)), j.at(4).get<PermissionsBitmask>()};
}
// Preflight definite CBOR before the recursive JSON decoder: reject deep/indefinite/huge containers.
inline Json parseCbor(std::span<const std::uint8_t> data) {
    if (data.empty() || data.size() > 2 * MaxEventBytes)
        throw std::invalid_argument("CBOR size limit");
    std::size_t pos = 0;
    auto walk = [&](auto&& self, unsigned depth) -> void {
        if (depth > 24 || pos >= data.size())
            throw std::invalid_argument("CBOR nesting/truncation");
        const auto head = data[pos++];
        const unsigned major = head >> 5, ai = head & 31;
        std::uint64_t n = ai;
        if (ai >= 24 && ai <= 27) {
            n = 0;
            const unsigned count = 1U << (ai - 24);
            if (count > data.size() - pos)
                throw std::invalid_argument("CBOR integer truncation");
            for (unsigned i = 0; i < count; ++i)
                n = (n << 8) | data[pos++];
        } else if (ai > 27)
            throw std::invalid_argument("Indefinite CBOR unsupported");
        if (major == 2 || major == 3) {
            if (n > data.size() - pos)
                throw std::invalid_argument("CBOR string truncation");
            pos += static_cast<std::size_t>(n);
        } else if (major == 4 || major == 5) {
            if (n > data.size() || (major == 5 && n > data.size() / 2))
                throw std::invalid_argument("CBOR container limit");
            for (std::uint64_t i = 0; i < n * (major == 5 ? 2U : 1U); ++i)
                self(self, depth + 1);
        } else if (major > 5 && !(major == 7 && (ai == 20 || ai == 21 || ai == 22)))
            throw std::invalid_argument("CBOR type unsupported");
    };
    walk(walk, 0);
    if (pos != data.size())
        throw std::invalid_argument("Trailing CBOR bytes");
    return Json::from_cbor(data.begin(), data.end());
}
} // namespace cyptchat::detail
