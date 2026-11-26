#pragma once
#include <CyPTChat/Bridge/Providers.hpp>
#include <CyPTChat/Core/Engine.hpp>
#include <CyTransport/ITransportBackend.hpp>
#include <chrono>

namespace cyptchat {
/// Snapshot of the current source attempt. completedBytes includes resumedBytes; wireBytes counts
/// block payload actually received in this attempt. operationId stays stable across source attempts.
/// Counters are per attempt. Notifications run from pump(), outside its lock.
struct AttachmentTransferProgress {
    std::string attachmentId, peerId, operationId;
    std::size_t attempt{};
    std::uint64_t totalBytes{}, completedBytes{}, resumedBytes{}, wireBytes{};
    bool operator==(const AttachmentTransferProgress&) const = default;
};
/// A dormant operation resolved against the current signed message and local view rights.
struct ResumableAttachmentDownload {
    std::string operationId;
    AttachmentLocation location;
    bool paused{};         ///< Requires explicit resumeDownload(), including after restart.
    bool persistent{true}; ///< False when restart retention is disabled; expires at shutdown.
};
struct CyPSendProviderOptions {
    std::filesystem::path cacheDirectory;
    std::chrono::milliseconds requestTimeout{30000};
    std::size_t maximumConcurrentTransfers{16};
    std::uint64_t bandwidthBytesPerSecond{};
    /// Availability/initial-offer deadline. Progressing transfers use requestTimeout instead.
    std::chrono::milliseconds discoveryTimeout{1000};
    std::size_t maximumDiscoveryPeers{32}; ///< 1..256 authenticated peers per operation.
    std::size_t maximumSourceAttempts{8};  ///< 1..maximumDiscoveryPeers fetch attempts.
    bool resumeOnSourceChange{true};       ///< Reuse reverified complete blocks within one download.
    std::function<void(const AttachmentTransferProgress&)> onProgress{};
    bool resumeAfterRestart{true}; ///< Retain authorized jobs on interruption or recoverable failure.
    std::size_t maximumResumableDownloads{1024}; ///< 1..4096 durable active/dormant operations.
    bool automaticResume{true}; ///< pump() resumes saved jobs once authorization and a source are ready.
    std::chrono::milliseconds automaticRetryMinimum{1000}, automaticRetryMaximum{30000};
    std::chrono::milliseconds authorizationFreshness{5000}; ///< Default authority observation lifetime.
    /// Optional trusted host readiness gate for any synchronization implementation; evaluated outside
    /// the adapter lock. Without it, a fresh authenticated authority frontier is queried automatically.
    std::function<bool(const std::string& guild)> authorizationSynchronized{};
    /// Completion of an automatically started run, outside the adapter lock. Recoverable failures
    /// remain saved and are retried with backoff. No callback from an earlier process is restored.
    std::function<void(const std::string& operationId, TransferResult)> onAutomaticResume{};
};
/// Concrete content-addressed CyPSend provider. Owns its TransferManager; only requested, authorized
/// single-file BLAKE3 offers are accepted. Engine/backends outlive this adapter; stop pump before
/// destruction. Backend/transfer callbacks only enqueue control work. Call pump() on an application worker.
class CyPSendProvider final : public IAttachmentTransferProvider {
  public:
    CyPSendProvider(Engine&, CyPSendProviderOptions);
    ~CyPSendProvider() override;
    CyPSendProvider(const CyPSendProvider&) = delete;
    CyPSendProvider& operator=(const CyPSendProvider&) = delete;
    void attach(std::shared_ptr<cytransport::ITransportBackend>);
    void addPeer(std::shared_ptr<cytransport::IPeerSession>);
    /// Copy/hash a host-selected source into the immutable cache and register its channel authorization.
    [[nodiscard]] AttachmentRef publishFile(const std::string& guild, const std::string& channel,
                                            const std::filesystem::path& source, const std::string& mime);
    /// Prefer this peer for the first attempt; discovery and failover remain enabled.
    void setSource(const std::string& attachmentId, const std::string& peerId);
    void clearSource(const std::string& attachmentId);
    /// Discover authorized connected sources and retry failures automatically. Completion runs once
    /// from pump()/shutdown(). Source changes resume verified blocks after the old writer stops.
    /// Successfully downloaded content can serve other authorized peers.
    void download(const AttachmentRef&, std::function<void(TransferResult)>) override;
    /// Suspend all active/saved operations of this attachment without discarding verified blocks.
    /// The current run completes once with "Download paused"; resumeDownload() takes a new callback.
    void pause(const std::string& attachmentId);
    /// Suspend one operation. The pause intent is committed before stopping its receive worker.
    /// Durable when resumeAfterRestart is enabled; paused jobs never restart implicitly.
    void pauseDownload(const std::string& operationId);
    /// List currently authorized dormant operations. Missing history/keys defer their availability.
    [[nodiscard]] std::vector<ResumableAttachmentDownload> resumableDownloads();
    /// Reattach a new completion callback to a saved operation after loading/synchronizing Engine.
    /// Explicitly clears a manual pause after rechecking rights. download(ref, callback) claims
    /// eligible unpaused operations only and never bypasses a paused saved operation.
    void resumeDownload(const std::string& operationId, std::function<void(TransferResult)>);
    /// Cancel active and saved downloads of this attachment, discarding their partial files.
    void cancel(const std::string& attachmentId) override;
    [[nodiscard]] std::vector<std::string> pump(std::size_t budget = 64);
    /// Wait for workers; unfinished authorized operations are retained when resumeAfterRestart is true.
    void shutdown();

  private:
    class Impl;
    std::shared_ptr<Impl> impl_;
};
} // namespace cyptchat
