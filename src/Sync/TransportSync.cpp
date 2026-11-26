#include "Core/Codec.hpp"
#include <CyPTChat/Sync/TransportSync.hpp>
#include <algorithm>
#include <atomic>
#include <deque>
#include <set>

namespace cyptchat {
using detail::Json;
namespace {
struct Connection {
    std::shared_ptr<cytransport::IStream> stream;
    std::string peer;
    std::mutex mutex;
    Bytes partial;
    std::deque<Bytes> outbound;
    std::size_t queued{}, offset{};
    bool closed{};
    bool helloPending{true};
    std::map<std::string, std::uint64_t> liveAfter;
    std::set<std::string> scheduledEvents;
    std::set<std::string> confirmedAtRemote;
};
std::string eventKey(const Event& e) { return e.id; }
Bytes framed(const Json& j) {
    const auto body = Json::to_cbor(j);
    if (body.size() > 2 * MaxEventBytes)
        throw std::runtime_error("Protocol frame size exceeded");
    Bytes out;
    const auto n = static_cast<std::uint32_t>(body.size());
    for (unsigned i = 0; i < 4; ++i)
        out.push_back(static_cast<std::uint8_t>(n >> (i * 8)));
    out.insert(out.end(), body.begin(), body.end());
    return out;
}
void flushLocked(Connection& c) {
    while (!c.closed && !c.outbound.empty()) {
        auto& data = c.outbound.front();
        const auto count = std::min<std::size_t>(32768, data.size() - c.offset);
        const auto r = c.stream->send(std::span(data).subspan(c.offset, count));
        if (!r) {
            if (r.error() == cytransport::TransportError::BufferFull)
                return;
            c.closed = true;
            c.outbound.clear();
            c.queued = 0;
            return;
        }
        c.offset += count;
        c.queued -= count;
        if (c.offset == data.size()) {
            c.outbound.pop_front();
            c.offset = 0;
        }
    }
}
Json stateJson(const Engine& engine) {
    Json ranges = Json::object(), checksums = Json::object();
    for (const auto& [author, items] : engine.stateVector()) {
        auto a = Json::array();
        for (const auto r : items)
            a.push_back(Json::array({r.first, r.last}));
        ranges[author] = std::move(a);
    }
    for (const auto& [author, hash] : engine.stateDigests())
        checksums[author] = hash;
    return Json::array({0, ranges, checksums});
}
StateVector stateVector(const Json& j) {
    if (!j.is_object() || j.size() > 4096)
        throw std::invalid_argument("State vector author limit");
    StateVector result;
    for (auto it = j.begin(); it != j.end(); ++it) {
        if (unhex(it.key()).size() != 32 || !it.value().is_array() || it.value().size() > 8192)
            throw std::invalid_argument("Invalid state vector");
        std::uint64_t last = 0;
        for (const auto& r : it.value()) {
            const auto first = r.at(0).get<std::uint64_t>(), end = r.at(1).get<std::uint64_t>();
            if (!first || first <= last || end < first || end > INT64_MAX)
                throw std::invalid_argument("Invalid sequence range");
            result[it.key()].push_back({first, end});
            last = end;
        }
    }
    return result;
}
} // namespace
class TransportSync::Impl : public std::enable_shared_from_this<Impl> {
  public:
    Impl(Engine& e, TransportSyncOptions o) : engine(e), options(o) {
        if (options.maximumQueuedBytes < 2 * MaxEventBytes || options.recentDays > 36500)
            throw std::invalid_argument("Invalid transport limits");
    }
    ~Impl() { stop(); }
    void initialize() {
        std::weak_ptr<Impl> weak = shared_from_this();
        observer = engine.subscribe([weak](const Event& e, const IngestResult& r) {
            if (auto self = weak.lock()) {
                if (r.status == EventStatus::Accepted || r.status == EventStatus::Pending || e.authority) {
                    std::lock_guard lock(self->mutex);
                    self->outgoing.insert(e.id);
                }
            }
        });
    }
    void stop() {
        engine.unsubscribe(observer);
        std::vector<std::shared_ptr<Connection>> all;
        {
            std::lock_guard guard(mutex);
            if (stopped)
                return;
            stopped = true;
            all = connections;
        }
        for (const auto& backend : backends)
            backend->unregisterProtocolHandler(ProtocolId);
        for (const auto& c : all) {
            c->stream->setCallbacks({});
            c->stream->close();
        }
    }
    std::vector<std::shared_ptr<Connection>> snapshot() {
        std::lock_guard guard(mutex);
        return connections;
    }
    void send(const std::shared_ptr<Connection>& c, const Json& j) {
        auto data = framed(j);
        std::lock_guard guard(c->mutex);
        if (c->closed)
            return;
        if (data.size() > options.maximumQueuedBytes - c->queued)
            throw std::runtime_error("Transport outbound queue full");
        c->queued += data.size();
        c->outbound.push_back(std::move(data));
        flushLocked(*c);
    }
    void accept(const std::shared_ptr<cytransport::IPeerSession>& session,
                const std::shared_ptr<cytransport::IStream>& stream) {
        if (session->localPeerId().toHex() != engine.peerId()) {
            stream->abort();
            throw std::runtime_error("CyTransport identity differs from chat Ed25519 public key");
        }
        auto c = std::make_shared<Connection>();
        c->stream = stream;
        c->peer = session->remotePeerId().toHex();
        c->liveAfter = engine.authorityOrders();
        {
            std::lock_guard guard(mutex);
            std::erase_if(connections, [](const auto& item) {
                std::lock_guard lock(item->mutex);
                return item->closed;
            });
            if (stopped || connections.size() >= 64) {
                stream->abort();
                return;
            }
            connections.push_back(c);
        }
        std::weak_ptr<Impl> weak = shared_from_this();
        std::weak_ptr<Connection> weakConn = c;
        cytransport::StreamCallbacks callbacks;
        callbacks.onData = [weak, weakConn](std::span<const std::uint8_t> bytes) noexcept {
            auto self = weak.lock();
            auto conn = weakConn.lock();
            if (!self || !conn)
                return;
            try {
                std::vector<Bytes> frames;
                {
                    std::lock_guard guard(conn->mutex);
                    if (bytes.size() > self->options.maximumQueuedBytes - conn->partial.size())
                        throw std::runtime_error("Transport receive buffer full");
                    conn->partial.insert(conn->partial.end(), bytes.begin(), bytes.end());
                    std::size_t pos = 0;
                    while (conn->partial.size() - pos >= 4) {
                        std::uint32_t n = 0;
                        for (unsigned i = 0; i < 4; ++i)
                            n |= static_cast<std::uint32_t>(conn->partial[pos + i]) << (8 * i);
                        if (!n || n > 2 * MaxEventBytes)
                            throw std::runtime_error("Invalid protocol frame length");
                        if (conn->partial.size() - pos < static_cast<std::size_t>(n) + 4)
                            break;
                        frames.emplace_back(conn->partial.begin() + static_cast<std::ptrdiff_t>(pos + 4),
                                            conn->partial.begin() + static_cast<std::ptrdiff_t>(pos + 4 + n));
                        pos += n + 4;
                    }
                    conn->partial.erase(conn->partial.begin(),
                                        conn->partial.begin() + static_cast<std::ptrdiff_t>(pos));
                }
                std::lock_guard guard(self->mutex);
                for (auto& frame : frames) {
                    if (frame.size() > self->options.maximumQueuedBytes - self->incomingBytes ||
                        self->incoming.size() >= 4096)
                        throw std::runtime_error("Transport inbox full");
                    self->incomingBytes += frame.size();
                    self->incoming.push_back({conn, std::move(frame)});
                }
            } catch (const std::exception& error) {
                conn->stream->abort();
                std::lock_guard guard(self->mutex);
                if (self->errors.size() < 128)
                    self->errors.push_back(error.what());
            }
        };
        callbacks.onWritable = [weakConn]() noexcept {
            if (auto conn = weakConn.lock()) {
                std::lock_guard guard(conn->mutex);
                flushLocked(*conn);
            }
        };
        callbacks.onClosed = [weakConn](cytransport::TransportError) noexcept {
            if (auto conn = weakConn.lock()) {
                std::lock_guard guard(conn->mutex);
                conn->closed = true;
                conn->outbound.clear();
                conn->queued = 0;
            }
        };
        stream->setCallbacks(std::move(callbacks));
    }
    void queueEvent(const std::shared_ptr<Connection>& conn, const Event& e, SyncPriority priority) {
        if (conn->confirmedAtRemote.contains(e.id))
            return;
        const auto proof = eventKey(e);
        if (conn->scheduledEvents.contains(proof))
            return;
        const auto key = "job/" + std::to_string(++nextJob);
        if (!scheduler.enqueue({priority, {key, Hlc::maximum(), 1}}))
            return;
        conn->scheduledEvents.insert(proof);
        jobs[key] = {conn, e};
    }
    void process(const std::shared_ptr<Connection>& c, const Bytes& bytes) {
        const auto j = detail::parseCbor(bytes);
        if (!j.is_array() || j.empty())
            throw std::invalid_argument("Protocol envelope shape");
        const auto kind = j.at(0).get<unsigned>();
        if (kind == 0) {
            auto remote = stateVector(j.at(1));
            const auto local = stateJson(engine);
            // Equal sequence ranges with unequal author digests indicate an equivocation or sparse mismatch.
            for (auto it = j.at(2).begin(); it != j.at(2).end(); ++it)
                if (local.at(1).contains(it.key()) && local.at(1).at(it.key()) == j.at(1).at(it.key()) &&
                    local.at(2).at(it.key()) != it.value())
                    remote.erase(it.key());
            const auto now = HybridLogicalClock::wallTimeMs();
            const auto cutoff = now - static_cast<std::int64_t>(options.recentDays) * 86400000;
            for (const auto& s : engine.eventSummaries(true)) {
                if (c->scheduledEvents.contains(s.id) || c->confirmedAtRemote.contains(s.id))
                    continue;
                bool send = false;
                auto priority = SyncPriority::Realtime;
                if (!s.hasReceipt && engine.authorityId(s.guildId) == c->peer && s.author == engine.peerId())
                    send = true;
                else if (s.hasReceipt && !s.approved && s.author == c->peer)
                    send = true;
                else if (s.accepted && !contains(remote, s.author, s.sequence) &&
                         (s.author == c->peer || engine.canView(c->peer, s))) {
                    if (s.control || s.author == c->peer ||
                        s.authorityOrder >
                            (c->liveAfter.contains(s.guildId) ? c->liveAfter.at(s.guildId) : 0))
                        send = true;
                    else if (options.backfill == BackfillPolicy::FullHistory ||
                             (options.backfill == BackfillPolicy::RecentDays &&
                              s.time.physicalMs >= cutoff)) {
                        send = true;
                        priority = SyncPriority::BackgroundBackfill;
                    }
                }
                if (send)
                    if (auto event = engine.event(s.id))
                        queueEvent(c, *event, priority);
            }
        } else if (kind == 1) {
            const auto event = decodeEvent(detail::bytes(j.at(1)));
            const auto result = engine.ingest(event);
            const auto decision = engine.event(event.id);
            if (event.authority && decision && decision->authority == event.authority) {
                c->confirmedAtRemote.insert(event.id);
                if (c->confirmedAtRemote.size() > 4096)
                    c->confirmedAtRemote.erase(c->confirmedAtRemote.begin());
                send(c, Json::array({4, event.id}));
            }
            if (result.status == EventStatus::Rejected && !event.authority &&
                (!decision || !decision->authority))
                throw std::runtime_error("Rejected remote event: " + result.reason);
        } else if (kind == 2) {
            const auto channel = detail::text(j.at(1), 256);
            const auto before = detail::hlc(j.at(2));
            const auto beforeId = j.size() > 4 ? detail::text(j.at(4), 64) : std::string{};
            const auto limit = j.at(3).get<std::size_t>();
            if (limit == 0 || limit > 1000)
                throw std::invalid_argument("History request limit");
            auto all = engine.events();
            std::sort(all.begin(), all.end(), [](const Event& a, const Event& b) {
                return std::tie(a.time, a.id) < std::tie(b.time, b.id);
            });
            std::vector<std::string> ids;
            for (auto it = all.rbegin(); it != all.rend() && ids.size() < limit; ++it)
                if (std::holds_alternative<MsgCreate>(it->payload) && it->channelId() == channel &&
                    (it->time < before || (j.size() > 4 && it->time == before &&
                                           it->id < (beforeId.empty() ? std::string(65, 'z') : beforeId))) &&
                    engine.canView(c->peer, *it))
                    ids.push_back(it->id);
            const std::set<std::string> selected(ids.begin(), ids.end());
            std::sort(all.begin(), all.end(), [](const Event& a, const Event& b) {
                return std::tie(a.guildId, a.authority->order) < std::tie(b.guildId, b.authority->order);
            });
            for (const auto& e : all) {
                const auto target = std::visit(
                    [](const auto& p) -> std::string {
                        if constexpr (requires { p.messageId; })
                            return p.messageId;
                        else
                            return {};
                    },
                    e.payload);
                if ((e.isControl() || selected.contains(e.id) || selected.contains(target)) &&
                    engine.canView(c->peer, e))
                    queueEvent(c, e, SyncPriority::ActiveViewport);
            }
        } else if (kind == 4) {
            const auto id = detail::text(j.at(1), 64);
            if (unhex(id).size() != 32)
                throw std::invalid_argument("Acknowledgement event ID");
            c->confirmedAtRemote.insert(id);
            if (c->confirmedAtRemote.size() > 4096)
                c->confirmedAtRemote.erase(c->confirmedAtRemote.begin());
        } else if (kind == 3) {
            EphemeralState state;
            state.guildId = detail::text(j.at(1), 256);
            state.channelId = detail::text(j.at(2), 256);
            const auto value = j.at(3).get<unsigned>();
            if (value > 2)
                throw std::invalid_argument("Ephemeral kind");
            state.kind = static_cast<EphemeralKind>(value);
            state.value = detail::text(j.at(4), 1024);
            state.expiresMs = j.at(5).get<std::int64_t>();
            const auto now = HybridLogicalClock::wallTimeMs();
            auto required = permissions::VIEW_CHANNEL |
                            (state.kind == EphemeralKind::VoiceState ? permissions::CONNECT_VOICE
                                                                     : permissions::SEND_MESSAGES);
            if (state.expiresMs < now || state.expiresMs - now > 60000 ||
                (engine.permissionsAt(c->peer, state.guildId, state.channelId) & required) != required ||
                !(engine.permissionsAt(engine.peerId(), state.guildId, state.channelId) &
                  permissions::VIEW_CHANNEL))
                return;
            EphemeralHandler handler;
            {
                std::lock_guard guard(mutex);
                handler = ephemeral;
            }
            if (handler)
                handler(c->peer, state);
            {
                std::lock_guard guard(mutex);
                ephemeralStates[{c->peer, state.guildId, state.channelId, state.kind}] = state;
            }
        } else
            throw std::invalid_argument("Unknown protocol frame type");
    }
    Engine& engine;
    TransportSyncOptions options;
    std::mutex mutex;
    std::recursive_mutex pumpMutex;
    bool stopped{};
    std::vector<std::shared_ptr<cytransport::ITransportBackend>> backends;
    std::vector<std::shared_ptr<Connection>> connections;
    std::deque<std::pair<std::shared_ptr<Connection>, Bytes>> incoming;
    std::size_t incomingBytes{};
    std::vector<std::string> errors;
    EphemeralHandler ephemeral;
    SyncScheduler scheduler;
    std::uint64_t nextJob{};
    std::map<std::string, std::pair<std::weak_ptr<Connection>, Event>> jobs;
    std::uint64_t observer{};
    std::set<std::string> outgoing;
    std::chrono::steady_clock::time_point lastReconcile{};
    std::map<std::tuple<std::string, std::string, std::string, EphemeralKind>, EphemeralState>
        ephemeralStates;
    struct Tracked {
        cytransport::ConnectOptions options;
        bool connecting{};
        std::chrono::steady_clock::time_point retry{};
    };
    std::map<std::string, Tracked> tracked;
    std::vector<std::shared_ptr<cytransport::IPeerSession>> ready;
};
TransportSync::TransportSync(Engine& engine, TransportSyncOptions options)
    : impl_(std::make_shared<Impl>(engine, options)) {
    impl_->initialize();
}
TransportSync::~TransportSync() { impl_->stop(); }
void TransportSync::attach(std::shared_ptr<cytransport::ITransportBackend> backend) {
    if (!backend || backend->localPeerId().toHex() != impl_->engine.peerId())
        throw std::invalid_argument("Backend must use chat Ed25519 public key as PeerId");
    std::weak_ptr<Impl> weak = impl_;
    const auto r = backend->registerProtocolHandler(ProtocolId,
                                                    [weak](const auto& session, const auto& stream) noexcept {
                                                        if (auto self = weak.lock()) {
                                                            try {
                                                                self->accept(session, stream);
                                                            } catch (const std::exception& error) {
                                                                stream->abort();
                                                                std::lock_guard guard(self->mutex);
                                                                if (self->errors.size() < 128)
                                                                    self->errors.push_back(error.what());
                                                            }
                                                        } else
                                                            stream->close();
                                                    });
    if (!r)
        throw std::runtime_error(std::string(cytransport::toString(r.error())));
    std::lock_guard guard(impl_->mutex);
    impl_->backends.push_back(std::move(backend));
}
void TransportSync::connect(const std::shared_ptr<cytransport::IPeerSession>& session) {
    if (!session)
        throw std::invalid_argument("Null session");
    auto r = session->openStream(ProtocolId, cytransport::StreamPriority::High);
    if (!r)
        throw std::runtime_error(std::string(cytransport::toString(r.error())));
    impl_->accept(session, r.value());
}
void TransportSync::publish(const Event& event) {
    if (!verifyEvent(event))
        throw std::invalid_argument("Cannot publish invalid event");
    const auto stored = impl_->engine.event(event.id);
    if (!stored)
        throw std::runtime_error("Publish requires a persisted event or proposal");
    std::lock_guard guard(impl_->pumpMutex);
    for (const auto& c : impl_->snapshot())
        if ((!stored->authority && c->peer == impl_->engine.authorityId(stored->guildId)) ||
            (stored->authority && !stored->authority->approved && c->peer == stored->authorId()) ||
            (stored->authority && stored->authority->approved &&
             (stored->authorId() == c->peer || impl_->engine.canView(c->peer, *stored))))
            impl_->queueEvent(c, *stored, SyncPriority::Realtime);
}
void TransportSync::trackPeer(cytransport::ConnectOptions options) {
    if (options.peer.isNull())
        throw std::invalid_argument("Pinned peer required");
    std::lock_guard lock(impl_->mutex);
    impl_->tracked[options.peer.toHex()] = {std::move(options), false, {}};
}
void TransportSync::requestHistoryWindow(const std::string& channel, Hlc before, std::size_t limit) {
    if (!impl_->scheduler.enqueue({SyncPriority::ActiveViewport, {"history/" + channel, before, limit}}))
        throw std::invalid_argument("Invalid history request or full scheduler");
}
void TransportSync::requestHistoryPage(const std::string& channel, HistoryCursor before, std::size_t limit) {
    if (limit == 0 || limit > 1000)
        throw std::invalid_argument("History limit");
    for (const auto& c : impl_->snapshot())
        impl_->send(c, Json::array({2, channel, detail::hlc(before.time), limit, before.messageId}));
}
void TransportSync::sendEphemeral(const EphemeralState& state) {
    const auto required =
        permissions::VIEW_CHANNEL |
        (state.kind == EphemeralKind::VoiceState ? permissions::CONNECT_VOICE : permissions::SEND_MESSAGES);
    if ((impl_->engine.permissionsAt(impl_->engine.peerId(), state.guildId, state.channelId) & required) !=
        required)
        throw std::runtime_error("Ephemeral permission denied");
    if (state.value.size() > 1024)
        throw std::invalid_argument("Ephemeral value limit");
    const auto all = impl_->snapshot();
    for (const auto& c : all)
        if (impl_->engine.permissionsAt(c->peer, state.guildId, state.channelId) & permissions::VIEW_CHANNEL)
            impl_->send(c, Json::array({3, state.guildId, state.channelId, static_cast<unsigned>(state.kind),
                                        state.value, state.expiresMs}));
}
void TransportSync::setEphemeralHandler(EphemeralHandler handler) {
    std::lock_guard guard(impl_->mutex);
    impl_->ephemeral = std::move(handler);
}
std::vector<std::string> TransportSync::pump(std::size_t budget) {
    std::lock_guard pumping(impl_->pumpMutex);
    std::vector<std::string> errors;
    for (const auto& c : impl_->snapshot())
        if (c->helloPending) {
            c->helloPending = false;
            try {
                impl_->send(c, stateJson(impl_->engine));
            } catch (const std::exception& e) {
                errors.push_back(e.what());
            }
        }
    std::set<std::string> outgoing;
    std::vector<std::shared_ptr<cytransport::IPeerSession>> ready;
    {
        std::lock_guard lock(impl_->mutex);
        outgoing.swap(impl_->outgoing);
        ready.swap(impl_->ready);
    }
    for (const auto& session : ready)
        try {
            connect(session);
        } catch (const std::exception& e) {
            errors.push_back(e.what());
        }
    std::vector<Event> outgoingEvents;
    for (const auto& id : outgoing)
        if (auto event = impl_->engine.event(id))
            outgoingEvents.push_back(*event);
    std::sort(outgoingEvents.begin(), outgoingEvents.end(), [](const Event& a, const Event& b) {
        return std::make_tuple(a.guildId, a.authority ? a.authority->order : UINT64_MAX, a.sequence) <
               std::make_tuple(b.guildId, b.authority ? b.authority->order : UINT64_MAX, b.sequence);
    });
    for (const auto& event : outgoingEvents)
        try {
            publish(event);
        } catch (const std::exception& e) {
            errors.push_back(e.what());
        }
    const auto steadyNow = std::chrono::steady_clock::now();
    if (steadyNow - impl_->lastReconcile >= impl_->options.reconcileInterval) {
        impl_->lastReconcile = steadyNow;
        for (const auto& c : impl_->snapshot())
            try {
                impl_->send(c, stateJson(impl_->engine));
            } catch (const std::exception& e) {
                errors.push_back(e.what());
            }
        std::lock_guard lock(impl_->mutex);
        std::weak_ptr<Impl> weak = impl_;
        for (auto& [peer, t] : impl_->tracked)
            if (!t.connecting && t.retry <= steadyNow && !impl_->backends.empty()) {
                bool connected = false;
                for (const auto& c : impl_->connections)
                    if (c->peer == peer && c->stream->isOpen())
                        connected = true;
                if (connected)
                    continue;
                t.connecting = true;
                t.retry = steadyNow + std::chrono::seconds(2);
                const auto status =
                    impl_->backends.front()->connect(t.options, [weak, peer](auto result) noexcept {
                        if (auto self = weak.lock()) {
                            std::lock_guard guard(self->mutex);
                            self->tracked[peer].connecting = false;
                            if (result)
                                self->ready.push_back(result.value());
                        }
                    });
                if (!status)
                    t.connecting = false;
            }
    }
    std::vector<std::pair<std::string, EphemeralState>> expired;
    EphemeralHandler ephemeral;
    {
        std::lock_guard lock(impl_->mutex);
        ephemeral = impl_->ephemeral;
        const auto wall = HybridLogicalClock::wallTimeMs();
        for (auto it = impl_->ephemeralStates.begin(); it != impl_->ephemeralStates.end();) {
            if (it->second.expiresMs <= wall) {
                auto state = it->second;
                state.expired = true;
                expired.push_back({std::get<0>(it->first), std::move(state)});
                it = impl_->ephemeralStates.erase(it);
            } else
                ++it;
        }
    }
    if (ephemeral)
        for (const auto& [peer, state] : expired)
            try {
                ephemeral(peer, state);
            } catch (...) {
            }
    for (std::size_t i = 0; i < budget; ++i) {
        std::pair<std::shared_ptr<Connection>, Bytes> frame;
        {
            std::lock_guard guard(impl_->mutex);
            if (impl_->incoming.empty())
                break;
            frame = std::move(impl_->incoming.front());
            impl_->incoming.pop_front();
            impl_->incomingBytes -= frame.second.size();
        }
        try {
            impl_->process(frame.first, frame.second);
        } catch (const std::exception& e) {
            errors.push_back(e.what());
        }
    }
    for (std::size_t jobIndex = 0; jobIndex < budget; ++jobIndex) {
        auto work = impl_->scheduler.take();
        if (!work)
            break;
        try {
            if (work->history.channelId.starts_with("history/"))
                for (const auto& c : impl_->snapshot())
                    impl_->send(c, Json::array({2, work->history.channelId.substr(8),
                                                detail::hlc(work->history.before), work->history.limit}));
            else {
                auto found = impl_->jobs.find(work->history.channelId);
                if (found != impl_->jobs.end()) {
                    auto job = std::move(found->second);
                    impl_->jobs.erase(found);
                    if (auto c = job.first.lock()) {
                        c->scheduledEvents.erase(eventKey(job.second));
                        impl_->send(c, Json::array({1, Json::binary(encodeEvent(job.second))}));
                    }
                }
            }
        } catch (const std::exception& e) {
            errors.push_back(e.what());
        }
    }
    {
        std::lock_guard guard(impl_->mutex);
        errors.insert(errors.end(), impl_->errors.begin(), impl_->errors.end());
        impl_->errors.clear();
    }
    return errors;
}
} // namespace cyptchat
