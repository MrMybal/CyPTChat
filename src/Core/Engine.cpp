#include "Storage/StorageImpl.hpp"
#include <CyPTChat/Core/Engine.hpp>
#include <algorithm>
#include <monocypher.h>
#include <set>
#include <tuple>
#include <atomic>

namespace cyptchat {
namespace {
using detail::Candidate;
using detail::Statement;
using detail::StoredMessage;
using P = PermissionsBitmask;
// libc++ in several supported NDK/Apple toolchains lacks atomic<shared_ptr>.
// Publish immutable state behind a short, separate mutex; never hold it during SQLite/crypto work.
template <class T> class PublishedSnapshot {
  public:
    void store(std::shared_ptr<const T> value) {
        std::lock_guard lock(mutex_);
        value_.swap(value);
    }
    [[nodiscard]] std::shared_ptr<const T> load() const {
        std::lock_guard lock(mutex_);
        return value_;
    }

  private:
    mutable std::mutex mutex_;
    std::shared_ptr<const T> value_;
};
struct Grant {
    std::string issuer, member, role;
};
struct State {
    std::map<std::string, Guild> guilds;
    std::map<std::string, Channel> channels;
    std::map<std::string, Role> roles;
    std::map<std::pair<std::string, std::string>, Grant> grants;
    std::map<std::string, StoredMessage> messages;
    std::map<std::string, std::uint32_t> keyBarriers;
    std::map<std::pair<std::string, std::string>, std::uint64_t> revokedView;
};
P perms(const State& state, const std::string& member, const std::string& guild, const std::string& channel,
        std::set<std::string>& visiting) {
    auto g = state.guilds.find(guild);
    if (g == state.guilds.end())
        return 0;
    if (g->second.owner == member)
        return permissions::ALL;
    if (visiting.size() >= 32 || !visiting.insert(member).second)
        return 0;
    P result = 0;
    for (const auto& [key, grant] : state.grants) {
        (void)key;
        if (grant.member != member)
            continue;
        auto r = state.roles.find(grant.role);
        if (r == state.roles.end() || r->second.guildId != guild ||
            (!r->second.channelId.empty() && r->second.channelId != channel))
            continue;
        const auto authority = perms(state, grant.issuer, guild, r->second.channelId, visiting);
        if ((authority & permissions::MANAGE_ROLES) && (r->second.permissions & ~authority) == 0)
            result |= r->second.permissions;
    }
    visiting.erase(member);
    return (result & permissions::ADMINISTRATOR) ? permissions::ALL : result;
}
P perms(const State& s, const std::string& member, const std::string& guild,
        const std::string& channel = {}) {
    std::set<std::string> visiting;
    return perms(s, member, guild, channel, visiting);
}
struct Decision {
    EventStatus status;
    std::string reason;
};
Decision accepted() { return {EventStatus::Accepted, {}}; }
Decision rejected(std::string reason) { return {EventStatus::Rejected, std::move(reason)}; }
Decision pending(std::string reason) { return {EventStatus::Pending, std::move(reason)}; }
bool validId(const std::string& id) {
    return !id.empty() && id.size() <= 256 && id.find('\0') == std::string::npos;
}
bool validPeer(const std::string& id) {
    try {
        return unhex(id).size() == 32;
    } catch (...) {
        return false;
    }
}
Decision apply(State& s, const Event& e, const std::map<std::string, PublicKey>& roots) {
    const auto root = roots.find(e.guildId);
    if (root == roots.end())
        return rejected("Guild root is not pinned");
    const auto author = e.authorId();
    if (auto p = std::get_if<GuildUpsert>(&e.payload)) {
        if (e.author != root->second || !validId(e.guildId) || p->name.empty() || p->name.size() > 256)
            return rejected("Only pinned owner may create/update guild");
        s.guilds[e.guildId] = {e.guildId, p->name, author};
        return accepted();
    }
    if (!s.guilds.contains(e.guildId))
        return pending("Missing guild genesis");
    if (auto p = std::get_if<ChannelUpsert>(&e.payload)) {
        const auto& c = p->channel;
        if (c.guildId != e.guildId || !validId(c.id) || c.name.empty() || c.name.size() > 256)
            return rejected("Invalid channel");
        if (!(perms(s, author, e.guildId, c.id) & permissions::MANAGE_CHANNELS))
            return rejected("MANAGE_CHANNELS required");
        auto old = s.channels.find(c.id);
        if (old != s.channels.end() &&
            (old->second.guildId != c.guildId || old->second.privateChannel != c.privateChannel ||
             c.keyEpoch < old->second.keyEpoch))
            return rejected("Channel identity/privacy immutable; key epoch cannot decrease");
        if ((c.privateChannel && c.keyEpoch == 0) || (!c.privateChannel && c.keyEpoch != 0))
            return rejected("Invalid channel key epoch");
        s.channels[c.id] = c;
        if (s.keyBarriers.contains(c.id) && c.keyEpoch >= s.keyBarriers.at(c.id))
            s.keyBarriers.erase(c.id);
        return accepted();
    }
    if (auto p = std::get_if<RoleUpsert>(&e.payload)) {
        const auto& r = p->role;
        if (r.guildId != e.guildId || !validId(r.id) || r.name.empty() || r.name.size() > 256 ||
            (r.permissions & ~permissions::ALL))
            return rejected("Invalid role");
        auto existing = s.roles.find(r.id);
        if (existing != s.roles.end() &&
            (existing->second.guildId != e.guildId || existing->second.channelId != r.channelId))
            return rejected("Role scope is immutable");
        if (!r.channelId.empty() &&
            (!s.channels.contains(r.channelId) || s.channels.at(r.channelId).guildId != e.guildId))
            return pending("Missing scoped channel");
        const auto authority = perms(s, author, e.guildId, r.channelId);
        if (!(authority & permissions::MANAGE_ROLES) || (r.permissions & ~authority))
            return rejected("Role delegation exceeds issuer authority");
        s.roles[r.id] = r;
        return accepted();
    }
    if (auto p = std::get_if<MemberRoleAssign>(&e.payload)) {
        auto r = s.roles.find(p->roleId);
        if (r == s.roles.end())
            return pending("Missing role");
        if (r->second.guildId != e.guildId || !validPeer(p->member))
            return rejected("Invalid role/member guild");
        const auto authority = perms(s, author, e.guildId, r->second.channelId);
        if (!(authority & permissions::MANAGE_ROLES) || (r->second.permissions & ~authority))
            return rejected("Role assignment exceeds issuer authority");
        const auto key = std::make_pair(p->member, p->roleId);
        if (p->assigned) {
            if (author == p->member && author != hex(root->second))
                return rejected("Self-delegation cannot establish a trust chain");
            s.grants[key] = {author, p->member, p->roleId};
        } else
            s.grants.erase(key);
        return accepted();
    }
    const auto channel = e.channelId();
    auto c = s.channels.find(channel);
    if (c == s.channels.end())
        return pending("Missing channel");
    if (c->second.guildId != e.guildId)
        return rejected("Cross-guild channel reference");
    const auto authority = perms(s, author, e.guildId, channel);
    if (!(authority & permissions::VIEW_CHANNEL))
        return rejected("VIEW_CHANNEL required");
    if (auto p = std::get_if<ChannelKeyShare>(&e.payload)) {
        if (!(authority & permissions::MANAGE_CHANNELS) || !c->second.privateChannel ||
            p->epoch != c->second.keyEpoch || !validPeer(p->recipient) || p->envelope.size() != 104)
            return rejected("Invalid channel key share");
        if (!(perms(s, p->recipient, e.guildId, channel) & permissions::VIEW_CHANNEL))
            return rejected("Key recipient is unauthorized");
        return accepted();
    }
    auto validateBody = [&](const auto& p) -> Decision {
        if (c->second.privateChannel && s.keyBarriers.contains(channel))
            return rejected("Private channel requires key rotation after revocation");
        if (!(authority & permissions::SEND_MESSAGES) || c->second.kind != ChannelKind::Text)
            return rejected("SEND_MESSAGES on text channel required");
        if (p.encrypted != c->second.privateChannel || p.keyEpoch != c->second.keyEpoch)
            return rejected("Channel encryption/epoch mismatch");
        if (p.hasAttachments && !(authority & permissions::ATTACH_FILES))
            return rejected("ATTACH_FILES required");
        if (p.encrypted) {
            if (p.body.size() < 40)
                return rejected("Truncated ciphertext");
        } else {
            try {
                std::string text;
                std::vector<AttachmentRef> refs;
                decodeMessageBody(p.body, text, refs);
                if (p.hasAttachments != !refs.empty())
                    return rejected("Attachment declaration mismatch");
            } catch (const std::exception& error) {
                return rejected(error.what());
            }
        }
        return accepted();
    };
    if (auto p = std::get_if<MsgCreate>(&e.payload)) {
        const auto decision = validateBody(*p);
        if (decision.status != EventStatus::Accepted)
            return decision;
        Message m;
        m.id = e.id;
        m.channelId = channel;
        m.author = author;
        m.created = e.time;
        m.modified = e.time;
        m.encrypted = p->encrypted;
        s.messages[e.id] = {std::move(m), p->body, p->keyEpoch, e.guildId, p->hasAttachments};
        return accepted();
    }
    const auto target = std::visit(
        [](const auto& p) -> std::string {
            if constexpr (requires { p.messageId; })
                return p.messageId;
            else
                return {};
        },
        e.payload);
    auto m = s.messages.find(target);
    if (m == s.messages.end())
        return pending("Missing message create");
    if (m->second.view.channelId != channel || m->second.guildId != e.guildId)
        return rejected("Cross-channel message reference");
    if (auto p = std::get_if<MsgEdit>(&e.payload)) {
        if (m->second.view.author != author)
            return rejected("Only message author may edit");
        const auto decision = validateBody(*p);
        if (decision.status != EventStatus::Accepted)
            return decision;
        if (m->second.view.deleted)
            return rejected("Deleted messages cannot be edited");
        m->second.body = p->body;
        m->second.epoch = p->keyEpoch;
        m->second.hasAttachments = p->hasAttachments;
        m->second.view.modified = e.time;
        return accepted();
    }
    if (std::holds_alternative<MsgDelete>(e.payload)) {
        if (m->second.view.author == author ? !(authority & permissions::SEND_MESSAGES)
                                            : !(authority & permissions::MANAGE_MESSAGES))
            return rejected("Message deletion unauthorized");
        m->second.view.deleted = true;
        m->second.view.modified = e.time;
        return accepted();
    }
    if (auto p = std::get_if<ReactionToggle>(&e.payload)) {
        if (!(authority & permissions::SEND_MESSAGES) || p->emoji.empty() || p->emoji.size() > 128 ||
            m->second.view.deleted)
            return rejected("Invalid reaction");
        auto& peers = m->second.view.reactions[p->emoji];
        std::erase(peers, author);
        if (p->enabled)
            peers.push_back(author);
        std::sort(peers.begin(), peers.end());
        if (peers.empty())
            m->second.view.reactions.erase(p->emoji);
        return accepted();
    }
    return rejected("Unknown event");
}
std::string keyContext(const std::string& channel, std::uint32_t epoch) {
    return "CyPTChat/channel-key/1/" + channel + "/" + std::to_string(epoch);
}
Bytes bodyAd(const std::string& guild, const std::string& channel, std::uint32_t epoch) {
    return detail::Json::to_cbor(detail::Json::array({"CyPTChat/body/1", guild, channel, epoch}));
}
} // namespace
class Engine::Impl {
  public:
    struct Head {
        std::uint64_t revision{}, order{};
        std::string id;
    };
    Impl(Identity id, EngineOptions o)
        : identity(std::move(id)), options(std::move(o)), clock(options.now), storage(options.database) {
        if (options.maximumFutureSkewMs < 0 || !options.maximumCandidates)
            throw std::invalid_argument("Invalid engine limits");
        {
            Statement persisted(
                storage.impl_->db,
                "SELECT data,status,reason FROM events ORDER BY physical,logical,author,seq,id");
            while (persisted.step()) {
                Candidate c{decodeEvent(persisted.blob(0)), static_cast<EventStatus>(persisted.integer(1)),
                            persisted.text(2)};
                if (!verifyEvent(c.event))
                    throw std::runtime_error("Invalid persisted author signature");
                clock.restore(c.event.time);
                if (c.event.author == identity.publicKey())
                    sequence = std::max(sequence, c.event.sequence);
                if (c.event.authority && options.guildRoots.contains(c.event.guildId) &&
                    verifyAuthority(c.event, options.guildRoots.at(c.event.guildId)))
                    decisionOrder[c.event.guildId] =
                        std::max(decisionOrder[c.event.guildId], c.event.authority->order);
                releasePayload(c.event);
                known[c.event.id] = std::move(c);
            }
        }
        {
            Statement local(storage.impl_->db, "SELECT seq,physical,logical FROM local_state WHERE owner=?");
            local.bind(1, identity.peerId());
            if (local.step()) {
                sequence = std::max(sequence, static_cast<std::uint64_t>(local.integer(0)));
                clock.restore({local.integer(1), static_cast<std::uint32_t>(local.integer(2))});
            }
        }
        rebuild();
        loadKeys();
        indexAll();
        publishAuthorization();
        orderView.store(std::make_shared<const std::map<std::string, std::uint64_t>>(decisionOrder));
    }
    ~Impl() {
        for (auto& [id, key] : keys) {
            (void)id;
            secureWipe(key);
        }
    }
    static State security(const State& source) {
        State out;
        out.guilds = source.guilds;
        out.channels = source.channels;
        out.roles = source.roles;
        out.grants = source.grants;
        out.keyBarriers = source.keyBarriers;
        out.revokedView = source.revokedView;
        return out;
    }
    State atRevision(const std::string& guild, std::uint64_t revision) const {
        if (heads.contains(guild) && heads.at(guild).revision == revision)
            return security(state);
        State result;
        auto it = controls.find(guild);
        if (it == controls.end())
            return result;
        for (const auto& e : it->second) {
            if (e.authority->revision > revision)
                break;
            (void)apply(result, e, options.guildRoots);
        }
        return result;
    }
    State trial(const Event& e) const {
        auto result = e.authority && e.authority->approved && !e.isControl()
                          ? atRevision(e.guildId, e.authority->revision)
                          : security(state);
        const auto target = std::visit(
            [](const auto& value) -> std::string {
                if constexpr (requires { value.messageId; })
                    return value.messageId;
                else
                    return {};
            },
            e.payload);
        if (auto it = state.messages.find(target); it != state.messages.end()) {
            result.messages[target] = it->second;
            if (result.messages[target].body.empty()) {
                Statement q(storage.impl_->db, "SELECT body FROM messages WHERE id=?");
                q.bind(1, target);
                if (q.step())
                    result.messages[target].body = q.blob(0);
            }
        }
        return result;
    }
    bool sequenceUsed(const Event& e) const {
        Statement q(storage.impl_->db,
                    "SELECT id FROM events WHERE author=? AND seq=? AND status=0 AND id<>? LIMIT 1");
        q.bind(1, e.authorId());
        q.bind(2, static_cast<std::int64_t>(e.sequence));
        q.bind(3, e.id);
        return q.step();
    }
    void publishAuthorization() { authorization.store(std::make_shared<const State>(security(state))); }
    static void releasePayload(Event& e) {
        std::visit(
            [](auto& p) {
                if constexpr (requires { p.body; }) {
                    Bytes empty;
                    p.body.swap(empty);
                }
            },
            e.payload);
    }
    bool linked(const Event& e) const {
        if (!e.authority)
            return false;
        const auto& r = *e.authority;
        const auto it = heads.find(e.guildId);
        const Head h = it == heads.end() ? Head{} : it->second;
        if (e.isControl() && r.approved)
            return r.revision == h.revision + 1 && r.controlHead == h.id && r.order > h.order;
        if (r.revision == h.revision)
            return r.controlHead == h.id;
        auto found = controls.find(e.guildId);
        if (found != controls.end())
            for (const auto& c : found->second)
                if (c.authority->revision == r.revision)
                    return c.id == r.controlHead && c.authority->order < r.order;
        return false;
    }
    void saveSecurity(const State& s) {
        for (const auto& [id, g] : s.guilds) {
            Statement q(storage.impl_->db, "INSERT INTO guilds VALUES(?,?,?) ON CONFLICT(id) DO UPDATE SET "
                                           "name=excluded.name,owner=excluded.owner");
            q.bind(1, id);
            q.bind(2, g.name);
            q.bind(3, g.owner);
            (void)q.step();
        }
        for (const auto& [id, r] : s.roles) {
            Statement q(storage.impl_->db,
                        "INSERT INTO roles VALUES(?,?,?,?) ON CONFLICT(id) DO UPDATE SET data=excluded.data");
            q.bind(1, id);
            q.bind(2, r.guildId);
            q.bind(3, r.channelId);
            q.bind(4, detail::Json::to_cbor(detail::role(r)));
            (void)q.step();
        }
        storage.impl_->exec("DELETE FROM member_roles");
        for (const auto& [id, g] : s.grants) {
            (void)id;
            Statement q(storage.impl_->db, "INSERT INTO member_roles VALUES(?,?,?)");
            q.bind(1, g.member);
            q.bind(2, g.role);
            q.bind(3, g.issuer);
            (void)q.step();
        }
        for (const auto& [id, c] : s.channels) {
            (void)id;
            storage.impl_->saveChannel(c);
        }
    }
    void merge(const Event& e, State& next) {
        if (e.isControl()) {
            std::set<std::string> members;
            for (const auto& [id, g] : state.grants) {
                (void)id;
                members.insert(g.member);
            }
            for (const auto& member : members) {
                bool before = (perms(state, member, e.guildId) & permissions::VIEW_CHANNEL) != 0,
                     after = (perms(next, member, e.guildId) & permissions::VIEW_CHANNEL) != 0;
                for (const auto& [id, c] : state.channels)
                    if (c.guildId == e.guildId &&
                        (perms(state, member, e.guildId, id) & permissions::VIEW_CHANNEL))
                        before = true;
                for (const auto& [id, c] : next.channels)
                    if (c.guildId == e.guildId &&
                        (perms(next, member, e.guildId, id) & permissions::VIEW_CHANNEL))
                        after = true;
                if (before && !after)
                    next.revokedView[{e.guildId, member}] = e.authority->order;
                if (after)
                    next.revokedView.erase({e.guildId, member});
            }
            for (const auto& [id, c] : state.channels)
                if (c.guildId == e.guildId && c.privateChannel)
                    for (const auto& member : members)
                        if ((perms(state, member, e.guildId, id) & permissions::VIEW_CHANNEL) &&
                            !(perms(next, member, e.guildId, id) & permissions::VIEW_CHANNEL)) {
                            if (c.keyEpoch == UINT32_MAX)
                                throw std::overflow_error("Channel key epoch exhausted");
                            next.keyBarriers[id] = c.keyEpoch + 1;
                        }
            state.guilds = std::move(next.guilds);
            state.roles = std::move(next.roles);
            state.channels = std::move(next.channels);
            state.grants = std::move(next.grants);
            state.keyBarriers = std::move(next.keyBarriers);
            state.revokedView = std::move(next.revokedView);
            controls[e.guildId].push_back(e);
            heads[e.guildId].revision = e.authority->revision;
            heads[e.guildId].id = e.id;
        }
        for (auto& [id, m] : next.messages) {
            state.messages[id] = std::move(m);
            Bytes empty;
            state.messages[id].body.swap(empty);
        }
        heads[e.guildId].order = std::max(heads[e.guildId].order, e.authority->order);
    }
    Decision evaluate(const Event& e, State& next) const {
        if (!e.authority)
            return pending("Awaiting guild authority decision");
        const auto root = options.guildRoots.find(e.guildId);
        if (root == options.guildRoots.end() || !verifyAuthority(e, root->second))
            return rejected("Invalid guild authority signature");
        if (!e.authority->approved)
            return rejected("Denied by guild authority");
        if (!linked(e))
            return pending("Missing authority control revision");
        auto result = apply(next, e, options.guildRoots);
        if (result.status == EventStatus::Accepted)
            for (auto& [id, message] : next.messages) {
                (void)id;
                message.latestOrder = e.authority->order;
            }
        return result;
    }
    void rebuild() {
        state = {};
        heads.clear();
        controls.clear();
        std::vector<Candidate*> ordered;
        for (auto& [id, c] : known) {
            (void)id;
            ordered.push_back(&c);
        }
        std::sort(ordered.begin(), ordered.end(), [](auto a, auto b) {
            return std::make_tuple(a->event.guildId,
                                   a->event.authority ? a->event.authority->order : UINT64_MAX, a->event.id) <
                   std::make_tuple(b->event.guildId,
                                   b->event.authority ? b->event.authority->order : UINT64_MAX, b->event.id);
        });
        storage.impl_->exec("BEGIN IMMEDIATE");
        try {
            storage.impl_->exec("DELETE FROM guilds;DELETE FROM roles;DELETE FROM member_roles;DELETE FROM "
                                "channels;DELETE FROM messages;DELETE FROM attachment_index;");
            std::set<std::pair<std::string, std::uint64_t>> acceptedSequences;
            for (auto* c : ordered) {
                const auto full = storage.impl_->event(c->event.id);
                if (!full)
                    throw std::runtime_error("Missing persisted event");
                auto next = trial(*full);
                auto d = evaluate(*full, next);
                if (d.status == EventStatus::Accepted &&
                    !acceptedSequences.insert({c->event.authorId(), c->event.sequence}).second)
                    d = rejected("Certified author sequence equivocation");
                c->status = d.status;
                c->reason = d.reason;
                storage.impl_->status(*c);
                if (c->event.authority && options.guildRoots.contains(c->event.guildId) &&
                    verifyAuthority(c->event, options.guildRoots.at(c->event.guildId)))
                    storage.impl_->updateReceipt(*full, false);
                if (d.status == EventStatus::Accepted) {
                    for (const auto& [id, m] : next.messages) {
                        (void)id;
                        storage.impl_->saveMessage(m);
                    }
                    merge(*full, next);
                }
            }
            saveSecurity(state);
            storage.impl_->exec("COMMIT");
            for (auto& [id, c] : known) {
                (void)id;
                if (c.status == EventStatus::Accepted)
                    releasePayload(c.event);
            }
        } catch (...) {
            storage.impl_->exec("ROLLBACK");
            throw;
        }
    }
    void loadKeys() {
        for (auto& [id, key] : keys) {
            (void)id;
            secureWipe(key);
        }
        keys.clear();
        auto load = [&](const std::string& channel, std::uint32_t epoch, const Bytes& envelope) {
            try {
                auto plain = identity.openSealed(envelope, keyContext(channel, epoch));
                if (plain.size() != 32) {
                    secureWipe(plain);
                    return;
                }
                ChannelKey key{};
                std::copy(plain.begin(), plain.end(), key.begin());
                secureWipe(plain);
                keys[{channel, epoch}] = key;
                secureWipe(key);
            } catch (...) {
            }
        };
        Statement q(storage.impl_->db, "SELECT channel,epoch,envelope FROM local_keys");
        while (q.step())
            load(q.text(0), static_cast<std::uint32_t>(q.integer(1)), q.blob(2));
        std::vector<const Event*> shares;
        for (const auto& [id, c] : known) {
            (void)id;
            if (c.status == EventStatus::Accepted && std::holds_alternative<ChannelKeyShare>(c.event.payload))
                shares.push_back(&c.event);
        }
        std::sort(shares.begin(), shares.end(),
                  [](auto a, auto b) { return a->authority->order < b->authority->order; });
        for (const auto* e : shares) {
            const auto& p = std::get<ChannelKeyShare>(e->payload);
            if (p.recipient == identity.peerId())
                load(p.channelId, p.epoch, p.envelope);
        }
    }
    std::string tokenFor(const std::string& id) const {
        const std::string domain = "CyPTChat/local-attachment-index/1/" + id;
        const auto signature =
            identity.sign({reinterpret_cast<const std::uint8_t*>(domain.data()), domain.size()});
        return digest(signature);
    }
    Message render(const StoredMessage& stored) const {
        auto message = stored.view;
        message.markdown.clear();
        message.attachments.clear();
        message.locked = message.encrypted;
        if (message.deleted)
            return message;
        Bytes plain;
        Bytes body = stored.body;
        if (body.empty()) {
            Statement q(storage.impl_->db, "SELECT body FROM messages WHERE id=?");
            q.bind(1, stored.view.id);
            if (q.step())
                body = q.blob(0);
        }
        try {
            if (message.encrypted) {
                auto key = keys.find({message.channelId, stored.epoch});
                if (key == keys.end())
                    return message;
                plain = decrypt(key->second, body, bodyAd(stored.guildId, message.channelId, stored.epoch));
            } else
                plain = body;
            decodeMessageBody(plain, message.markdown, message.attachments);
            secureWipe(plain);
            if (stored.hasAttachments != !message.attachments.empty())
                throw std::runtime_error("Attachment declaration mismatch");
            message.locked = false;
        } catch (...) {
            secureWipe(plain);
            message.markdown.clear();
            message.attachments.clear();
            message.locked = message.encrypted;
        }
        return message;
    }
    void indexMessage(const StoredMessage& stored) {
        Statement remove(storage.impl_->db, "DELETE FROM attachment_index WHERE message=?");
        remove.bind(1, stored.view.id);
        (void)remove.step();
        if (!stored.hasAttachments || stored.view.deleted)
            return;
        if (!(perms(state, identity.peerId(), stored.guildId, stored.view.channelId) &
              permissions::VIEW_CHANNEL))
            return;
        const auto view = render(stored);
        for (const auto& ref : view.attachments) {
            Statement q(storage.impl_->db, "INSERT OR IGNORE INTO attachment_index VALUES(?,?)");
            q.bind(1, tokenFor(ref.id));
            q.bind(2, view.id);
            (void)q.step();
        }
    }
    void indexAll() {
        for (const auto& [id, m] : state.messages) {
            (void)id;
            indexMessage(m);
        }
    }
    Identity identity;
    EngineOptions options;
    HybridLogicalClock clock;
    Storage storage;
    State state;
    std::map<std::string, Candidate> known;
    std::map<std::string, Head> heads;
    std::map<std::string, std::uint64_t> decisionOrder;
    std::map<std::string, std::vector<Event>> controls;
    std::uint64_t sequence{}, nextObserver{};
    mutable std::recursive_mutex mutex;
    std::map<std::uint64_t, Observer> observers;
    std::map<std::pair<std::string, std::uint32_t>, ChannelKey> keys;
    PublishedSnapshot<State> authorization;
    PublishedSnapshot<std::map<std::string, std::uint64_t>> orderView;
};
Engine::Engine(Identity id, EngineOptions options)
    : impl_(std::make_unique<Impl>(std::move(id), std::move(options))) {}
Engine::~Engine() = default;
std::string Engine::peerId() const { return impl_->identity.peerId(); }
const PublicKey& Engine::publicKey() const noexcept { return impl_->identity.publicKey(); }
std::string Engine::authorityId(const std::string& guild) const {
    std::lock_guard guard(impl_->mutex);
    const auto root = impl_->options.guildRoots.find(guild);
    return root == impl_->options.guildRoots.end() ? std::string{} : hex(root->second);
}
std::map<std::string, std::uint64_t> Engine::authorityOrders() const {
    auto value = impl_->orderView.load();
    return value ? *value : std::map<std::string, std::uint64_t>{};
}
AuthorizationHead Engine::authorizationHead(const std::string& guild) const {
    std::lock_guard guard(impl_->mutex);
    const auto it = impl_->heads.find(guild);
    return it == impl_->heads.end() ? AuthorizationHead{}
                                    : AuthorizationHead{it->second.revision, it->second.id};
}
Event Engine::create(const std::string& guild, EventPayload payload) {
    std::lock_guard lock(impl_->mutex);
    if (impl_->sequence >= INT64_MAX)
        throw std::overflow_error("Author sequence exhausted");
    Event e;
    e.guildId = guild;
    e.payload = std::move(payload);
    e.sequence = ++impl_->sequence;
    e.time = impl_->clock.tick();
    // Reserve before a proposal can leave the process, including through a custom authority route.
    {
        Statement reservation(impl_->storage.impl_->db,
                              "INSERT INTO local_state VALUES(?,?,?,?) ON CONFLICT(owner) DO UPDATE SET "
                              "seq=MAX(local_state.seq,excluded.seq-1)+1,physical=excluded.physical,logical="
                              "excluded.logical RETURNING seq");
        reservation.bind(1, peerId());
        reservation.bind(2, static_cast<std::int64_t>(e.sequence));
        reservation.bind(3, e.time.physicalMs);
        reservation.bind(4, static_cast<std::int64_t>(e.time.logical));
        if (!reservation.step())
            throw std::runtime_error("Cannot reserve author sequence");
        e.sequence = static_cast<std::uint64_t>(reservation.integer(0));
        impl_->sequence = e.sequence;
        (void)reservation.step();
    }
    signEvent(e, impl_->identity);
    return e;
}
IngestResult Engine::ingest(const Event& input) {
    Event e = input;
    std::vector<Observer> observers;
    IngestResult result{EventStatus::Rejected, {}};
    std::vector<std::string> rotations;
    if (!verifyEvent(e))
        return {EventStatus::Rejected, "Invalid author signature or event structure"};
    try {
        (void)decodeEvent(encodeEvent(e));
    } catch (const std::exception& error) {
        return {EventStatus::Rejected, error.what()};
    }
    // A route may contact another engine/service; do not hold our engine lock across it.
    if (!e.authority && impl_->options.authorize && impl_->options.guildRoots.contains(e.guildId) &&
        impl_->options.guildRoots.at(e.guildId) != publicKey())
        e.authority = impl_->options.authorize(e);
    {
        std::lock_guard guard(impl_->mutex);
        std::lock_guard dbGuard(impl_->storage.impl_->mutex);
        const auto root = impl_->options.guildRoots.find(e.guildId);
        if (root == impl_->options.guildRoots.end())
            return {EventStatus::Rejected, "Guild root is not pinned"};
        const auto now = impl_->options.now ? impl_->options.now() : HybridLogicalClock::wallTimeMs();
        if (e.time.physicalMs > now && e.time.physicalMs - now > impl_->options.maximumFutureSkewMs)
            return {EventStatus::Rejected, "Timestamp exceeds future skew"};
        auto existing = impl_->known.find(e.id);
        if (existing != impl_->known.end() && existing->second.event.authority) {
            if (e.authority && e.authority != existing->second.event.authority)
                return {EventStatus::Rejected, "Conflicting authority receipt"};
            return {EventStatus::Duplicate, existing->second.reason};
        }
        if (e.authority && !verifyAuthority(e, root->second))
            return {EventStatus::Rejected, "Invalid authority signature"};
        // Only the pinned owner sequences decisions. HLC is deliberately absent from this authorization.
        if (!e.authority && root->second == publicKey()) {
            auto next = impl_->trial(e);
            auto d = apply(next, e, impl_->options.guildRoots);
            if (d.status == EventStatus::Pending)
                return {d.status, d.reason};
            if (impl_->sequenceUsed(e))
                d = rejected("Author sequence already certified");
            auto& order = impl_->decisionOrder[e.guildId];
            if (order >= INT64_MAX)
                throw std::overflow_error("Authority order exhausted");
            const auto head = impl_->heads[e.guildId];
            AuthorityReceipt receipt{++order, head.revision, head.id, d.status == EventStatus::Accepted, {}};
            if (receipt.approved && e.isControl())
                ++receipt.revision;
            receipt.signature = impl_->identity.sign(authoritySigningBytes(e, receipt));
            e.authority = receipt;
        }
        if (existing == impl_->known.end()) {
            Statement count(impl_->storage.impl_->db, "SELECT COUNT(*) FROM events WHERE status IN (1,2)");
            (void)count.step();
            const auto quarantined = static_cast<std::size_t>(count.integer(0));
            if (quarantined >= impl_->options.maximumCandidates)
                return {EventStatus::Rejected, "Quarantine capacity exceeded"};
        }
        auto next = impl_->trial(e);
        bool historicalTarget = false;
        if (e.authority && e.authority->approved)
            for (const auto& [id, m] : next.messages) {
                (void)id;
                if (m.latestOrder > e.authority->order)
                    historicalTarget = true;
            }
        auto decision = historicalTarget ? pending("Reconstructing out-of-order message projection")
                                         : impl_->evaluate(e, next);
        if (decision.status == EventStatus::Accepted && impl_->sequenceUsed(e))
            decision = rejected("Author sequence already certified");
        const bool old = existing != impl_->known.end();
        Candidate candidate{e, decision.status, decision.reason};
        impl_->storage.impl_->exec("BEGIN IMMEDIATE");
        try {
            if (!old)
                impl_->storage.impl_->insert(e);
            if (e.authority)
                impl_->storage.impl_->updateReceipt(e);
            impl_->storage.impl_->status(candidate);
            if (decision.status == EventStatus::Accepted) {
                if (e.isControl())
                    impl_->saveSecurity(next);
                for (const auto& [id, m] : next.messages) {
                    (void)id;
                    impl_->storage.impl_->saveMessage(m);
                }
            }
            impl_->storage.impl_->exec("COMMIT");
        } catch (...) {
            impl_->storage.impl_->exec("ROLLBACK");
            throw;
        }
        impl_->known[e.id] = candidate;
        if (decision.status == EventStatus::Accepted)
            impl_->merge(e, next);
        // Retry missing causal/control dependencies only when a newly certified event can unblock them.
        bool retry = historicalTarget;
        if (decision.status == EventStatus::Accepted) {
            Statement pending(impl_->storage.impl_->db,
                              "SELECT 1 FROM events e JOIN authority_receipts a ON a.event=e.id WHERE "
                              "e.status=1 AND a.approved=1 LIMIT 1");
            if (pending.step())
                retry = true;
        }
        if (retry)
            impl_->rebuild();
        if (std::holds_alternative<ChannelKeyShare>(e.payload) || retry)
            impl_->loadKeys();
        if (std::holds_alternative<ChannelKeyShare>(e.payload) || retry)
            impl_->indexAll();
        else if (decision.status == EventStatus::Accepted)
            for (const auto& [id, m] : next.messages) {
                (void)m;
                impl_->indexMessage(impl_->state.messages.at(id));
            }
        if (e.authority)
            impl_->decisionOrder[e.guildId] = std::max(impl_->decisionOrder[e.guildId], e.authority->order);
        if (e.authority)
            impl_->orderView.store(
                std::make_shared<const std::map<std::string, std::uint64_t>>(impl_->decisionOrder));
        (void)impl_->clock.observe(e.time);
        if (e.author == publicKey())
            impl_->sequence = std::max(impl_->sequence, e.sequence);
        const auto& final = impl_->known.at(e.id);
        result = {final.status, final.reason};
        for (const auto& [id, observer] : impl_->observers) {
            (void)id;
            observers.push_back(observer);
        }
        if (result.status == EventStatus::Accepted)
            Impl::releasePayload(impl_->known.at(e.id).event);
        if (retry || (result.status == EventStatus::Accepted && e.isControl()))
            impl_->publishAuthorization();
        if (result.status == EventStatus::Accepted && root->second == publicKey())
            for (const auto& [channel, epoch] : impl_->state.keyBarriers) {
                (void)epoch;
                if (impl_->state.channels.at(channel).guildId == e.guildId)
                    rotations.push_back(channel);
            }
    }
    for (const auto& observer : observers)
        try {
            observer(e, result);
        } catch (...) {
        }
    for (const auto& channel : rotations)
        (void)rotateChannelKey(channel);
    return result;
}
AuthorityReceipt Engine::authorize(const Event& proposal) {
    {
        std::lock_guard guard(impl_->mutex);
        auto root = impl_->options.guildRoots.find(proposal.guildId);
        if (root == impl_->options.guildRoots.end() || root->second != publicKey())
            throw std::runtime_error("This engine is not the guild authority");
    }
    const auto result = ingest(proposal);
    const auto stored = event(proposal.id);
    if (!stored || !stored->authority)
        throw std::runtime_error(result.reason);
    return *stored->authority;
}
std::optional<Event> Engine::event(const std::string& id) const {
    std::lock_guard guard(impl_->mutex);
    return impl_->storage.impl_->event(id);
}
PermissionsBitmask Engine::permissionsAt(const std::string& member, const std::string& guild,
                                         const std::string& channel, Hlc at) const {
    if (at == Hlc::maximum()) {
        auto snapshot = impl_->authorization.load();
        return snapshot ? perms(*snapshot, member, guild, channel) : 0;
    }
    std::lock_guard lock(impl_->mutex);
    State s;
    auto found = impl_->controls.find(guild);
    if (found != impl_->controls.end())
        for (const auto& e : found->second)
            if (e.time <= at)
                (void)apply(s, e, impl_->options.guildRoots);
    return perms(s, member, guild, channel);
}
bool Engine::canView(const std::string& member, const Event& e) const {
    return canView(member,
                   EventSummary{e.id, e.authorId(), e.guildId, e.channelId(), e.time, e.sequence,
                                e.authority ? e.authority->order : 0, e.isControl(), e.authority.has_value(),
                                e.authority ? e.authority->approved : false, true});
}
bool Engine::canView(const std::string& member, const EventSummary& e) const {
    std::lock_guard lock(impl_->mutex);
    if (e.control) {
        // Guild control history is required to validate delegated channel rights.
        if (perms(impl_->state, member, e.guildId) & permissions::VIEW_CHANNEL)
            return true;
        for (const auto& [id, c] : impl_->state.channels)
            if (c.guildId == e.guildId &&
                (perms(impl_->state, member, e.guildId, id) & permissions::VIEW_CHANNEL))
                return true;
        const auto revoked = impl_->state.revokedView.find({e.guildId, member});
        if (revoked != impl_->state.revokedView.end() && e.hasReceipt && e.authorityOrder <= revoked->second)
            return true;
        return false;
    }
    return (perms(impl_->state, member, e.guildId, e.channelId) & permissions::VIEW_CHANNEL) != 0;
}
std::vector<EventSummary> Engine::eventSummaries(bool quarantine) const {
    std::lock_guard lock(impl_->mutex);
    Statement q(impl_->storage.impl_->db,
                quarantine ? "SELECT "
                             "e.id,e.author,e.guild,e.channel,e.physical,e.logical,e.seq,e.control,e.status,"
                             "a.ord,a.approved FROM events e LEFT JOIN authority_receipts a ON a.event=e.id "
                             "ORDER BY e.author,e.seq,e.id"
                           : "SELECT "
                             "e.id,e.author,e.guild,e.channel,e.physical,e.logical,e.seq,e.control,e.status,"
                             "a.ord,a.approved FROM events e LEFT JOIN authority_receipts a ON a.event=e.id "
                             "WHERE e.status=0 ORDER BY e.author,e.seq,e.id");
    std::vector<EventSummary> result;
    while (q.step())
        result.push_back({q.text(0),
                          q.text(1),
                          q.text(2),
                          q.text(3),
                          {q.integer(4), static_cast<std::uint32_t>(q.integer(5))},
                          static_cast<std::uint64_t>(q.integer(6)),
                          static_cast<std::uint64_t>(q.integer(9)),
                          q.integer(7) != 0,
                          q.integer(9) > 0,
                          q.integer(10) != 0,
                          q.integer(8) == 0});
    return result;
}
std::map<std::string, std::string> Engine::stateDigests() const {
    std::lock_guard lock(impl_->mutex);
    Statement q(impl_->storage.impl_->db,
                "SELECT author,id FROM events WHERE status=0 ORDER BY author,seq,id");
    std::map<std::string, Bytes> ids;
    while (q.step()) {
        auto& bytes = ids[q.text(0)];
        const auto id = unhex(q.text(1));
        bytes.insert(bytes.end(), id.begin(), id.end());
    }
    std::map<std::string, std::string> result;
    for (const auto& [author, bytes] : ids)
        result[author] = digest(bytes);
    return result;
}
std::vector<Event> Engine::events(bool quarantine) const {
    std::lock_guard lock(impl_->mutex);
    return impl_->storage.events(quarantine);
}
StateVector Engine::stateVector() const {
    std::lock_guard lock(impl_->mutex);
    return impl_->storage.stateVector();
}
std::vector<Channel> Engine::channels(const std::string& guild) const {
    std::lock_guard lock(impl_->mutex);
    auto result = impl_->storage.channels(guild);
    std::erase_if(result, [&](const auto& c) {
        return !(perms(impl_->state, peerId(), guild, c.id) & permissions::VIEW_CHANNEL);
    });
    return result;
}
std::optional<Channel> Engine::channel(const std::string& id) const {
    std::lock_guard lock(impl_->mutex);
    const auto it = impl_->state.channels.find(id);
    if (it == impl_->state.channels.end() ||
        !(perms(impl_->state, peerId(), it->second.guildId, id) & permissions::VIEW_CHANNEL))
        return std::nullopt;
    return it->second;
}
std::optional<Message> Engine::message(const std::string& id) const {
    std::lock_guard lock(impl_->mutex);
    const auto it = impl_->state.messages.find(id);
    if (it == impl_->state.messages.end() ||
        !(perms(impl_->state, peerId(), it->second.guildId, it->second.view.channelId) &
          permissions::VIEW_CHANNEL))
        return std::nullopt;
    return impl_->render(it->second);
}
HistoryPage Engine::historyPage(const std::string& channel, HistoryCursor before, std::size_t limit) const {
    if (limit == 0 || limit > 1000)
        throw std::invalid_argument("History limit must be 1..1000");
    std::lock_guard lock(impl_->mutex);
    HistoryPage page;
    auto c = impl_->state.channels.find(channel);
    if (c == impl_->state.channels.end() ||
        !(perms(impl_->state, peerId(), c->second.guildId, channel) & permissions::VIEW_CHANNEL))
        return page;
    Statement q(impl_->storage.impl_->db,
                "SELECT id FROM messages WHERE channel=? AND (physical<? OR (physical=? AND logical<?) OR "
                "(physical=? AND logical=? AND id<?)) ORDER BY physical DESC,logical DESC,id DESC LIMIT ?");
    q.bind(1, channel);
    q.bind(2, before.time.physicalMs);
    q.bind(3, before.time.physicalMs);
    q.bind(4, static_cast<std::int64_t>(before.time.logical));
    q.bind(5, before.time.physicalMs);
    q.bind(6, static_cast<std::int64_t>(before.time.logical));
    q.bind(7, before.messageId.empty() ? std::string(65, 'z') : before.messageId);
    q.bind(8, static_cast<std::int64_t>(limit + 1));
    while (q.step()) {
        const auto id = q.text(0);
        if (page.messages.size() == limit) {
            const auto& last = page.messages.back();
            page.next = HistoryCursor{last.created, last.id};
            break;
        }
        page.messages.push_back(impl_->render(impl_->state.messages.at(id)));
    }
    return page;
}
std::optional<AttachmentLocation> Engine::attachment(const std::string& id) const {
    std::lock_guard lock(impl_->mutex);
    Statement q(impl_->storage.impl_->db, "SELECT message FROM attachment_index WHERE token=?");
    q.bind(1, impl_->tokenFor(id));
    while (q.step()) {
        const auto it = impl_->state.messages.find(q.text(0));
        if (it == impl_->state.messages.end())
            continue;
        const auto& stored = it->second;
        if (!(perms(impl_->state, peerId(), stored.guildId, stored.view.channelId) &
              permissions::VIEW_CHANNEL))
            continue;
        for (const auto& ref : impl_->render(stored).attachments)
            if (ref.id == id)
                return AttachmentLocation{stored.guildId, stored.view.channelId, stored.view.id, ref};
    }
    return std::nullopt;
}
std::vector<Event> Engine::rotateChannelKey(const std::string& id) {
    Channel updated;
    std::vector<PublicKey> recipients;
    {
        std::lock_guard lock(impl_->mutex);
        updated = impl_->state.channels.at(id);
        if (!updated.privateChannel || impl_->options.guildRoots.at(updated.guildId) != publicKey())
            throw std::runtime_error("Key rotation requires guild authority");
        if (updated.keyEpoch == UINT32_MAX)
            throw std::overflow_error("Key epoch exhausted");
        ++updated.keyEpoch;
        std::set<std::string> members{peerId()};
        for (const auto& [key, g] : impl_->state.grants) {
            (void)key;
            members.insert(g.member);
        }
        for (const auto& member : members)
            if (perms(impl_->state, member, updated.guildId, id) & permissions::VIEW_CHANNEL) {
                const auto bytes = unhex(member);
                PublicKey key{};
                std::copy(bytes.begin(), bytes.end(), key.begin());
                recipients.push_back(key);
            }
    }
    std::vector<Event> events;
    auto upsert = create(updated.guildId, ChannelUpsert{updated});
    auto result = ingest(upsert);
    if (result.status != EventStatus::Accepted)
        throw std::runtime_error(result.reason);
    events.push_back(*event(upsert.id));
    auto key = generateChannelKey(id, updated.keyEpoch);
    secureWipe(key);
    for (const auto& recipient : recipients)
        events.push_back(shareChannelKey(updated.guildId, id, updated.keyEpoch, recipient));
    return events;
}
std::vector<Message> Engine::history(const std::string& channel, Hlc before, std::size_t limit) const {
    std::lock_guard lock(impl_->mutex);
    auto c = impl_->state.channels.find(channel);
    if (c == impl_->state.channels.end() ||
        !(perms(impl_->state, peerId(), c->second.guildId, channel) & permissions::VIEW_CHANNEL))
        return {};
    auto result = impl_->storage.history(channel, before, limit);
    for (auto& message : result)
        if (message.encrypted && !message.deleted)
            message = impl_->render(impl_->state.messages.at(message.id));
    return result;
}
Event Engine::sendMessage(const std::string& guild, const std::string& channel, const std::string& markdown,
                          const std::vector<AttachmentRef>& refs) {
    Event e;
    {
        std::lock_guard lock(impl_->mutex);
        const auto& c = impl_->state.channels.at(channel);
        auto body = encodeMessageBody(markdown, refs);
        if (c.privateChannel) {
            auto encrypted =
                encrypt(impl_->keys.at({channel, c.keyEpoch}), body, bodyAd(guild, channel, c.keyEpoch));
            crypto_wipe(body.data(), body.size());
            body = std::move(encrypted);
        }
        e = create(guild, MsgCreate{channel, std::move(body), c.privateChannel, c.keyEpoch, !refs.empty()});
    }
    auto result = ingest(e);
    if (result.status != EventStatus::Accepted && result.status != EventStatus::Pending)
        throw std::runtime_error(result.reason);
    return event(e.id).value_or(e);
}
Event Engine::editMessage(const std::string& guild, const std::string& channel, const std::string& message,
                          const std::string& markdown, const std::vector<AttachmentRef>& refs) {
    Event e;
    {
        std::lock_guard lock(impl_->mutex);
        const auto& c = impl_->state.channels.at(channel);
        auto body = encodeMessageBody(markdown, refs);
        if (c.privateChannel) {
            auto encrypted =
                encrypt(impl_->keys.at({channel, c.keyEpoch}), body, bodyAd(guild, channel, c.keyEpoch));
            crypto_wipe(body.data(), body.size());
            body = std::move(encrypted);
        }
        e = create(guild,
                   MsgEdit{message, channel, std::move(body), c.privateChannel, c.keyEpoch, !refs.empty()});
    }
    auto result = ingest(e);
    if (result.status != EventStatus::Accepted && result.status != EventStatus::Pending)
        throw std::runtime_error(result.reason);
    return event(e.id).value_or(e);
}
ChannelKey Engine::generateChannelKey(const std::string& channel, std::uint32_t epoch) {
    std::lock_guard lock(impl_->mutex);
    const auto& c = impl_->state.channels.at(channel);
    if (!c.privateChannel || c.keyEpoch != epoch ||
        !(perms(impl_->state, peerId(), c.guildId, channel) & permissions::MANAGE_CHANNELS))
        throw std::runtime_error("Channel key generation unauthorized");
    if (impl_->keys.contains({channel, epoch}))
        throw std::runtime_error("Key already exists; increment epoch before rotation");
    ChannelKey key{};
    secureRandom(key);
    const auto envelope = Identity::sealTo(publicKey(), key, keyContext(channel, epoch));
    Statement q(impl_->storage.impl_->db, "INSERT INTO local_keys VALUES(?,?,?)");
    q.bind(1, channel);
    q.bind(2, static_cast<std::int64_t>(epoch));
    q.bind(3, envelope);
    (void)q.step();
    impl_->keys[{channel, epoch}] = key;
    return key;
}
Event Engine::shareChannelKey(const std::string& guild, const std::string& channel, std::uint32_t epoch,
                              const PublicKey& recipient) {
    Event e;
    {
        std::lock_guard lock(impl_->mutex);
        const auto envelope =
            Identity::sealTo(recipient, impl_->keys.at({channel, epoch}), keyContext(channel, epoch));
        e = create(guild, ChannelKeyShare{channel, hex(recipient), epoch, envelope});
    }
    const auto r = ingest(e);
    if (r.status != EventStatus::Accepted && r.status != EventStatus::Pending)
        throw std::runtime_error(r.reason);
    return event(e.id).value_or(e);
}
std::uint64_t Engine::subscribe(Observer observer) {
    if (!observer)
        throw std::invalid_argument("Empty observer");
    std::lock_guard lock(impl_->mutex);
    const auto id = ++impl_->nextObserver;
    impl_->observers[id] = std::move(observer);
    return id;
}
void Engine::unsubscribe(std::uint64_t token) {
    std::lock_guard lock(impl_->mutex);
    impl_->observers.erase(token);
}
} // namespace cyptchat
