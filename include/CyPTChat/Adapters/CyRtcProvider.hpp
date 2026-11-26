#pragma once
#include <CyPTChat/Bridge/Providers.hpp>
#include <CyPTChat/Core/Engine.hpp>
#include <CyRTC/Core/RtcSession.hpp>
#include <CyTransport/ITransportBackend.hpp>

namespace cyptchat {
enum class RtcTrack : std::uint8_t { Voice, Camera, Screen };
struct RtcMediaFrame {
    std::string channelId, peerId;
    RtcTrack track{};
    cyrtc::MediaTicks timestamp{};
    bool keyFrame{};
    Bytes payload;
};
struct CyRtcProviderOptions {
    std::vector<cyrtc::AudioCapability> audioCapabilities{{"pcmu", 8000, 1, 20, 64000}};
    std::vector<cyrtc::VideoCapability> videoCapabilities{{"raw-rgba", 1280, 720, 30, 2500000}};
    std::uint8_t firstDatagramChannel{0x60}; ///< Three reserved channels; voice/camera/screen stay separate.
    std::function<void(const RtcMediaFrame&)> onFrame;
    std::function<void(const std::string& channel, const std::string& peer, RtcTrack, cyrtc::SessionState)>
        onState;
    /// Before start(), optionally attach host-owned CyRTC Audio/Video pipelines or custom handlers.
    /// Keep pipelines alive; do not start/close the session here. The adapter still gates inbound datagrams.
    std::function<void(const std::shared_ptr<cyrtc::RtcSession>&, const std::string& channel,
                       const std::string& peer, RtcTrack)>
        configureSession;
};
/// Real CyRTC sessions and frame transport, independent of device capture/UI/codec modules.
/// Host supplies encoded frames matching negotiated capabilities (or connects CyRTC pipelines).
/// One joined voice room per provider, mesh sessions per authenticated peer, independent camera/screen
/// tracks. Rights are checked on send/receive and pump closes calls following membership revocation.
class CyRtcProvider final : public IVoiceVideoSessionProvider {
  public:
    CyRtcProvider(Engine&, CyRtcProviderOptions = {});
    ~CyRtcProvider() override;
    CyRtcProvider(const CyRtcProvider&) = delete;
    CyRtcProvider& operator=(const CyRtcProvider&) = delete;
    void attach(std::shared_ptr<cytransport::ITransportBackend>);
    void addPeer(std::shared_ptr<cytransport::IPeerSession>);
    void join(const std::string& channelId) override;
    void leave(const std::string& channelId) override;
    void setCamera(const std::string& channelId, bool enabled) override;
    void setScreenShare(const std::string& channelId, bool enabled) override;
    /// Return the number of peers that accepted the frame into their actual CyRTC session.
    [[nodiscard]] std::size_t sendAudioFrame(cyrtc::MediaTicks, std::span<const std::uint8_t>);
    [[nodiscard]] std::size_t sendVideoFrame(RtcTrack, cyrtc::MediaTicks, bool keyFrame,
                                             std::span<const std::uint8_t>);
    [[nodiscard]] std::size_t connectedSessions(RtcTrack) const;
    [[nodiscard]] std::vector<std::string> pump();
    void shutdown();

  private:
    class Impl;
    std::shared_ptr<Impl> impl_;
};
} // namespace cyptchat
