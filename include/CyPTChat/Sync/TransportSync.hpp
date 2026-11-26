#pragma once
#include <CyPTChat/Core/Engine.hpp>
#include <CyPTChat/Core/Scheduler.hpp>
#include <CyPTChat/Core/SyncProvider.hpp>
#include <CyTransport/ITransportBackend.hpp>

namespace cyptchat {
inline constexpr std::string_view ProtocolId = "cyptchat/1.0";
struct TransportSyncOptions {
    BackfillPolicy backfill{BackfillPolicy::RecentDays};
    unsigned recentDays{7};
    std::size_t maximumQueuedBytes{16 * 1024 * 1024};
    std::chrono::milliseconds reconcileInterval{2000};
};
/// Reliable framed CBOR over CyTransport. Chat identity must equal the transport PeerId bytes.
/// Backend callbacks only buffer input; pump() processes SQLite/replay on the host's worker thread.
/// Keep Engine alive until this object is destroyed. Public methods may be called concurrently.
class TransportSync final : public ISyncProvider {
  public:
    TransportSync(Engine&, TransportSyncOptions = {});
    ~TransportSync();
    TransportSync(const TransportSync&) = delete;
    TransportSync& operator=(const TransportSync&) = delete;
    void attach(std::shared_ptr<cytransport::ITransportBackend>);
    void connect(const std::shared_ptr<cytransport::IPeerSession>&);
    void publish(const Event&);
    void requestHistoryWindow(const std::string& channelId, Hlc beforeHlc, std::size_t limit);
    void requestHistoryPage(const std::string&, HistoryCursor, std::size_t limit);
    /// Opt-in reconnect using attached backends. Lifecycle/worker scheduling remain with the host.
    void trackPeer(cytransport::ConnectOptions);
    void sendEphemeral(const EphemeralState&);
    using EphemeralHandler = std::function<void(const std::string&, const EphemeralState&)>;
    void setEphemeralHandler(EphemeralHandler);
    /// Drain up to budget input frames and budget weighted outbound jobs. Returns diagnostics.
    [[nodiscard]] std::vector<std::string> pump(std::size_t budget = 64);

  private:
    class Impl;
    std::shared_ptr<Impl> impl_;
};
} // namespace cyptchat
