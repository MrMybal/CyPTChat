#include <CyPTChat/Adapters/CyRtcProvider.hpp>
#include <algorithm>
#include <map>
#include <mutex>
#include <set>

namespace cyptchat {
namespace {
/// CyRTC keeps its native signalling format; only the outer protocol route binds room and track.
class MappedStream final : public cytransport::IStream {
  public:
    explicit MappedStream(std::shared_ptr<cytransport::IStream> stream) : stream_(std::move(stream)) {}
    std::string_view protocolId() const noexcept override { return cyrtc::kProtocolId; }
    cytransport::StreamPriority priority() const noexcept override { return stream_->priority(); }
    std::shared_ptr<cytransport::IPeerSession> session() const override { return stream_->session(); }
    bool isOpen() const noexcept override { return stream_->isOpen(); }
    void setCallbacks(cytransport::StreamCallbacks callbacks) override {
        stream_->setCallbacks(std::move(callbacks));
    }
    void setReadEnabled(bool enabled) override { stream_->setReadEnabled(enabled); }
    cytransport::Status send(std::span<const std::uint8_t> data) override { return stream_->send(data); }
    void close() override { stream_->close(); }
    void abort() override { stream_->abort(); }

  private:
    std::shared_ptr<cytransport::IStream> stream_;
};
class MappedSession final : public cytransport::IPeerSession {
  public:
    MappedSession(std::shared_ptr<cytransport::IPeerSession> peer, std::string protocol,
                  std::function<bool(std::span<const std::uint8_t>)> guard)
        : peer_(std::move(peer)), protocol_(std::move(protocol)), guard_(std::move(guard)) {
        const auto hash =
            unhex(digest({reinterpret_cast<const std::uint8_t*>(protocol_.data()), protocol_.size()}));
        std::copy_n(hash.begin(), tag_.size(), tag_.begin());
    }
    cytransport::PeerId localPeerId() const noexcept override { return peer_->localPeerId(); }
    cytransport::PeerId remotePeerId() const noexcept override { return peer_->remotePeerId(); }
    bool isConnected() const noexcept override { return peer_->isConnected(); }
    cytransport::LinkMetrics metrics() const override { return peer_->metrics(); }
    cytransport::Result<std::shared_ptr<cytransport::IStream>>
    openStream(std::string_view protocol, cytransport::StreamPriority priority) override {
        if (protocol != cyrtc::kProtocolId)
            return cytransport::TransportError::ProtocolNotSupported;
        auto result = peer_->openStream(protocol_, priority);
        if (!result)
            return result.error();
        return std::static_pointer_cast<cytransport::IStream>(std::make_shared<MappedStream>(result.value()));
    }
    cytransport::Status sendDatagram(std::uint8_t id, std::span<const std::uint8_t> data) override {
        Bytes wrapped(tag_.begin(), tag_.end());
        wrapped.insert(wrapped.end(), data.begin(), data.end());
        return peer_->sendDatagram(id, wrapped);
    }
    std::size_t maxDatagramSize() const noexcept override {
        const auto size = peer_->maxDatagramSize();
        return size > tag_.size() ? size - tag_.size() : 0;
    }
    void setDatagramHandler(std::uint8_t id, cytransport::DatagramHandler handler) override {
        if (!handler) {
            peer_->setDatagramHandler(id, {});
            return;
        }
        const auto tag = tag_;
        peer_->setDatagramHandler(id, [tag, guard = guard_, handler = std::move(handler)](
                                          std::uint8_t channel, std::span<const std::uint8_t> bytes) {
            if (bytes.size() >= tag.size() && std::equal(tag.begin(), tag.end(), bytes.begin()) &&
                guard(bytes.subspan(tag.size())))
                handler(channel, bytes.subspan(tag.size()));
        });
    }
    void close() override { /* A media call never closes its host-owned transport session. */ }

  private:
    std::shared_ptr<cytransport::IPeerSession> peer_;
    std::string protocol_;
    std::array<std::uint8_t, 16> tag_{};
    std::function<bool(std::span<const std::uint8_t>)> guard_;
};
std::string protocolFor(const std::string& guild, const std::string& channel, RtcTrack track) {
    const std::string context = guild + "\n" + channel + "\n" + std::to_string(static_cast<unsigned>(track));
    return "cyptchat/rtc/1/" +
           digest({reinterpret_cast<const std::uint8_t*>(context.data()), context.size()});
}
} // namespace
class CyRtcProvider::Impl : public std::enable_shared_from_this<Impl>, public cytransport::ISessionObserver {
  public:
    struct Call;
    struct Audio final : cyrtc::IAudioSessionHandler {
        std::weak_ptr<Impl> owner;
        std::string peer;
        std::string channel;
        std::vector<cyrtc::AudioCapability> audioCapabilities() override {
            if (auto self = owner.lock())
                return self->options.audioCapabilities;
            return {};
        }
        void onAudioNegotiated(const std::shared_ptr<cyrtc::RtcSession>&,
                               const cyrtc::AudioStreamParameters&) override {}
        void onAudioFrame(const std::shared_ptr<cyrtc::RtcSession>&,
                          const cyrtc::ReceivedAudioFrame& frame) override {
            if (auto self = owner.lock())
                self->frame(peer, channel, RtcTrack::Voice, frame.timestamp, false, frame.payload);
        }
        void onSessionClosed(const std::shared_ptr<cyrtc::RtcSession>&) override {}
    };
    struct Video final : cyrtc::IVideoSessionHandler {
        std::weak_ptr<Impl> owner;
        std::string peer, channel;
        RtcTrack track{};
        std::vector<cyrtc::VideoCapability> videoCapabilities() override {
            if (auto self = owner.lock())
                return self->options.videoCapabilities;
            return {};
        }
        void onVideoNegotiated(const std::shared_ptr<cyrtc::RtcSession>&,
                               const cyrtc::VideoStreamParameters&) override {}
        void onVideoFrame(const std::shared_ptr<cyrtc::RtcSession>&,
                          const cyrtc::ReceivedVideoFrame& value) override {
            if (auto self = owner.lock())
                self->frame(peer, channel, track, value.timestamp, value.keyFrame, value.payload);
        }
        void onKeyFrameRequested(const std::shared_ptr<cyrtc::RtcSession>&) override {}
        void onTargetBitrateChanged(const std::shared_ptr<cyrtc::RtcSession>&, std::uint32_t) override {}
        void onSessionClosed(const std::shared_ptr<cyrtc::RtcSession>&) override {}
    };
    struct Call {
        std::shared_ptr<cyrtc::RtcSession> session;
        std::shared_ptr<Audio> audio;
        std::shared_ptr<Video> video;
        std::string peer, channel;
        RtcTrack track{};
    };
    Impl(Engine& e, CyRtcProviderOptions o) : engine(e), options(std::move(o)) {
        if (options.firstDatagramChannel > 253 || options.audioCapabilities.empty() ||
            options.videoCapabilities.empty())
            throw std::invalid_argument("Invalid RTC tracks/capabilities");
    }
    void initialize() {
        std::weak_ptr<Impl> weak = shared_from_this();
        observer = engine.subscribe([weak](const Event& event, const IngestResult& result) {
            if (event.isControl() && result.status == EventStatus::Accepted)
                if (auto self = weak.lock()) {
                    std::lock_guard lock(self->mutex);
                    self->enforce();
                }
        });
    }
    void enforce() {
        if (!room)
            return;
        if (!permitted(engine.peerId(), *room, RtcTrack::Voice, false)) {
            leaveRoom();
            return;
        }
        if (screen && !permitted(engine.peerId(), *room, RtcTrack::Screen, true))
            screen = false;
        for (auto& [key, call] : calls) {
            (void)key;
            if (!permitted(call.peer, *room, RtcTrack::Voice, false) ||
                (call.track == RtcTrack::Screen && !screen &&
                 !permitted(call.peer, *room, RtcTrack::Screen, true)))
                call.session->close();
        }
    }
    bool permitted(const std::string& peer, const Channel& target, RtcTrack track, bool sending) const {
        auto required = permissions::VIEW_CHANNEL | permissions::CONNECT_VOICE;
        if (track == RtcTrack::Screen && sending)
            required |= permissions::SCREEN_SHARE;
        return (engine.permissionsAt(peer, target.guildId, target.id) & required) == required;
    }
    void frame(const std::string& peer, const std::string& channel, RtcTrack track,
               cyrtc::MediaTicks timestamp, bool keyFrame, std::span<const std::uint8_t> bytes) {
        std::function<void(const RtcMediaFrame&)> callback;
        {
            std::lock_guard lock(mutex);
            if (stopped || !room || room->id != channel || !permitted(engine.peerId(), *room, track, false) ||
                !permitted(peer, *room, track, true))
                return;
            callback = options.onFrame;
        }
        if (callback)
            try {
                callback({channel, peer, track, timestamp, keyFrame, Bytes(bytes.begin(), bytes.end())});
            } catch (...) {
            }
    }
    void onSessionOpened(const std::shared_ptr<cytransport::IPeerSession>& session) override {
        std::lock_guard lock(mutex);
        if (!stopped)
            peers[session->remotePeerId().toHex()] = session;
    }
    void onSessionClosed(const std::shared_ptr<cytransport::IPeerSession>& session,
                         cytransport::TransportError) override {
        std::lock_guard lock(mutex);
        peers.erase(session->remotePeerId().toHex());
    }
    void configure(const std::shared_ptr<cyrtc::RtcSession>& session, const std::string& peer,
                   RtcTrack track) {
        const auto channel = room->id;
        Call call;
        call.session = session;
        call.peer = peer;
        call.channel = channel;
        call.track = track;
        if (track == RtcTrack::Voice) {
            call.audio = std::make_shared<Audio>();
            call.audio->owner = shared_from_this();
            call.audio->peer = peer;
            call.audio->channel = channel;
            session->setAudioHandler(call.audio);
        } else {
            call.video = std::make_shared<Video>();
            call.video->owner = shared_from_this();
            call.video->peer = peer;
            call.video->channel = channel;
            call.video->track = track;
            session->setVideoHandler(call.video);
        }
        if (options.configureSession)
            try {
                options.configureSession(session, channel, peer, track);
            } catch (...) {
                session->close();
                throw;
            }
        std::weak_ptr<Impl> weak = shared_from_this();
        cyrtc::RtcSessionCallbacks callbacks;
        callbacks.onStateChanged = [weak, peer, channel, track](auto state, auto) noexcept {
            if (auto self = weak.lock()) {
                std::function<void(const std::string&, const std::string&, RtcTrack, cyrtc::SessionState)>
                    callback;
                {
                    std::lock_guard lock(self->mutex);
                    callback = self->options.onState;
                }
                if (callback)
                    try {
                        callback(channel, peer, track, state);
                    } catch (...) {
                    }
            }
        };
        session->setCallbacks(std::move(callbacks));
        calls[{peer, track}] = std::move(call);
        const auto status = session->start();
        if (!status) {
            session->close();
            errors.push_back(std::string("CyRTC start: ") + std::string(cyrtc::toString(status.error())));
        } else
            (void)session->setLocalMediaState(
                {false, track == RtcTrack::Voice || (track == RtcTrack::Camera ? camera : screen)});
    }
    cyrtc::RtcSessionConfig config(RtcTrack track) const {
        cyrtc::RtcSessionConfig c;
        c.datagramChannel =
            static_cast<std::uint8_t>(options.firstDatagramChannel + static_cast<unsigned>(track));
        return c;
    }
    void incoming(const std::shared_ptr<cytransport::IPeerSession>& peer,
                  const std::shared_ptr<cytransport::IStream>& stream, RtcTrack track,
                  const std::string& channel) {
        std::lock_guard lock(mutex);
        const auto id = peer->remotePeerId().toHex();
        if (stopped || !room || room->id != channel || !permitted(engine.peerId(), *room, track, false) ||
            !permitted(id, *room, track, true)) {
            stream->abort();
            return;
        }
        const auto key = std::make_pair(id, track);
        auto previous = calls.find(key);
        if (previous != calls.end() && previous->second.session->state() != cyrtc::SessionState::Closed) {
            // Deterministic glare resolution; close the loser BEFORE installing the winner's datagram
            // handler.
            if (engine.peerId() < id && previous->second.session->role() == cyrtc::SessionRole::Offerer) {
                stream->abort();
                return;
            }
            previous->second.session->close();
            calls.erase(previous);
        }
        auto mapped = mappedPeer(peer, track);
        auto result =
            cyrtc::RtcSession::answer(mapped, std::make_shared<MappedStream>(stream), config(track));
        if (!result) {
            stream->abort();
            return;
        }
        peers[id] = peer;
        configure(result.value(), id, track);
    }
    void registerRoom(const std::shared_ptr<cytransport::ITransportBackend>& backend) {
        if (!room)
            return;
        std::weak_ptr<Impl> weak = shared_from_this();
        for (auto track : {RtcTrack::Voice, RtcTrack::Camera, RtcTrack::Screen}) {
            const auto protocol = protocolFor(room->guildId, room->id, track);
            const auto channel = room->id;
            auto result = backend->registerProtocolHandler(
                protocol, [weak, track, channel](const auto& peer, const auto& stream) noexcept {
                    if (auto self = weak.lock())
                        try {
                            self->incoming(peer, stream, track, channel);
                        } catch (...) {
                            stream->abort();
                        }
                    else
                        stream->close();
                });
            if (!result)
                throw std::runtime_error("RTC room protocol already registered");
            registered.push_back({backend, protocol});
        }
    }
    std::shared_ptr<MappedSession> mappedPeer(const std::shared_ptr<cytransport::IPeerSession>& peer,
                                              RtcTrack track) {
        std::weak_ptr<Impl> weak = shared_from_this();
        const auto target = *room;
        const auto remote = peer->remotePeerId().toHex();
        return std::make_shared<MappedSession>(
            peer, protocolFor(target.guildId, target.id, track),
            [weak, target, remote, track](std::span<const std::uint8_t> bytes) {
                auto self = weak.lock();
                if (!self)
                    return false;
                std::lock_guard lock(self->mutex);
                if (!self->room || self->room->id != target.id ||
                    !self->permitted(self->engine.peerId(), target, track, false) ||
                    !self->permitted(remote, target, RtcTrack::Voice, false))
                    return false;
                const auto packet = cyrtc::parsePacket(bytes);
                if (!packet)
                    return false;
                return track != RtcTrack::Screen || packet.value().header.kind != cyrtc::PacketKind::Video ||
                       self->permitted(remote, target, track, true);
            });
    }
    void leaveRoom() {
        for (auto& [key, call] : calls) {
            (void)key;
            call.session->close();
        }
        calls.clear();
        for (const auto& [backend, protocol] : registered)
            backend->unregisterProtocolHandler(protocol);
        registered.clear();
        room.reset();
        camera = false;
        screen = false;
    }
    void stop() {
        engine.unsubscribe(observer);
        std::lock_guard lock(mutex);
        if (stopped)
            return;
        stopped = true;
        leaveRoom();
    }
    Engine& engine;
    CyRtcProviderOptions options;
    mutable std::recursive_mutex mutex;
    bool stopped{}, camera{}, screen{};
    std::uint64_t observer{};
    std::optional<Channel> room;
    std::map<std::string, std::shared_ptr<cytransport::IPeerSession>> peers;
    std::vector<std::shared_ptr<cytransport::ITransportBackend>> backends;
    std::vector<std::pair<std::shared_ptr<cytransport::ITransportBackend>, std::string>> registered;
    std::map<std::pair<std::string, RtcTrack>, Call> calls;
    std::vector<std::string> errors;
    std::map<std::pair<std::string, RtcTrack>, std::chrono::steady_clock::time_point> retry;
};
CyRtcProvider::CyRtcProvider(Engine& engine, CyRtcProviderOptions options)
    : impl_(std::make_shared<Impl>(engine, std::move(options))) {
    impl_->initialize();
}
CyRtcProvider::~CyRtcProvider() { shutdown(); }
void CyRtcProvider::attach(std::shared_ptr<cytransport::ITransportBackend> backend) {
    if (!backend || backend->localPeerId().toHex() != impl_->engine.peerId())
        throw std::invalid_argument("RTC backend identity mismatch");
    std::lock_guard lock(impl_->mutex);
    if (impl_->stopped)
        throw std::runtime_error("RTC provider stopped");
    impl_->registerRoom(backend);
    backend->addSessionObserver(impl_);
    impl_->backends.push_back(std::move(backend));
}
void CyRtcProvider::addPeer(std::shared_ptr<cytransport::IPeerSession> session) {
    if (!session || session->localPeerId().toHex() != impl_->engine.peerId())
        throw std::invalid_argument("RTC peer identity mismatch");
    impl_->onSessionOpened(session);
}
void CyRtcProvider::join(const std::string& channel) {
    const auto room = impl_->engine.channel(channel);
    if (!room || room->kind != ChannelKind::Voice ||
        !impl_->permitted(impl_->engine.peerId(), *room, RtcTrack::Voice, true))
        throw std::runtime_error("Joining voice is unauthorized");
    std::lock_guard lock(impl_->mutex);
    if (impl_->stopped)
        throw std::runtime_error("RTC provider stopped");
    if (impl_->room && impl_->room->id == channel)
        return;
    impl_->leaveRoom();
    impl_->room = room;
    for (const auto& backend : impl_->backends)
        impl_->registerRoom(backend);
}
void CyRtcProvider::leave(const std::string& channel) {
    std::lock_guard lock(impl_->mutex);
    if (impl_->room && impl_->room->id == channel)
        impl_->leaveRoom();
}
void CyRtcProvider::setCamera(const std::string& channel, bool enabled) {
    std::lock_guard lock(impl_->mutex);
    if (!impl_->room || impl_->room->id != channel ||
        !impl_->permitted(impl_->engine.peerId(), *impl_->room, RtcTrack::Camera, true))
        throw std::runtime_error("Camera access denied");
    impl_->camera = enabled;
    for (auto& [key, call] : impl_->calls) {
        (void)key;
        if (call.track == RtcTrack::Camera)
            (void)call.session->setLocalMediaState({false, enabled});
    }
}
void CyRtcProvider::setScreenShare(const std::string& channel, bool enabled) {
    std::lock_guard lock(impl_->mutex);
    if (!impl_->room || impl_->room->id != channel ||
        (enabled && !impl_->permitted(impl_->engine.peerId(), *impl_->room, RtcTrack::Screen, true)))
        throw std::runtime_error("Screen share access denied");
    impl_->screen = enabled;
    for (auto& [key, call] : impl_->calls) {
        (void)key;
        if (call.track == RtcTrack::Screen)
            (void)call.session->setLocalMediaState({false, enabled});
    }
}
std::size_t CyRtcProvider::sendAudioFrame(cyrtc::MediaTicks timestamp,
                                          std::span<const std::uint8_t> payload) {
    std::lock_guard lock(impl_->mutex);
    if (!impl_->room || !impl_->permitted(impl_->engine.peerId(), *impl_->room, RtcTrack::Voice, true))
        throw std::runtime_error("Voice access denied");
    std::size_t sent = 0;
    for (const auto& [key, call] : impl_->calls) {
        (void)key;
        if (call.track == RtcTrack::Voice && impl_->permitted(call.peer, *impl_->room, call.track, false) &&
            call.session->sendAudioFrame(timestamp, payload))
            ++sent;
    }
    return sent;
}
std::size_t CyRtcProvider::sendVideoFrame(RtcTrack track, cyrtc::MediaTicks timestamp, bool keyFrame,
                                          std::span<const std::uint8_t> payload) {
    if (track == RtcTrack::Voice)
        throw std::invalid_argument("Video requires camera or screen track");
    std::lock_guard lock(impl_->mutex);
    if (!impl_->room || !(track == RtcTrack::Camera ? impl_->camera : impl_->screen) ||
        !impl_->permitted(impl_->engine.peerId(), *impl_->room, track, true))
        throw std::runtime_error("Video track disabled or unauthorized");
    std::size_t sent = 0;
    for (const auto& [key, call] : impl_->calls) {
        (void)key;
        if (call.track == track && impl_->permitted(call.peer, *impl_->room, track, false) &&
            call.session->sendVideoFrame(timestamp, keyFrame, payload))
            ++sent;
    }
    return sent;
}
std::size_t CyRtcProvider::connectedSessions(RtcTrack track) const {
    std::lock_guard lock(impl_->mutex);
    return static_cast<std::size_t>(
        std::count_if(impl_->calls.begin(), impl_->calls.end(), [&](const auto& value) {
            return value.second.track == track &&
                   value.second.session->state() == cyrtc::SessionState::Connected;
        }));
}
std::vector<std::string> CyRtcProvider::pump() {
    std::lock_guard lock(impl_->mutex);
    impl_->enforce();
    if (impl_->room) {
        if (!impl_->permitted(impl_->engine.peerId(), *impl_->room, RtcTrack::Voice, true))
            impl_->leaveRoom();
        else {
            if (impl_->screen &&
                !impl_->permitted(impl_->engine.peerId(), *impl_->room, RtcTrack::Screen, true))
                impl_->screen = false;
            for (auto& [key, call] : impl_->calls) {
                (void)key;
                if (!impl_->permitted(call.peer, *impl_->room, RtcTrack::Voice, false))
                    call.session->close();
            }
            const auto now = std::chrono::steady_clock::now();
            for (const auto& [peer, session] : impl_->peers)
                if (session->isConnected() && impl_->permitted(peer, *impl_->room, RtcTrack::Voice, false))
                    for (auto track : {RtcTrack::Voice, RtcTrack::Camera, RtcTrack::Screen}) {
                        if (track == RtcTrack::Camera && !impl_->camera)
                            continue;
                        if (track == RtcTrack::Screen && !impl_->screen)
                            continue;
                        const auto key = std::make_pair(peer, track);
                        auto previous = impl_->calls.find(key);
                        if (previous != impl_->calls.end() &&
                            previous->second.session->state() != cyrtc::SessionState::Closed)
                            continue;
                        if (impl_->retry.contains(key) && impl_->retry.at(key) > now)
                            continue;
                        impl_->retry[key] = now + std::chrono::milliseconds(250);
                        auto mapped = impl_->mappedPeer(session, track);
                        auto result = cyrtc::RtcSession::offer(mapped, impl_->config(track));
                        if (result)
                            impl_->configure(result.value(), peer, track);
                        else
                            impl_->errors.push_back("CyRTC offer failed");
                    }
        }
    }
    std::vector<std::string> errors;
    errors.swap(impl_->errors);
    return errors;
}
void CyRtcProvider::shutdown() { impl_->stop(); }
} // namespace cyptchat
