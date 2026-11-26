#include "Core/Codec.hpp"
#include <CyPTChat/Bridge/FrontendBridge.hpp>
#include <set>

namespace cyptchat {
using detail::Json;
namespace {
Json attachmentJson(const AttachmentRef& a) {
    return {{"id", a.id},     {"blake3Hash", a.blake3Hash},   {"name", a.name}, {"mime", a.mime},
            {"size", a.size}, {"thumbnail", hex(a.thumbnail)}};
}
Json messageJson(const Message& m) {
    Json refs = Json::array();
    for (const auto& a : m.attachments)
        refs.push_back(attachmentJson(a));
    return {{"id", m.id},
            {"channelId", m.channelId},
            {"author", m.author},
            {"markdown", m.markdown},
            {"created", m.created.toString()},
            {"modified", m.modified.toString()},
            {"deleted", m.deleted},
            {"encrypted", m.encrypted},
            {"locked", m.locked},
            {"attachments", refs},
            {"reactions", m.reactions}};
}
std::vector<AttachmentRef> attachments(const Json& j) {
    std::vector<AttachmentRef> result;
    if (!j.is_array() || j.size() > 32)
        throw std::invalid_argument("Attachment count");
    for (const auto& a : j)
        result.push_back({a.at("id").get<std::string>(), a.at("blake3Hash").get<std::string>(),
                          a.at("name").get<std::string>(), a.at("mime").get<std::string>(),
                          a.at("size").get<std::uint64_t>(), unhex(a.value("thumbnail", std::string{}))});
    return result;
}
struct RpcError : std::runtime_error {
    int code;
    RpcError(int c, const std::string& message) : std::runtime_error(message), code(c) {}
};
} // namespace
class FrontendBridge::Impl : public std::enable_shared_from_this<Impl> {
  public:
    Impl(Engine& e, ISyncProvider* s) : engine(e), sync(s) {}
    void notify(const std::string& method, Json data) {
        std::vector<Observer> copy;
        {
            std::lock_guard guard(mutex);
            if (stopped)
                return;
            for (const auto& [id, observer] : observers) {
                (void)id;
                copy.push_back(observer);
            }
        }
        FrontendEvent event{method, data.dump()};
        for (const auto& observer : copy)
            try {
                observer(event);
            } catch (...) {
            }
    }
    void indexMessages(const std::string& channel, const std::vector<Message>& all, bool automatic) {
        std::vector<std::string> downloads;
        {
            std::lock_guard guard(mutex);
            for (const auto& message : all)
                if (!message.deleted && !message.locked)
                    for (const auto& ref : message.attachments) {
                        auto previous = refs.find(ref.id);
                        if (previous != refs.end() && previous->second.ref.blake3Hash != ref.blake3Hash)
                            continue;
                        refs[ref.id] = {channel, ref};
                        const auto policy = policies.contains(channel) ? policies.at(channel) : defaultPolicy;
                        if (automatic && provider && policy.automatic(ref) && requested.insert(ref.id).second)
                            downloads.push_back(ref.id);
                    }
        }
        for (const auto& id : downloads)
            try {
                download(id);
            } catch (const std::exception& e) {
                notify("attachment.failed", {{"id", id}, {"error", e.what()}});
            }
    }
    void index(const std::string& channel, bool automatic) {
        indexMessages(channel, engine.history(channel, Hlc::maximum(), 1000), automatic);
    }
    void changed(const Event& e, const IngestResult& r) {
        notify("engine.changed", {{"eventId", e.id},
                                  {"channelId", e.channelId()},
                                  {"status", static_cast<int>(r.status)},
                                  {"reason", r.reason}});
        if (r.status == EventStatus::Accepted) {
            std::string id;
            if (std::holds_alternative<MsgCreate>(e.payload))
                id = e.id;
            else if (auto edit = std::get_if<MsgEdit>(&e.payload))
                id = edit->messageId;
            if (!id.empty())
                if (auto message = engine.message(id))
                    indexMessages(e.channelId(), {*message}, true);
            if (std::holds_alternative<ChannelKeyShare>(e.payload))
                index(e.channelId(), true);
        }
    }
    void download(const std::string& id) {
        const auto indexed = engine.attachment(id);
        if (!indexed)
            throw std::runtime_error("Attachment is not in an authorized visible message");
        Ref entry;
        std::shared_ptr<IAttachmentTransferProvider> target;
        {
            std::lock_guard guard(mutex);
            entry = {indexed->channelId, indexed->attachment};
            target = provider;
        }
        if (!target)
            throw std::runtime_error("Attachment provider is not installed");
        std::weak_ptr<Impl> weak = shared_from_this();
        target->download(entry.ref, [weak, id](TransferResult result) {
            if (auto self = weak.lock()) {
                const auto path = result.path.u8string();
                self->notify(result.success ? "attachment.ready" : "attachment.failed",
                             {{"id", id},
                              {"path", std::string(reinterpret_cast<const char*>(path.data()), path.size())},
                              {"error", result.error}});
            }
        });
    }
    Event commit(const std::string& guild, EventPayload payload) {
        auto e = engine.create(guild, std::move(payload));
        const auto r = engine.ingest(e);
        if (r.status != EventStatus::Accepted && r.status != EventStatus::Pending)
            throw std::runtime_error(r.reason);
        if (sync)
            sync->publish(e);
        return e;
    }
    Json invoke(const std::string& method, const Json& p) {
        if (method == "guild.upsert") {
            const auto e = commit(p.at("guildId"), GuildUpsert{p.at("name")});
            return {{"eventId", e.id}};
        }
        if (method == "channel.upsert") {
            const auto kind = p.value("kind", 0U);
            if (kind > 1)
                throw std::invalid_argument("Channel kind must be text=0 or voice=1");
            Channel c{p.at("channelId"),
                      p.at("guildId"),
                      p.at("name"),
                      static_cast<ChannelKind>(kind),
                      p.value("private", false),
                      p.value("keyEpoch", 0U)};
            const auto e = commit(c.guildId, ChannelUpsert{c});
            return {{"eventId", e.id}};
        }
        if (method == "role.upsert") {
            Role r{p.at("roleId"), p.at("guildId"), p.at("name"), p.value("channelId", std::string{}),
                   p.at("permissions").get<PermissionsBitmask>()};
            const auto e = commit(r.guildId, RoleUpsert{r});
            return {{"eventId", e.id}};
        }
        if (method == "member.role.assign") {
            const auto e = commit(
                p.at("guildId"), MemberRoleAssign{p.at("member"), p.at("roleId"), p.value("assigned", true)});
            return {{"eventId", e.id}};
        }
        if (method == "channel.key.generate") {
            auto key = engine.generateChannelKey(p.at("channelId"), p.at("epoch").get<std::uint32_t>());
            // Raw key material is never returned through the WebView bridge.
            secureWipe(key);
            return {{"ok", true}};
        }
        if (method == "channel.key.share") {
            const auto bytes = unhex(p.at("recipient"));
            if (bytes.size() != 32)
                throw std::invalid_argument("Recipient public key must be 32 bytes");
            PublicKey recipient{};
            std::copy(bytes.begin(), bytes.end(), recipient.begin());
            const auto e = engine.shareChannelKey(p.at("guildId"), p.at("channelId"),
                                                  p.at("epoch").get<std::uint32_t>(), recipient);
            if (sync)
                sync->publish(e);
            return {{"eventId", e.id}};
        }
        if (method == "message.send" || method == "message.edit") {
            const auto refsValue = attachments(p.value("attachments", Json::array()));
            Event e =
                method == "message.send"
                    ? engine.sendMessage(p.at("guildId"), p.at("channelId"), p.at("markdown"), refsValue)
                    : engine.editMessage(p.at("guildId"), p.at("channelId"), p.at("messageId"),
                                         p.at("markdown"), refsValue);
            if (sync)
                sync->publish(e);
            return {{"eventId", e.id}};
        }
        if (method == "message.delete") {
            const auto e = commit(p.at("guildId"), MsgDelete{p.at("messageId"), p.at("channelId")});
            return {{"eventId", e.id}};
        }
        if (method == "message.react") {
            const auto e = commit(p.at("guildId"), ReactionToggle{p.at("messageId"), p.at("channelId"),
                                                                  p.at("emoji"), p.value("enabled", true)});
            return {{"eventId", e.id}};
        }
        if (method == "history.request") {
            const auto channel = p.at("channelId").get<std::string>();
            const auto before = p.contains("beforeHlc") ? Hlc::parse(p.at("beforeHlc")) : Hlc::maximum();
            const auto limit = p.value("limit", std::size_t{50});
            if (sync)
                sync->requestHistoryWindow(channel, before, limit);
            index(channel, true);
            Json messages = Json::array();
            for (const auto& m : engine.history(channel, before, limit))
                messages.push_back(messageJson(m));
            return {{"messages", messages}, {"requested", sync != nullptr}};
        }
        if (method == "history.page") {
            const auto channel = p.at("channelId").get<std::string>();
            HistoryCursor cursor;
            if (p.contains("before")) {
                cursor.time = Hlc::parse(p.at("before").at("hlc"));
                cursor.messageId = p.at("before").value("messageId", std::string{});
            }
            const auto limit = p.value("limit", std::size_t{50});
            if (sync)
                sync->requestHistoryPage(channel, cursor, limit);
            const auto page = engine.historyPage(channel, cursor, limit);
            Json messages = Json::array();
            for (const auto& message : page.messages)
                messages.push_back(messageJson(message));
            Json next = nullptr;
            if (page.next)
                next = {{"hlc", page.next->time.toString()}, {"messageId", page.next->messageId}};
            return {{"messages", messages}, {"next", next}};
        }
        if (method == "channels.list") {
            Json out = Json::array();
            for (const auto& c : engine.channels(p.at("guildId")))
                out.push_back({{"id", c.id},
                               {"guildId", c.guildId},
                               {"name", c.name},
                               {"kind", static_cast<unsigned>(c.kind)},
                               {"private", c.privateChannel},
                               {"keyEpoch", c.keyEpoch}});
            return out;
        }
        if (method == "attachment.download") {
            download(p.at("attachmentId"));
            return {{"started", true}};
        }
        if (method == "voice.join" || method == "voice.leave" || method == "voice.camera" ||
            method == "voice.screen") {
            std::shared_ptr<IVoiceVideoSessionProvider> target;
            {
                std::lock_guard guard(mutex);
                target = voice;
            }
            if (!target)
                throw std::runtime_error("Voice/video provider is not installed");
            const auto channel = p.at("channelId").get<std::string>();
            const auto guild = p.at("guildId").get<std::string>();
            if (method == "voice.leave") {
                target->leave(channel);
                return {{"ok", true}};
            }
            bool isVoice = false;
            for (const auto& c : engine.channels(guild))
                if (c.id == channel && c.kind == ChannelKind::Voice)
                    isVoice = true;
            PCheck(engine.permissionsAt(engine.peerId(), guild, channel),
                   permissions::VIEW_CHANNEL | permissions::CONNECT_VOICE);
            if (!isVoice)
                throw std::runtime_error("A visible voice channel is required");
            if (method == "voice.join")
                target->join(channel);
            else if (method == "voice.camera")
                target->setCamera(channel, p.at("enabled"));
            else if (method == "voice.screen") {
                const bool enabled = p.at("enabled");
                if (enabled)
                    PCheck(engine.permissionsAt(engine.peerId(), guild, channel), permissions::SCREEN_SHARE);
                target->setScreenShare(channel, enabled);
            } else
                throw RpcError(-32601, "Method not found");
            return {{"ok", true}};
        }
        if (method == "ephemeral.send") {
            if (!sync)
                throw std::runtime_error("Transport sync is not installed");
            const auto kind = p.at("kind").get<unsigned>();
            if (kind > 2)
                throw std::invalid_argument("Ephemeral kind");
            sync->sendEphemeral({static_cast<EphemeralKind>(kind), p.at("guildId"), p.at("channelId"),
                                 p.value("value", std::string{}), HybridLogicalClock::wallTimeMs() + 10000});
            return {{"ok", true}};
        }
        throw RpcError(-32601, "Method not found");
    }
    static void PCheck(PermissionsBitmask actual, PermissionsBitmask required) {
        if ((actual & required) != required)
            throw std::runtime_error("Permission denied");
    }
    struct Ref {
        std::string channel;
        AttachmentRef ref;
    };
    Engine& engine;
    ISyncProvider* sync;
    std::mutex mutex;
    bool stopped{};
    std::uint64_t engineObserver{}, nextObserver{};
    std::map<std::uint64_t, Observer> observers;
    std::map<std::string, Ref> refs;
    std::set<std::string> requested;
    std::shared_ptr<IAttachmentTransferProvider> provider;
    std::shared_ptr<IVoiceVideoSessionProvider> voice;
    AttachmentPolicy defaultPolicy;
    std::map<std::string, AttachmentPolicy> policies;
};
FrontendBridge::FrontendBridge(Engine& e, ISyncProvider* s) : impl_(std::make_shared<Impl>(e, s)) {
    std::weak_ptr<Impl> weak = impl_;
    impl_->engineObserver = e.subscribe([weak](const Event& event, const IngestResult& r) {
        if (auto self = weak.lock())
            self->changed(event, r);
    });
}
FrontendBridge::~FrontendBridge() {
    impl_->engine.unsubscribe(impl_->engineObserver);
    std::lock_guard guard(impl_->mutex);
    impl_->stopped = true;
    impl_->observers.clear();
}
void FrontendBridge::setAttachmentProvider(std::shared_ptr<IAttachmentTransferProvider> p) {
    std::lock_guard guard(impl_->mutex);
    impl_->provider = std::move(p);
}
void FrontendBridge::setVoiceVideoProvider(std::shared_ptr<IVoiceVideoSessionProvider> p) {
    std::lock_guard guard(impl_->mutex);
    impl_->voice = std::move(p);
}
void FrontendBridge::setAttachmentPolicy(AttachmentPolicy p, const std::string& channel) {
    std::lock_guard guard(impl_->mutex);
    if (channel.empty())
        impl_->defaultPolicy = p;
    else
        impl_->policies[channel] = p;
}
void FrontendBridge::requestHistoryWindow(const std::string& channel, Hlc before, std::size_t limit) {
    if (impl_->sync)
        impl_->sync->requestHistoryWindow(channel, before, limit);
    const auto history = impl_->engine.history(channel, before, limit);
    impl_->index(channel, true);
    Json messages = Json::array();
    for (const auto& m : history)
        messages.push_back(messageJson(m));
    impl_->notify("history.window", {{"channelId", channel}, {"messages", messages}});
}
void FrontendBridge::downloadAttachment(const std::string& id) { impl_->download(id); }
std::string FrontendBridge::dispatch(const std::string& request) {
    Json id = nullptr;
    bool notification = false;
    auto error = [&](int code, const std::string& message) {
        return Json{{"jsonrpc", "2.0"}, {"id", id}, {"error", {{"code", code}, {"message", message}}}}.dump();
    };
    try {
        if (request.size() > MaxEventBytes)
            return error(-32600, "Request size limit");
        Json j;
        try {
            j = Json::parse(request, [](int depth, Json::parse_event_t, Json&) {
                if (depth > 24)
                    throw std::invalid_argument("JSON depth limit");
                return true;
            });
        } catch (...) {
            return error(-32700, "Parse error");
        }
        if (j.is_array()) {
            if (j.empty() || j.size() > 128)
                return error(-32600, "Batch must contain 1..128 requests");
            Json responses = Json::array();
            for (const auto& item : j) {
                if (item.is_array()) {
                    responses.push_back(Json::parse(error(-32600, "Nested batch is invalid")));
                    continue;
                }
                const auto response = dispatch(item.dump());
                if (!response.empty())
                    responses.push_back(Json::parse(response));
            }
            return responses.empty() ? std::string{} : responses.dump();
        }
        if (!j.is_object() || !j.contains("jsonrpc") || j.at("jsonrpc") != "2.0" || !j.contains("method") ||
            !j.at("method").is_string())
            return error(-32600, "Invalid Request");
        notification = !j.contains("id");
        if (!notification) {
            id = j.at("id");
            if (!id.is_null() && !id.is_string() && !id.is_number_integer())
                return error(-32600, "Invalid id");
        }
        const auto p = j.value("params", Json::object());
        if (!p.is_object())
            throw RpcError(-32602, "Named params object required");
        const auto result = impl_->invoke(j.at("method"), p);
        return notification ? std::string{} : Json{{"jsonrpc", "2.0"}, {"id", id}, {"result", result}}.dump();
    } catch (const RpcError& e) {
        return notification ? std::string{} : error(e.code, e.what());
    } catch (const Json::exception& e) {
        return notification ? std::string{} : error(-32602, e.what());
    } catch (const std::invalid_argument& e) {
        return notification ? std::string{} : error(-32602, e.what());
    } catch (const std::exception& e) {
        return notification ? std::string{} : error(-32000, e.what());
    }
}
std::uint64_t FrontendBridge::subscribe(Observer observer) {
    if (!observer)
        throw std::invalid_argument("Empty observer");
    std::lock_guard guard(impl_->mutex);
    const auto id = ++impl_->nextObserver;
    impl_->observers[id] = std::move(observer);
    return id;
}
void FrontendBridge::unsubscribe(std::uint64_t id) {
    std::lock_guard guard(impl_->mutex);
    impl_->observers.erase(id);
}
} // namespace cyptchat
