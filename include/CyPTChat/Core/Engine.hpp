#pragma once
#include <CyPTChat/Core/Storage.hpp>
#include <functional>
#include <mutex>

namespace cyptchat {
/// Roots are pinned by the host, never accepted from an untrusted network genesis event.
struct EngineOptions {
    std::filesystem::path database{":memory:"};
    std::map<std::string, PublicKey> guildRoots;
    std::int64_t maximumFutureSkewMs{300000};
    HybridLogicalClock::Now now;
    std::size_t maximumCandidates{
        4096}; ///< Bound unsigned/rejected quarantine; accepted history is not capped.
    /// Optional in-process/custom authority route. The returned receipt is always verified against the pin.
    std::function<std::optional<AuthorityReceipt>(const Event&)> authorize;
};
/// Applied owner-certified control frontier; content event order/HLC do not indicate ACL freshness.
struct AuthorizationHead {
    std::uint64_t revision{};
    std::string eventId;
    bool operator==(const AuthorizationHead&) const = default;
};
/// Signed event engine with owner-certified control revisions and incremental SQLite projections.
/// Calls are thread-safe. Observers run after commit on the caller thread and may call the engine.
class Engine {
  public:
    /// Opens/creates the database, verifies persisted signatures and rebuilds views. Failures throw.
    Engine(Identity identity, EngineOptions options);
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;
    [[nodiscard]] std::string peerId() const;
    [[nodiscard]] const PublicKey& publicKey() const noexcept;
    [[nodiscard]] std::string authorityId(const std::string& guild) const;
    /// Cheap published receipt watermarks; no SQLite work, suitable for transport connection callbacks.
    [[nodiscard]] std::map<std::string, std::uint64_t> authorityOrders() const;
    [[nodiscard]] AuthorizationHead authorizationHead(const std::string& guild) const;
    /// Reserve an author sequence, tick HLC and sign. Does not ingest or publish the resulting event.
    [[nodiscard]] Event create(const std::string& guild, EventPayload payload);
    /// Verify and atomically replay a candidate. Denied/pending signed events remain quarantined.
    [[nodiscard]] IngestResult ingest(const Event&);
    /// Available on a guild owner's engine. Validate current rights, persist and return its signed decision.
    [[nodiscard]] AuthorityReceipt authorize(const Event& proposal);
    [[nodiscard]] std::optional<Event> event(const std::string& id) const;
    /// Reconstruct delegated rights at a signed logical timestamp; maximum() uses the current view.
    [[nodiscard]] PermissionsBitmask permissionsAt(const std::string& member, const std::string& guild,
                                                   const std::string& channel = {},
                                                   Hlc at = Hlc::maximum()) const;
    [[nodiscard]] bool canView(const std::string& member, const Event&) const;
    [[nodiscard]] bool canView(const std::string& member, const EventSummary&) const;
    [[nodiscard]] std::vector<EventSummary> eventSummaries(bool includeQuarantine = false) const;
    [[nodiscard]] std::map<std::string, std::string> stateDigests() const;
    /// Accepted immutable events in deterministic total order; opt into quarantine only for diagnostics.
    [[nodiscard]] std::vector<Event> events(bool includeQuarantine = false) const;
    /// Sparse inclusive sequence ranges cover confirmed accepted events; proposals are reconciled separately.
    [[nodiscard]] StateVector stateVector() const;
    /// Authorized local viewport, newest first, exclusive before cursor, 1..1000 entries.
    [[nodiscard]] std::vector<Message> history(const std::string& channel, Hlc before,
                                               std::size_t limit) const;
    [[nodiscard]] std::vector<Channel> channels(const std::string& guild) const;
    [[nodiscard]] std::optional<Channel> channel(const std::string& id) const;
    [[nodiscard]] std::optional<Message> message(const std::string& id) const;
    [[nodiscard]] HistoryPage historyPage(const std::string& channel, HistoryCursor before,
                                          std::size_t limit) const;
    [[nodiscard]] std::optional<AttachmentLocation> attachment(const std::string& id) const;
    /// Explicit owner rotation; membership/view-right removal invokes this automatically.
    [[nodiscard]] std::vector<Event> rotateChannelKey(const std::string& channel);
    /// Encode, optionally encrypt, sign and ingest; throws on denied send or unavailable key.
    [[nodiscard]] Event sendMessage(const std::string& guild, const std::string& channel,
                                    const std::string& markdown,
                                    const std::vector<AttachmentRef>& attachments = {});
    [[nodiscard]] Event editMessage(const std::string& guild, const std::string& channel,
                                    const std::string& message, const std::string& markdown,
                                    const std::vector<AttachmentRef>& attachments = {});
    /// Create a key locally only after the owner's ChannelUpsert (or epoch change) has committed.
    [[nodiscard]] ChannelKey generateChannelKey(const std::string& channel, std::uint32_t epoch);
    /// Seal an existing epoch key to a recipient and commit its signed authorization-checked share.
    [[nodiscard]] Event shareChannelKey(const std::string& guild, const std::string& channel,
                                        std::uint32_t epoch, const PublicKey& recipient);
    using Observer = std::function<void(const Event&, const IngestResult&)>;
    /// Returns an unsubscribe token. Exceptions from observers cannot roll back committed events.
    [[nodiscard]] std::uint64_t subscribe(Observer);
    void unsubscribe(std::uint64_t token);

  private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace cyptchat
