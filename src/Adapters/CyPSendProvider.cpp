#include <CyPTChat/Adapters/CyPSendProvider.hpp>
#include "FramedChannel.hpp"
#include "CacheLock.hpp"
#include "Storage/StorageImpl.hpp"
#include <CyPSend/Blake3/Blake3Hasher.hpp>
#include <CyPSend/TransferManager.hpp>
#include <algorithm>
#include <fstream>
#include <set>

namespace cyptchat {
namespace {
using detail::FramedChannel;
using detail::Json;
constexpr std::string_view AttachmentProtocol = "cyptchat/attachment/1";
std::string fileHash(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input)
        throw std::runtime_error("Cannot read attachment");
    cypsend::Blake3Hasher hash;
    std::array<std::uint8_t, 65536> buffer{};
    while (input) {
        input.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
        const auto count = input.gcount();
        if (count > 0)
            hash.update(std::span(buffer).first(static_cast<std::size_t>(count)));
    }
    if (!input.eof())
        throw std::runtime_error("Attachment read failed");
    return cypsend::toHex(hash.finalize());
}
std::string token() {
    std::array<std::uint8_t, 16> bytes{};
    secureRandom(bytes);
    return hex(bytes);
}
bool allowed(const Engine& engine, const std::string& peer, const std::string& guild,
             const std::string& channel) {
    return (engine.permissionsAt(peer, guild, channel) & permissions::VIEW_CHANNEL) != 0;
}
bool matchesReference(const cypsend::Manifest& manifest, const AttachmentRef& ref) {
    return manifest.entries.size() == 1 && manifest.entries.front().type == cypsend::EntryType::File &&
           manifest.entries.front().size == ref.size &&
           cypsend::toHex(manifest.entries.front().contentHash) == ref.blake3Hash;
}
bool validHex(const std::string& value, std::size_t bytes) {
    try {
        const auto decoded = unhex(value);
        return decoded.size() == bytes && hex(decoded) == value;
    } catch (const std::exception&) {
        return false;
    }
}
} // namespace
class CyPSendProvider::Impl : public std::enable_shared_from_this<Impl>,
                              public cytransport::ISessionObserver {
  public:
    struct Source {
        AttachmentRef ref;
        std::string guild, channel;
    };
    struct Probe {
        std::string token;
        std::shared_ptr<FramedChannel> control;
        std::optional<bool> available;
    };
    struct Pending {
        AttachmentRef ref;
        AttachmentLocation location;
        std::string peer;
        std::function<void(TransferResult)> done;
        std::chrono::steady_clock::time_point deadline;
        std::shared_ptr<cypsend::ReceiveSession> transfer;
        std::shared_ptr<cypsend::ReceiveSession> draining;
        std::shared_ptr<FramedChannel> control;
        std::uint64_t progress{};
        std::chrono::steady_clock::time_point discoveryDeadline;
        std::map<std::string, Probe> probes;
        std::set<std::string> tried;
        std::string request, lastError, staging;
        bool cacheChecked{};
        bool discardPartial{};
        std::optional<AttachmentTransferProgress> lastProgress;
        bool persistent{};
        std::string root;
        bool automatic{};
        bool paused{};
    };
    struct Checkpoint {
        std::string operation, attachment, hash, guild, channel, message, root, staging;
        std::uint64_t size{};
        std::shared_ptr<cypsend::ReceiveSession> draining{}; // Runtime handoff only; never serialized.
        bool persistent{true}, paused{};
    };
    struct Control {
        std::shared_ptr<FramedChannel> channel;
        std::chrono::steady_clock::time_point expires;
    };
    struct Retry {
        std::chrono::steady_clock::time_point due{};
        std::chrono::milliseconds delay{};
    };
    struct AuthorizationGate {
        std::string nonce, root;
        std::shared_ptr<cytransport::IPeerSession> session;
        std::shared_ptr<FramedChannel> control;
        std::optional<AuthorizationHead> observed;
        std::chrono::steady_clock::time_point due{}, deadline{}, expires{};
        std::chrono::milliseconds delay{};
    };
    struct HostAuthorization {
        AuthorizationHead head;
        bool ready{};
    };
    struct Retired {
        std::shared_ptr<cypsend::ReceiveSession> transfer;
        std::string staging;
    };
    struct Incoming {
        std::string peer;
        Json value;
        std::shared_ptr<FramedChannel> channel;
    };
    Impl(Engine& e, CyPSendProviderOptions o) : engine(e), options(std::move(o)) {
        if (options.cacheDirectory.empty() || !options.maximumConcurrentTransfers ||
            options.maximumConcurrentTransfers > 1024 || options.requestTimeout.count() <= 0 ||
            options.discoveryTimeout.count() <= 0 || !options.maximumDiscoveryPeers ||
            options.maximumDiscoveryPeers > 256 || !options.maximumSourceAttempts ||
            options.maximumSourceAttempts > options.maximumDiscoveryPeers ||
            !options.maximumResumableDownloads || options.maximumResumableDownloads > 4096 ||
            options.automaticRetryMinimum.count() <= 0 ||
            options.automaticRetryMaximum < options.automaticRetryMinimum ||
            options.automaticRetryMaximum > std::chrono::hours(24) ||
            options.authorizationFreshness.count() <= 0 ||
            options.authorizationFreshness > std::chrono::hours(24))
            throw std::invalid_argument("Invalid CyPSend provider options");
        std::filesystem::create_directories(options.cacheDirectory / "objects");
        std::filesystem::create_directories(options.cacheDirectory / "incoming");
        options.cacheDirectory = std::filesystem::weakly_canonical(options.cacheDirectory);
        for (const auto* name : {"incoming", "objects"}) {
            const auto child = options.cacheDirectory / name;
            if (std::filesystem::is_symlink(child) || std::filesystem::weakly_canonical(child) != child)
                throw std::runtime_error(
                    "Attachment cache namespaces must remain inside their cache directory");
        }
        cacheLock.emplace(options.cacheDirectory);
        cypsend::TransferConfig config;
        config.hasherFactory = cypsend::makeBlake3HasherFactory();
        config.maxBandwidthBytesPerSec = options.bandwidthBytesPerSecond;
        config.verifyFilesAfterTransfer = true;
        config.verifyPartialDataOnResume = true;
        config.keepPartialFilesOnCancel = true;
        config.offerTimeout = options.requestTimeout;
        config.conflictPolicy = cypsend::ConflictPolicy::Overwrite;
        manager = std::make_unique<cypsend::TransferManager>(config);
        const auto path = (options.cacheDirectory / "catalog.db").u8string();
        if (sqlite3_open_v2(reinterpret_cast<const char*>(path.c_str()), &catalog,
                            SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX |
                                SQLITE_OPEN_NOFOLLOW,
                            nullptr) != SQLITE_OK) {
            if (catalog)
                sqlite3_close(catalog);
            catalog = nullptr;
            throw std::runtime_error("Cannot open attachment catalog");
        }
        catalogOwner.reset(catalog);
        if (sqlite3_exec(
                catalog,
                "PRAGMA journal_mode=WAL;PRAGMA synchronous=FULL;PRAGMA busy_timeout=5000;"
                "CREATE TABLE IF NOT EXISTS cache_identity(singleton INTEGER PRIMARY KEY "
                "CHECK(singleton=1),owner TEXT NOT NULL);"
                "CREATE TABLE IF NOT EXISTS downloads(operation TEXT PRIMARY KEY,attachment TEXT NOT NULL,"
                "hash TEXT NOT NULL,size INTEGER NOT NULL CHECK(size>=0),guild TEXT NOT NULL,channel TEXT "
                "NOT NULL,"
                "message TEXT NOT NULL,root TEXT NOT NULL,staging TEXT NOT NULL UNIQUE,"
                "paused INTEGER NOT NULL DEFAULT 0 CHECK(paused IN(0,1)));"
                "CREATE TABLE IF NOT EXISTS published(id TEXT NOT NULL,hash "
                "TEXT NOT NULL,guild TEXT NOT NULL,channel TEXT NOT NULL,name TEXT NOT NULL,mime "
                "TEXT NOT NULL,size INTEGER NOT NULL,PRIMARY KEY(id,guild,channel));",
                nullptr, nullptr, nullptr) != SQLITE_OK) {
            throw std::runtime_error("Cannot initialize attachment catalog");
        }
        migrateCatalog();
        loadCheckpoints();
        detail::Statement rows(catalog, "SELECT id,hash,guild,channel,name,mime,size FROM published");
        while (rows.step()) {
            AttachmentRef ref{rows.text(0),
                              rows.text(1),
                              rows.text(4),
                              rows.text(5),
                              static_cast<std::uint64_t>(rows.integer(6)),
                              {}};
            sources[ref.id].push_back({ref, rows.text(2), rows.text(3)});
        }
    }
    ~Impl() = default;
    void migrateCatalog() {
        const auto ownerName = "CyPTChat/attachments-cache/2/" + engine.peerId();
        {
            detail::Statement version(catalog, "PRAGMA user_version");
            (void)version.step();
            if (version.integer(0) > 2)
                throw std::runtime_error("Unsupported attachment cache schema version");
        }
        {
            detail::Statement owner(catalog, "SELECT owner FROM cache_identity WHERE singleton=1");
            if (owner.step() && owner.text(0) != engine.peerId() && owner.text(0) != ownerName)
                throw std::runtime_error("Attachment cache belongs to another identity or schema version");
        }
        if (sqlite3_exec(catalog, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr) != SQLITE_OK)
            throw std::runtime_error("Cannot begin attachment cache migration");
        try {
            bool pausedColumn = false;
            {
                detail::Statement columns(catalog, "PRAGMA table_info(downloads)");
                while (columns.step())
                    pausedColumn = pausedColumn || columns.text(1) == "paused";
            }
            if (!pausedColumn && sqlite3_exec(catalog,
                                              "ALTER TABLE downloads ADD COLUMN paused INTEGER NOT NULL "
                                              "DEFAULT 0 CHECK(paused IN(0,1))",
                                              nullptr, nullptr, nullptr) != SQLITE_OK)
                throw std::runtime_error("Cannot migrate attachment pause state");
            {
                detail::Statement owner(catalog, "INSERT INTO cache_identity VALUES(1,?) ON "
                                                 "CONFLICT(singleton) DO UPDATE SET owner=excluded.owner");
                owner.bind(1, ownerName);
                (void)owner.step();
            }
            // The versioned owner marker also makes pre-pause readers fail closed at their identity
            // check, rather than silently auto-resuming a paused job after a binary downgrade.
            if (sqlite3_exec(catalog, "PRAGMA user_version=2;COMMIT", nullptr, nullptr, nullptr) != SQLITE_OK)
                throw std::runtime_error("Cannot commit attachment cache migration");
        } catch (...) {
            (void)sqlite3_exec(catalog, "ROLLBACK", nullptr, nullptr, nullptr);
            throw;
        }
    }
    enum class CheckpointState { Ready, Waiting, Invalid };
    CheckpointState resolve(const Checkpoint& record, AttachmentLocation* result = nullptr) const {
        if (!safeStage(record.staging))
            return CheckpointState::Invalid;
        const auto root = engine.authorityId(record.guild);
        if (root.empty())
            return CheckpointState::Waiting;
        if (root != record.root)
            return CheckpointState::Invalid;
        const auto anchor = engine.event(record.message);
        if (!anchor || !anchor->authority)
            return CheckpointState::Waiting;
        if (!anchor->authority->approved || anchor->guildId != record.guild ||
            anchor->channelId() != record.channel || !std::holds_alternative<MsgCreate>(anchor->payload))
            return CheckpointState::Invalid;
        if (!allowed(engine, engine.peerId(), record.guild, record.channel))
            return CheckpointState::Invalid;
        const auto channelView = engine.channel(record.channel);
        const auto message = engine.message(record.message);
        if (!channelView || !message || message->locked)
            return CheckpointState::Waiting;
        if (channelView->guildId != record.guild || message->channelId != record.channel || message->deleted)
            return CheckpointState::Invalid;
        for (const auto& ref : message->attachments)
            if (ref.id == record.attachment && ref.blake3Hash == record.hash && ref.size == record.size) {
                if (result)
                    *result = {record.guild, record.channel, record.message, ref};
                return CheckpointState::Ready;
            }
        return CheckpointState::Invalid;
    }
    void eraseCheckpoint(const std::string& operation) {
        detail::Statement remove(catalog, "DELETE FROM downloads WHERE operation=?");
        remove.bind(1, operation);
        (void)remove.step();
        saved.erase(operation);
        retries.erase(operation);
    }
    void pruneSaved() {
        std::vector<Checkpoint> remove;
        for (const auto& [id, checkpoint] : saved) {
            (void)id;
            if (resolve(checkpoint) == CheckpointState::Invalid || (stopped && !checkpoint.persistent))
                remove.push_back(checkpoint);
        }
        for (const auto& checkpoint : remove) {
            eraseCheckpoint(checkpoint.operation);
            if (checkpoint.draining && !checkpoint.draining->waitUntilFinished(std::chrono::milliseconds(0)))
                retired.push_back({checkpoint.draining, checkpoint.staging});
            else
                cleanup(checkpoint.staging);
        }
        checkpointsDirty = false;
    }
    void loadCheckpoints() {
        {
            detail::Statement count(catalog, "SELECT count(*) FROM downloads");
            (void)count.step();
            if (count.integer(0) > 4096)
                throw std::runtime_error("Attachment resume catalog exceeds the hard record limit");
        }
        std::vector<Checkpoint> invalid;
        {
            detail::Statement rows(
                catalog,
                "SELECT "
                "operation,attachment,hash,size,guild,channel,message,root,staging,paused,typeof(paused) "
                "FROM downloads ORDER BY operation");
            while (rows.step()) {
                Checkpoint record{rows.text(0), rows.text(1), rows.text(2),
                                  rows.text(4), rows.text(5), rows.text(6),
                                  rows.text(7), rows.text(8), static_cast<std::uint64_t>(rows.integer(3))};
                record.paused = rows.integer(9) == 1;
                if (!options.resumeAfterRestart || !validHex(record.operation, 16) ||
                    !validHex(record.staging, 16) || !validHex(record.hash, 32) ||
                    !validHex(record.root, 32) || !validHex(record.message, 32) || rows.integer(3) < 0 ||
                    rows.text(10) != "integer" || (rows.integer(9) != 0 && rows.integer(9) != 1) ||
                    record.attachment.empty() || record.attachment.size() > 256 || record.guild.empty() ||
                    record.guild.size() > 4096 || record.channel.empty() || record.channel.size() > 4096)
                    invalid.push_back(std::move(record));
                else
                    saved.emplace(record.operation, std::move(record));
            }
        }
        for (const auto& record : invalid) {
            eraseCheckpoint(record.operation);
            cleanup(record.staging);
        }
        pruneSaved();
        if (saved.size() > options.maximumResumableDownloads)
            throw std::runtime_error("Increase maximumResumableDownloads to reopen this attachment cache");
        std::set<std::string> owned;
        for (const auto& [id, record] : saved) {
            (void)id;
            owned.insert(record.staging);
        }
        // Unreferenced operation directories include tails left after a crash during terminal cleanup.
        for (const auto& entry : std::filesystem::directory_iterator(options.cacheDirectory / "incoming")) {
            const auto stage = entry.path().filename().string();
            if (validHex(stage, 16) && !owned.contains(stage))
                cleanup(stage);
        }
    }
    Checkpoint checkpointFor(const std::string& id, const Pending& p) const {
        Checkpoint checkpoint{id,
                              p.ref.id,
                              p.ref.blake3Hash,
                              p.location.guildId,
                              p.location.channelId,
                              p.location.messageId,
                              p.root,
                              p.staging,
                              p.ref.size};
        checkpoint.persistent = p.persistent;
        checkpoint.paused = p.paused;
        return checkpoint;
    }
    void saveCheckpoint(const std::string& id, const Pending& p) {
        if (p.ref.size > static_cast<std::uint64_t>(INT64_MAX))
            throw std::invalid_argument("Attachment size exceeds checkpoint range");
        detail::Statement count(catalog, "SELECT count(*) FROM downloads");
        (void)count.step();
        if (count.integer(0) >= static_cast<std::int64_t>(options.maximumResumableDownloads))
            throw std::runtime_error("Attachment resume catalog capacity reached");
        detail::Statement insert(
            catalog,
            "INSERT INTO downloads(operation,attachment,hash,size,guild,channel,message,root,staging,paused) "
            "VALUES(?,?,?,?,?,?,?,?,?,?)");
        insert.bind(1, id);
        insert.bind(2, p.ref.id);
        insert.bind(3, p.ref.blake3Hash);
        insert.bind(4, static_cast<std::int64_t>(p.ref.size));
        insert.bind(5, p.location.guildId);
        insert.bind(6, p.location.channelId);
        insert.bind(7, p.location.messageId);
        insert.bind(8, p.root);
        insert.bind(9, p.staging);
        insert.bind(10, static_cast<std::int64_t>(p.paused));
        (void)insert.step(); // FULL/WAL commit precedes any receive worker/file creation.
    }
    void enqueueSaved(const Checkpoint& checkpoint, const AttachmentLocation& location,
                      std::function<void(TransferResult)> callback) {
        Pending p;
        p.ref = location.attachment;
        p.location = location;
        p.done = std::move(callback);
        p.staging = checkpoint.staging;
        p.draining = checkpoint.draining;
        p.root = checkpoint.root;
        p.persistent = checkpoint.persistent;
        p.paused = checkpoint.paused;
        pending.emplace(checkpoint.operation, std::move(p));
        saved.erase(checkpoint.operation);
    }
    void setPaused(const std::string& operation, bool paused, bool persistent) {
        if (!persistent)
            return;
        detail::Statement update(catalog, "UPDATE downloads SET paused=? WHERE operation=?");
        update.bind(1, static_cast<std::int64_t>(paused));
        update.bind(2, operation);
        (void)update.step();
        if (sqlite3_changes(catalog) != 1)
            throw std::runtime_error("Cannot persist attachment pause state");
    }
    bool pauseOperation(const std::string& operation) {
        const auto active = pending.find(operation);
        if (active != pending.end()) {
            auto& p = active->second;
            const auto manifest = p.transfer ? p.transfer->manifest() : nullptr;
            if (p.discardPartial || (manifest && !matchesReference(*manifest, p.ref)) ||
                resolve(checkpointFor(operation, p)) == CheckpointState::Invalid) {
                finish(operation, {false, {}, "Attachment is unavailable or unauthorized"});
                return false;
            }
            // Commit the user's intent before cancellation, including when the receive worker is
            // still flushing its last complete blocks. Recovery must never race into an auto-start.
            setPaused(operation, true, p.persistent);
            p.paused = true;
            retries.erase(operation);
            finish(operation, {false, {}, "Download paused"}, true);
            return true;
        }
        const auto dormant = saved.find(operation);
        if (dormant == saved.end())
            return false;
        setPaused(operation, true, dormant->second.persistent);
        dormant->second.paused = true;
        retries.erase(operation);
        return true;
    }
    void retryLater(const std::string& id) {
        auto& retry = retries[id];
        if (!retry.delay.count())
            retry.delay = options.automaticRetryMinimum;
        retry.due = std::chrono::steady_clock::now() + retry.delay;
        retry.delay = retry.delay >= options.automaticRetryMaximum / 2
                          ? options.automaticRetryMaximum
                          : std::min(retry.delay * 2, options.automaticRetryMaximum);
    }
    void wakeGuild(const std::string& guild) {
        for (const auto& [id, checkpoint] : saved)
            if (checkpoint.guild == guild)
                if (auto retry = retries.find(id); retry != retries.end())
                    retry->second.due = {};
    }
    bool authorizationReady(const std::string& guild) const {
        const auto current = engine.authorizationHead(guild);
        if (!current.revision || current.eventId.empty())
            return false;
        if (engine.authorityId(guild) == engine.peerId())
            return true;
        if (options.authorizationSynchronized) {
            const auto host = hostAuthorization.find(guild);
            return host != hostAuthorization.end() && host->second.ready && host->second.head == current;
        }
        const auto gate = gates.find(guild);
        return gate != gates.end() && gate->second.session && gate->second.session->isConnected() &&
               gate->second.root == engine.authorityId(guild) && gate->second.observed == current &&
               std::chrono::steady_clock::now() < gate->second.expires;
    }
    bool refreshAuthorization(const std::string& guild) {
        if (options.authorizationSynchronized || engine.authorityId(guild) == engine.peerId())
            return false;
        auto& gate = gates[guild];
        const auto root = engine.authorityId(guild);
        const auto peer = peers.find(root);
        const auto now = std::chrono::steady_clock::now();
        if (root.empty() || peer == peers.end() || !peer->second->isConnected()) {
            if (gate.control)
                gate.control->close();
            gate = {};
            return false;
        }
        if (gate.root != root || gate.session != peer->second) {
            if (gate.control)
                gate.control->close();
            gate = {};
            gate.root = root;
            gate.session = peer->second;
        }
        if (!gate.nonce.empty()) {
            if (now < gate.deadline && gate.control && gate.control->open())
                return false;
            if (gate.control)
                gate.control->close();
            gate.nonce.clear();
            gate.delay = gate.delay.count() ? std::min(gate.delay * 2, options.automaticRetryMaximum)
                                            : options.automaticRetryMinimum;
            gate.due = now + gate.delay;
        }
        if (now < gate.due)
            return false;
        try {
            const auto stream =
                peer->second->openStream(AttachmentProtocol, cytransport::StreamPriority::Normal);
            if (!stream)
                throw std::runtime_error("Authorization query stream unavailable");
            if (gate.control)
                gate.control->close();
            gate.control = channel(peer->second, stream.value());
            gate.nonce = token();
            gate.deadline = now + options.discoveryTimeout;
            gate.control->send(Json::array({4, gate.nonce, guild}));
        } catch (const std::exception&) {
            gate.nonce.clear();
            gate.due = now + options.automaticRetryMinimum;
        }
        return true;
    }
    void prepareAutomatic(std::size_t budget) {
        if (!options.automaticResume)
            return;
        std::set<std::string> guilds;
        for (const auto& [id, checkpoint] : saved) {
            (void)id;
            if (!checkpoint.paused)
                guilds.insert(checkpoint.guild);
        }
        for (const auto& [id, p] : pending) {
            (void)id;
            if (p.automatic)
                guilds.insert(p.location.guildId);
        }
        for (auto it = gates.begin(); it != gates.end();) {
            if (!guilds.contains(it->first)) {
                if (it->second.control)
                    it->second.control->close();
                it = gates.erase(it);
            } else
                ++it;
        }
        std::size_t queries = 0;
        for (const auto& guild : guilds) {
            if (queries >= budget)
                break;
            if (refreshAuthorization(guild))
                ++queries;
        }
        std::vector<std::string> start;
        const auto now = std::chrono::steady_clock::now();
        for (const auto& [id, checkpoint] : saved) {
            if (checkpoint.paused)
                continue;
            if (start.size() + pending.size() >= options.maximumConcurrentTransfers || start.size() >= budget)
                break;
            const auto retry = retries.find(id);
            if ((retry != retries.end() && now < retry->second.due) || !authorizationReady(checkpoint.guild))
                continue;
            AttachmentLocation location;
            if (resolve(checkpoint, &location) != CheckpointState::Ready)
                continue;
            Pending candidate;
            candidate.location = location;
            bool source = false;
            for (const auto& [peer, session] : peers) {
                (void)session;
                if (eligible(candidate, peer)) {
                    source = true;
                    break;
                }
            }
            const auto cached = options.cacheDirectory / "objects" / checkpoint.hash;
            std::error_code error;
            const bool local = std::filesystem::is_regular_file(cached, error) &&
                               !std::filesystem::is_symlink(cached, error);
            if (source || local)
                start.push_back(id);
        }
        std::weak_ptr<Impl> weak = shared_from_this();
        for (const auto& id : start) {
            const auto it = saved.find(id);
            if (it == saved.end())
                continue;
            AttachmentLocation location;
            if (resolve(it->second, &location) != CheckpointState::Ready ||
                !authorizationReady(it->second.guild))
                continue;
            enqueueSaved(it->second, location, [weak, id](TransferResult result) {
                if (auto self = weak.lock())
                    if (self->options.onAutomaticResume)
                        self->options.onAutomaticResume(id, std::move(result));
            });
            pending.at(id).automatic = true;
        }
    }
    void initialize() {
        std::weak_ptr<Impl> weak = shared_from_this();
        observer = engine.subscribe([weak](const Event& event, const IngestResult& result) {
            if (result.status == EventStatus::Accepted)
                if (auto self = weak.lock()) {
                    std::lock_guard lock(self->mutex);
                    if (self->stopped)
                        return;
                    if (event.isControl() || std::holds_alternative<MsgEdit>(event.payload) ||
                        std::holds_alternative<MsgDelete>(event.payload))
                        self->checkpointsDirty = true;
                    else
                        for (const auto& [id, checkpoint] : self->saved) {
                            (void)id;
                            if (checkpoint.message == event.id)
                                self->checkpointsDirty = true;
                        }
                    if (!event.isControl())
                        return;
                    if (auto gate = self->gates.find(event.guildId); gate != self->gates.end())
                        gate->second.due = {};
                    self->wakeGuild(event.guildId);
                    for (auto& [id, p] : self->pending) {
                        (void)id;
                        if ((!allowed(self->engine, self->engine.peerId(), p.location.guildId,
                                      p.location.channelId) ||
                             !allowed(self->engine, p.peer, p.location.guildId, p.location.channelId)) &&
                            p.transfer)
                            p.transfer->cancel();
                    }
                    for (auto& s : self->sending)
                        if (!allowed(self->engine, s.peer, s.guild, s.channel) ||
                            !allowed(self->engine, self->engine.peerId(), s.guild, s.channel))
                            s.transfer->cancel();
                }
        });
        manager->setOnIncomingOffer([weak](const auto& offer, const auto& session) noexcept {
            if (auto self = weak.lock()) {
                try {
                    std::lock_guard lock(self->mutex);
                    if (self->offers.size() >= self->options.maximumConcurrentTransfers) {
                        session->reject("Offer queue full");
                        return;
                    }
                    self->offers.push_back({offer, session});
                } catch (...) {
                    session->reject("Invalid attachment offer");
                }
            } else
                session->reject("Provider stopped");
        });
    }
    void onSessionOpened(const std::shared_ptr<cytransport::IPeerSession>& session) override {
        std::lock_guard lock(mutex);
        if (!stopped && session->isConnected())
            if (auto it = peers.find(session->remotePeerId().toHex());
                it == peers.end() || it->second != session) {
                peers[session->remotePeerId().toHex()] = session;
                for (auto& [id, retry] : retries) {
                    (void)id;
                    retry.due = {};
                }
            }
    }
    void onSessionClosed(const std::shared_ptr<cytransport::IPeerSession>& session,
                         cytransport::TransportError) override {
        std::lock_guard lock(mutex);
        const auto it = peers.find(session->remotePeerId().toHex());
        if (it != peers.end() && it->second == session)
            peers.erase(it);
    }
    std::shared_ptr<FramedChannel> channel(const std::shared_ptr<cytransport::IPeerSession>& peer,
                                           const std::shared_ptr<cytransport::IStream>& stream) {
        {
            std::lock_guard lock(mutex);
            std::erase_if(channels, [](const auto& c) { return !c.channel->open(); });
            if (stopped || channels.size() >= 512) {
                stream->abort();
                throw std::runtime_error("Attachment control capacity reached");
            }
        }
        std::weak_ptr<Impl> weak = shared_from_this();
        auto holder = std::make_shared<std::weak_ptr<FramedChannel>>();
        auto result = FramedChannel::create(
            stream,
            [weak, holder, id = peer->remotePeerId().toHex()](const Json& request) {
                if (auto self = weak.lock()) {
                    std::lock_guard lock(self->mutex);
                    if (self->requests.size() >= 256)
                        throw std::runtime_error("Attachment request queue full");
                    if (auto c = holder->lock())
                        self->requests.push_back({id, request, c});
                }
            },
            [weak](std::string error) {
                if (auto self = weak.lock()) {
                    std::lock_guard lock(self->mutex);
                    self->errors.push_back(std::move(error));
                }
            });
        *holder = result;
        std::lock_guard lock(mutex);
        channels.push_back({result, std::chrono::steady_clock::now() +
                                        std::max(options.requestTimeout, options.discoveryTimeout)});
        return result;
    }
    void remember(const AttachmentRef& ref, const std::string& guild, const std::string& channelId) {
        detail::Statement stored(catalog, "INSERT OR REPLACE INTO published VALUES(?,?,?,?,?,?,?)");
        stored.bind(1, ref.id);
        stored.bind(2, ref.blake3Hash);
        stored.bind(3, guild);
        stored.bind(4, channelId);
        stored.bind(5, ref.name);
        stored.bind(6, ref.mime);
        stored.bind(7, static_cast<std::int64_t>(ref.size));
        (void)stored.step();
        auto& entries = sources[ref.id];
        std::erase_if(entries, [&](const auto& s) { return s.guild == guild && s.channel == channelId; });
        entries.push_back({ref, guild, channelId});
    }
    bool eligible(const Pending& p, const std::string& peer) const {
        const auto it = peers.find(peer);
        return it != peers.end() && it->second->isConnected() &&
               allowed(engine, peer, p.location.guildId, p.location.channelId);
    }
    bool safeStage(const std::string& stage) const noexcept {
        try {
            if (!validHex(stage, 16))
                return false;
            const auto parent = options.cacheDirectory / "incoming";
            if (std::filesystem::is_symlink(parent) || std::filesystem::weakly_canonical(parent) != parent ||
                std::filesystem::is_symlink(parent / stage))
                return false;
            const auto target = std::filesystem::weakly_canonical(parent / stage);
            return target.parent_path() == parent && target.filename() == stage;
        } catch (...) {
            return false;
        }
    }
    void cleanup(const std::string& requestId) noexcept {
        try {
            // Only this provider's random staging namespace may be recursively removed. Resolve
            // the target first; never follow a substituted symlink outside the incoming directory.
            if (!safeStage(requestId))
                return;
            const auto parent = std::filesystem::weakly_canonical(options.cacheDirectory / "incoming");
            const auto target = std::filesystem::weakly_canonical(parent / requestId);
            if (target.parent_path() != parent || target.filename() != requestId ||
                std::filesystem::is_symlink(parent / requestId))
                return;
            std::error_code ec;
            std::filesystem::remove_all(target, ec);
        } catch (...) {
        }
    }
    void releaseAttempt(Pending& p) {
        if (!p.peer.empty())
            p.discoveryDeadline =
                std::max(p.discoveryDeadline, std::chrono::steady_clock::now() + options.discoveryTimeout);
        if (p.control)
            p.control->close();
        p.control.reset();
        if (p.transfer) {
            p.transfer->cancel();
            p.draining = std::move(p.transfer);
        }
        p.peer.clear();
        p.request.clear();
        p.progress = 0;
    }
    void finish(const std::string& request, TransferResult result, bool retain = false) {
        auto it = pending.find(request);
        if (it == pending.end())
            return;
        // Do not consume a callback if a durable cancellation/removal cannot be committed.
        if (!retain && it->second.persistent)
            eraseCheckpoint(request);
        auto callback = std::move(it->second.done);
        releaseAttempt(it->second);
        if (!retain) {
            retired.push_back({std::move(it->second.draining), it->second.staging});
        } else if (!stopped) {
            auto checkpoint = checkpointFor(request, it->second);
            checkpoint.draining = std::move(it->second.draining);
            saved.emplace(request, std::move(checkpoint));
            if (!it->second.paused)
                retryLater(request);
        }
        for (const auto& [peer, probe] : it->second.probes) {
            (void)peer;
            if (probe.control)
                probe.control->close();
        }
        pending.erase(it);
        completions.push_back({std::move(callback), std::move(result)});
    }
    bool canRetain(const std::string& id, const Pending& p) const {
        const auto manifest = p.transfer ? p.transfer->manifest() : nullptr;
        return p.persistent && !p.discardPartial && (!manifest || matchesReference(*manifest, p.ref)) &&
               resolve(checkpointFor(id, p)) == CheckpointState::Ready;
    }
    void discover(Pending& p) {
        if (p.discoveryDeadline == std::chrono::steady_clock::time_point{})
            p.discoveryDeadline = std::chrono::steady_clock::now() + options.discoveryTimeout;
        if (std::chrono::steady_clock::now() >= p.discoveryDeadline)
            return;
        for (const auto& [peerId, peer] : peers) {
            if (p.probes.size() >= options.maximumDiscoveryPeers)
                break;
            if (p.probes.contains(peerId) || p.tried.contains(peerId) || !eligible(p, peerId))
                continue;
            Probe probe{token(), {}, {}};
            try {
                const auto stream =
                    peer->openStream(AttachmentProtocol, cytransport::StreamPriority::Background);
                if (!stream)
                    throw std::runtime_error("Attachment discovery stream failed");
                probe.control = channel(peer, stream.value());
                probe.control->send(Json::array({2, probe.token, p.ref.id, p.ref.blake3Hash, p.ref.size}));
            } catch (const std::exception&) {
                // Remember the probe even on failure: a broken backend must not cause an open-stream
                // loop on every pump. An unanswered peer can get one bounded legacy fetch later.
                if (probe.control)
                    probe.control->close();
                probe.control.reset();
            }
            p.probes.emplace(peerId, std::move(probe));
        }
    }
    void start(Pending& p, const std::string& peerId) {
        p.tried.insert(peerId);
        p.peer = peerId;
        p.request = token(); // Every attempt has a fresh nonce; late replies cannot affect a retry.
        p.deadline = std::chrono::steady_clock::now() + options.discoveryTimeout;
        try {
            const auto stream =
                peers.at(peerId)->openStream(AttachmentProtocol, cytransport::StreamPriority::Background);
            if (!stream)
                throw std::runtime_error("Attachment source disconnected");
            p.control = channel(peers.at(peerId), stream.value());
            p.control->send(Json::array({0, p.request, p.ref.id, p.ref.blake3Hash, p.ref.size}));
        } catch (const std::exception& e) {
            p.lastError = e.what();
            releaseAttempt(p);
        }
    }
    std::optional<Source> source(const std::string& id, const std::string& hash, std::uint64_t size,
                                 const std::string& peer) {
        const auto found = sources.find(id);
        if (found != sources.end())
            for (const auto& s : found->second)
                if (s.ref.blake3Hash == hash && s.ref.size == size &&
                    allowed(engine, peer, s.guild, s.channel) &&
                    allowed(engine, engine.peerId(), s.guild, s.channel))
                    return s;
        // A signed visible reference also authorizes serving a previously verified cached copy.
        const auto location = engine.attachment(id);
        if (location && location->attachment.blake3Hash == hash && location->attachment.size == size &&
            allowed(engine, peer, location->guildId, location->channelId) &&
            allowed(engine, engine.peerId(), location->guildId, location->channelId))
            return Source{location->attachment, location->guildId, location->channelId};
        return {};
    }
    void request(const Incoming& incoming) {
        const auto& j = incoming.value;
        const auto kind = j.at(0).get<unsigned>();
        if ((kind == 0 || kind == 2 || kind == 4) && !incoming.channel->open())
            return; // The requester already cancelled or moved on to another attempt.
        if (kind == 4) {
            if (j.size() != 3 || !validHex(detail::text(j.at(1), 32), 16))
                throw std::invalid_argument("Authorization query shape");
            const auto guild = detail::text(j.at(2), 4096);
            AuthorizationHead head;
            if (engine.authorityId(guild) == engine.peerId()) {
                const auto current = engine.authorizationHead(guild);
                const auto event =
                    current.eventId.empty() ? std::optional<Event>{} : engine.event(current.eventId);
                if (event && engine.canView(incoming.peer, *event))
                    head = current;
            }
            incoming.channel->send(Json::array({5, j.at(1), guild, head.revision, head.eventId}));
            return;
        }
        if (kind == 5) {
            if (j.size() != 5)
                throw std::invalid_argument("Authorization frontier shape");
            const auto nonce = detail::text(j.at(1), 32), guild = detail::text(j.at(2), 4096);
            const auto it = gates.find(guild);
            if (it == gates.end())
                return;
            auto& gate = it->second;
            const auto now = std::chrono::steady_clock::now();
            if (nonce != gate.nonce || gate.nonce.empty() || incoming.peer != gate.root ||
                incoming.channel != gate.control || !gate.session || !gate.session->isConnected() ||
                now > gate.deadline)
                return;
            const auto revision = j.at(3).get<std::uint64_t>();
            const auto head = detail::text(j.at(4), 64);
            if ((revision && !validHex(head, 32)) || (!revision && !head.empty()))
                throw std::invalid_argument("Authorization frontier identity");
            const bool wasReady = authorizationReady(guild);
            gate.nonce.clear();
            gate.control->close();
            if (revision) {
                gate.observed = AuthorizationHead{revision, head};
                gate.expires = now + options.authorizationFreshness;
                gate.due = now + std::max(std::chrono::milliseconds(1), options.authorizationFreshness / 2);
                gate.delay = options.automaticRetryMinimum;
            } else {
                gate.observed.reset();
                gate.expires = {};
                gate.delay = gate.delay.count() ? std::min(gate.delay * 2, options.automaticRetryMaximum)
                                                : options.automaticRetryMinimum;
                gate.due = now + gate.delay;
            }
            if (!wasReady && authorizationReady(guild))
                wakeGuild(guild);
            return;
        }
        if (kind == 1) {
            if (j.size() != 3)
                throw std::invalid_argument("Attachment error shape");
            const auto id = detail::text(j.at(1), 32);
            for (auto& [operation, p] : pending) {
                (void)operation;
                if (p.request == id && p.peer == incoming.peer && p.control == incoming.channel) {
                    p.lastError = detail::text(j.at(2), 1024);
                    releaseAttempt(p);
                    break;
                }
            }
            return;
        }
        if (kind == 3) {
            if (j.size() != 3 || !j.at(2).is_boolean())
                throw std::invalid_argument("Attachment availability shape");
            const auto id = detail::text(j.at(1), 32);
            for (auto& [operation, p] : pending) {
                (void)operation;
                const auto it = p.probes.find(incoming.peer);
                if (it != p.probes.end() && it->second.token == id &&
                    it->second.control == incoming.channel && !it->second.available.has_value()) {
                    it->second.available = j.at(2).get<bool>();
                    it->second.control->close();
                    break;
                }
            }
            return;
        }
        if ((kind != 0 && kind != 2) || j.size() != 5)
            throw std::invalid_argument("Attachment request shape");
        const auto requestId = detail::text(j.at(1), 32), id = detail::text(j.at(2), 256),
                   hash = detail::text(j.at(3), 64);
        const auto size = j.at(4).get<std::uint64_t>();
        if (unhex(requestId).size() != 16 || unhex(hash).size() != 32)
            throw std::invalid_argument("Attachment request identity");
        auto refuse = [&](const std::string& why) {
            incoming.channel->send(Json::array({1, requestId, why}));
        };
        if (kind == 0 && sending.size() >= options.maximumConcurrentTransfers) {
            refuse("Transfer capacity reached");
            return;
        }
        const auto selected = source(id, hash, size, incoming.peer);
        const auto file = options.cacheDirectory / "objects" / hash;
        bool available = false;
        if (selected && peers.contains(incoming.peer) && peers.at(incoming.peer)->isConnected())
            try {
                available = std::filesystem::is_regular_file(file) && !std::filesystem::is_symlink(file) &&
                            std::filesystem::file_size(file) == size && fileHash(file) == hash;
            } catch (const std::exception&) {
            }
        if (available)
            available = allowed(engine, incoming.peer, selected->guild, selected->channel) &&
                        allowed(engine, engine.peerId(), selected->guild, selected->channel);
        if (kind == 2) {
            incoming.channel->send(Json::array({3, requestId, available}));
            return;
        }
        if (!available) {
            refuse("Attachment source unavailable or access denied");
            return;
        }
        auto transfer = manager->send(peers.at(incoming.peer),
                                      cypsend::SendRequest{{file}, "cyptchat/" + requestId + "/" + hash});
        sending.push_back({transfer, selected->guild, selected->channel, incoming.peer});
    }
    void offer(const cypsend::TransferOffer& offer, const std::shared_ptr<cypsend::ReceiveSession>& session) {
        if (!offer.name.starts_with("cyptchat/") || offer.name.size() != 9 + 32 + 1 + 64) {
            session->reject("Unsolicited attachment offer");
            return;
        }
        const auto request = offer.name.substr(9, 32);
        auto it = std::find_if(pending.begin(), pending.end(),
                               [&](const auto& entry) { return entry.second.request == request; });
        if (it == pending.end() || it->second.transfer || it->second.draining ||
            it->second.peer != offer.senderFingerprint.toHex() ||
            offer.name.substr(42) != it->second.ref.blake3Hash || offer.isDirectory || offer.fileCount != 1 ||
            offer.totalBytes != it->second.ref.size || offer.hashAlgorithm != "blake3") {
            session->reject("Attachment offer does not match request");
            return;
        }
        if (!allowed(engine, engine.peerId(), it->second.location.guildId, it->second.location.channelId) ||
            !eligible(it->second, it->second.peer)) {
            session->reject("Access revoked");
            return;
        }
        if (it->second.automatic && !authorizationReady(it->second.location.guildId)) {
            session->reject("Authorization synchronization is pending");
            return;
        }
        if (!safeStage(it->second.staging)) {
            session->reject("Unsafe attachment staging directory");
            finish(it->first, {false, {}, "Attachment staging directory left the cache namespace"});
            return;
        }
        it->second.transfer = session;
        it->second.deadline = std::chrono::steady_clock::now() + options.requestTimeout;
        session->accept(options.cacheDirectory / "incoming" / it->second.staging);
    }
    void stop() {
        engine.unsubscribe(observer);
        std::vector<std::shared_ptr<cytransport::ITransportBackend>> backendsCopy;
        {
            std::lock_guard lock(mutex);
            if (stopped)
                return;
            stopped = true;
            backendsCopy = backends;
            for (auto& [id, p] : pending) {
                (void)id;
                if (p.transfer)
                    p.transfer->cancel();
            }
            for (auto& c : channels)
                c.channel->close();
        }
        for (const auto& b : backendsCopy) {
            b->unregisterProtocolHandler(AttachmentProtocol);
            manager->detach(b);
        }
        manager->shutdown();
        std::vector<std::pair<std::function<void(TransferResult)>, TransferResult>> done;
        {
            std::lock_guard lock(mutex);
            pruneSaved();
            while (!pending.empty()) {
                const auto& [id, p] = *pending.begin();
                const bool retain = canRetain(id, p);
                finish(
                    id,
                    {false, {}, retain ? "Provider stopped; download saved for restart" : "Provider stopped"},
                    retain);
            }
            for (const auto& r : retired)
                cleanup(r.staging);
            retired.clear();
            catalogOwner.reset();
            catalog = nullptr;
            cacheLock.reset();
            done.swap(completions);
        }
        for (auto& [callback, result] : done)
            try {
                callback(std::move(result));
            } catch (...) {
            }
    }
    struct Sending {
        std::shared_ptr<cypsend::SendSession> transfer;
        std::string guild, channel, peer;
    };
    Engine& engine;
    CyPSendProviderOptions options;
    std::optional<detail::CacheLock> cacheLock;
    std::unique_ptr<cypsend::TransferManager> manager;
    std::recursive_mutex mutex;
    bool stopped{};
    sqlite3* catalog{};
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> catalogOwner{nullptr, &sqlite3_close};
    bool checkpointsDirty{true};
    std::uint64_t observer{};
    std::vector<std::shared_ptr<cytransport::ITransportBackend>> backends;
    std::map<std::string, std::shared_ptr<cytransport::IPeerSession>> peers;
    std::map<std::string, std::vector<Source>> sources;
    std::map<std::string, std::string> preferred;
    std::map<std::string, Pending> pending;
    std::map<std::string, Checkpoint> saved;
    std::map<std::string, Retry> retries;
    std::map<std::string, AuthorizationGate> gates;
    std::map<std::string, HostAuthorization> hostAuthorization;
    std::vector<Sending> sending;
    std::vector<Control> channels;
    std::vector<Retired> retired;
    std::deque<Incoming> requests;
    std::deque<std::pair<cypsend::TransferOffer, std::shared_ptr<cypsend::ReceiveSession>>> offers;
    std::vector<std::string> errors;
    std::vector<std::pair<std::function<void(TransferResult)>, TransferResult>> completions;
};
CyPSendProvider::CyPSendProvider(Engine& engine, CyPSendProviderOptions options)
    : impl_(std::make_shared<Impl>(engine, std::move(options))) {
    impl_->initialize();
}
CyPSendProvider::~CyPSendProvider() {
    try {
        shutdown();
    } catch (...) { /* RAII still closes the database, workers and cache lock. */
    }
}
void CyPSendProvider::attach(std::shared_ptr<cytransport::ITransportBackend> backend) {
    if (!backend || backend->localPeerId().toHex() != impl_->engine.peerId())
        throw std::invalid_argument("Attachment backend identity mismatch");
    std::weak_ptr<Impl> weak = impl_;
    auto result = backend->registerProtocolHandler(AttachmentProtocol,
                                                   [weak](const auto& session, const auto& stream) noexcept {
                                                       if (auto self = weak.lock())
                                                           try {
                                                               (void)self->channel(session, stream);
                                                               self->onSessionOpened(session);
                                                           } catch (...) {
                                                               stream->abort();
                                                           }
                                                       else
                                                           stream->close();
                                                   });
    if (!result)
        throw std::runtime_error("Attachment protocol already registered");
    const auto status = impl_->manager->attach(backend);
    if (!status) {
        backend->unregisterProtocolHandler(AttachmentProtocol);
        throw std::runtime_error("CyPSend attach failed");
    }
    backend->addSessionObserver(impl_);
    std::lock_guard lock(impl_->mutex);
    impl_->backends.push_back(std::move(backend));
}
void CyPSendProvider::addPeer(std::shared_ptr<cytransport::IPeerSession> session) {
    if (!session || session->localPeerId().toHex() != impl_->engine.peerId())
        throw std::invalid_argument("Attachment peer identity mismatch");
    impl_->onSessionOpened(session);
}
AttachmentRef CyPSendProvider::publishFile(const std::string& guild, const std::string& channel,
                                           const std::filesystem::path& source, const std::string& mime) {
    std::lock_guard lock(impl_->mutex);
    if (impl_->stopped)
        throw std::runtime_error("Attachment provider stopped");
    const auto c = impl_->engine.channel(channel);
    const auto rights = permissions::VIEW_CHANNEL | permissions::ATTACH_FILES | permissions::SEND_MESSAGES;
    if (!c || c->guildId != guild ||
        (impl_->engine.permissionsAt(impl_->engine.peerId(), guild, channel) & rights) != rights)
        throw std::runtime_error("Publishing attachment is unauthorized");
    if (!std::filesystem::is_regular_file(source) || std::filesystem::is_symlink(source))
        throw std::invalid_argument("Attachment source must be a regular file");
    const auto hash = fileHash(source);
    const auto destination = impl_->options.cacheDirectory / "objects" / hash;
    if (std::filesystem::weakly_canonical(source) != std::filesystem::weakly_canonical(destination))
        std::filesystem::copy_file(source, destination, std::filesystem::copy_options::overwrite_existing);
    if (fileHash(destination) != hash)
        throw std::runtime_error("Attachment source changed while publishing");
    const auto name = source.filename().u8string();
    AttachmentRef ref{hash,
                      hash,
                      std::string(reinterpret_cast<const char*>(name.data()), name.size()),
                      mime,
                      std::filesystem::file_size(destination),
                      {}};
    (void)encodeMessageBody({}, {ref});
    impl_->remember(ref, guild, channel);
    return ref;
}
void CyPSendProvider::setSource(const std::string& id, const std::string& peer) {
    if (unhex(peer).size() != 32)
        throw std::invalid_argument("Invalid source peer");
    std::lock_guard lock(impl_->mutex);
    impl_->preferred[id] = peer;
}
void CyPSendProvider::clearSource(const std::string& id) {
    std::lock_guard lock(impl_->mutex);
    impl_->preferred.erase(id);
}
void CyPSendProvider::download(const AttachmentRef& ref, std::function<void(TransferResult)> completion) {
    if (!completion)
        throw std::invalid_argument("Empty attachment completion");
    (void)encodeMessageBody({}, {ref});
    const auto location = impl_->engine.attachment(ref.id);
    if (!location || location->attachment.blake3Hash != ref.blake3Hash ||
        location->attachment.size != ref.size)
        throw std::runtime_error("Attachment is not in an authorized visible message");
    std::lock_guard lock(impl_->mutex);
    if (impl_->stopped || impl_->pending.size() >= impl_->options.maximumConcurrentTransfers)
        throw std::runtime_error("Attachment provider capacity reached");
    impl_->pruneSaved();
    bool pausedMatch = false;
    for (const auto& [id, checkpoint] : impl_->saved) {
        (void)id;
        AttachmentLocation restored;
        if (checkpoint.attachment == ref.id && checkpoint.hash == ref.blake3Hash &&
            checkpoint.size == ref.size) {
            if (checkpoint.paused)
                pausedMatch = true;
            else if (impl_->resolve(checkpoint, &restored) == Impl::CheckpointState::Ready) {
                impl_->enqueueSaved(checkpoint, restored, std::move(completion));
                return;
            }
        }
    }
    if (pausedMatch)
        throw std::runtime_error("Download paused; use resumeDownload to resume explicitly");
    Impl::Pending p;
    p.ref = ref;
    p.location = *location;
    p.done = std::move(completion);
    p.staging = token(); // Operation-owned namespace, never shared by concurrent downloads.
    p.root = impl_->engine.authorityId(location->guildId);
    p.persistent = impl_->options.resumeAfterRestart;
    const auto operation = token();
    if (p.persistent)
        impl_->saveCheckpoint(operation, p);
    impl_->pending.emplace(operation, std::move(p));
}
void CyPSendProvider::pause(const std::string& attachment) {
    std::lock_guard lock(impl_->mutex);
    if (impl_->stopped)
        throw std::runtime_error("Attachment provider stopped");
    impl_->pruneSaved();
    std::vector<std::string> operations;
    for (const auto& [id, p] : impl_->pending)
        if (p.ref.id == attachment)
            operations.push_back(id);
    for (const auto& [id, checkpoint] : impl_->saved)
        if (checkpoint.attachment == attachment)
            operations.push_back(id);
    for (const auto& id : operations)
        (void)impl_->pauseOperation(id);
}
void CyPSendProvider::pauseDownload(const std::string& operation) {
    std::lock_guard lock(impl_->mutex);
    if (impl_->stopped)
        throw std::runtime_error("Attachment provider stopped");
    impl_->pruneSaved();
    if (!impl_->pauseOperation(operation))
        throw std::runtime_error("Download is unavailable or unauthorized");
}
std::vector<ResumableAttachmentDownload> CyPSendProvider::resumableDownloads() {
    std::lock_guard lock(impl_->mutex);
    if (impl_->stopped)
        throw std::runtime_error("Attachment provider stopped");
    impl_->pruneSaved();
    std::vector<ResumableAttachmentDownload> result;
    for (const auto& [id, checkpoint] : impl_->saved) {
        AttachmentLocation location;
        if (impl_->resolve(checkpoint, &location) == Impl::CheckpointState::Ready)
            result.push_back({id, std::move(location), checkpoint.paused, checkpoint.persistent});
    }
    return result;
}
void CyPSendProvider::resumeDownload(const std::string& operation,
                                     std::function<void(TransferResult)> completion) {
    if (!completion)
        throw std::invalid_argument("Empty attachment completion");
    std::lock_guard lock(impl_->mutex);
    if (impl_->stopped || impl_->pending.size() >= impl_->options.maximumConcurrentTransfers)
        throw std::runtime_error("Attachment provider capacity reached");
    impl_->pruneSaved();
    const auto it = impl_->saved.find(operation);
    AttachmentLocation location;
    if (it == impl_->saved.end() || impl_->resolve(it->second, &location) != Impl::CheckpointState::Ready)
        throw std::runtime_error("Saved download is unavailable or unauthorized");
    impl_->setPaused(operation, false, it->second.persistent);
    it->second.paused = false;
    impl_->enqueueSaved(it->second, location, std::move(completion));
}
void CyPSendProvider::cancel(const std::string& id) {
    std::lock_guard lock(impl_->mutex);
    if (impl_->stopped)
        throw std::runtime_error("Attachment provider stopped");
    std::vector<std::string> remove;
    for (auto& [request, p] : impl_->pending)
        if (p.ref.id == id) {
            remove.push_back(request);
        }
    for (const auto& request : remove)
        impl_->finish(request, {false, {}, "Cancelled"});
    std::vector<Impl::Checkpoint> dormant;
    for (const auto& [operation, checkpoint] : impl_->saved) {
        (void)operation;
        if (checkpoint.attachment == id)
            dormant.push_back(checkpoint);
    }
    for (const auto& checkpoint : dormant) {
        impl_->eraseCheckpoint(checkpoint.operation);
        if (checkpoint.draining && !checkpoint.draining->waitUntilFinished(std::chrono::milliseconds(0)))
            impl_->retired.push_back({checkpoint.draining, checkpoint.staging});
        else
            impl_->cleanup(checkpoint.staging);
    }
}
std::vector<std::string> CyPSendProvider::pump(std::size_t budget) {
    std::vector<std::pair<std::function<void(TransferResult)>, TransferResult>> done;
    std::vector<std::string> errors;
    std::vector<AttachmentTransferProgress> progressUpdates;
    std::map<std::string, Impl::HostAuthorization> hostAuthorization;
    if (impl_->options.automaticResume && impl_->options.authorizationSynchronized) {
        {
            std::lock_guard lock(impl_->mutex);
            if (!impl_->stopped) {
                for (const auto& [id, checkpoint] : impl_->saved) {
                    (void)id;
                    if (!checkpoint.paused)
                        hostAuthorization.try_emplace(checkpoint.guild);
                }
                for (const auto& [id, p] : impl_->pending) {
                    (void)id;
                    if (p.automatic)
                        hostAuthorization.try_emplace(p.location.guildId);
                }
                for (auto& [guild, authorization] : hostAuthorization)
                    authorization.head = impl_->engine.authorizationHead(guild);
            }
        }
        for (auto& [guild, authorization] : hostAuthorization)
            try {
                authorization.ready = impl_->options.authorizationSynchronized(guild);
            } catch (const std::exception& e) {
                errors.push_back(e.what());
            } catch (...) {
                errors.push_back("Authorization readiness callback failed");
            }
    }
    {
        std::lock_guard lock(impl_->mutex);
        if (impl_->stopped)
            return {};
        for (const auto& [guild, authorization] : hostAuthorization) {
            const auto previous = impl_->hostAuthorization.find(guild);
            if (authorization.ready &&
                (previous == impl_->hostAuthorization.end() || !previous->second.ready ||
                 previous->second.head != authorization.head))
                impl_->wakeGuild(guild);
        }
        impl_->hostAuthorization = std::move(hostAuthorization);
        if (impl_->checkpointsDirty)
            impl_->pruneSaved();
        for (std::size_t i = 0; i < budget && !impl_->requests.empty(); ++i) {
            auto request = std::move(impl_->requests.front());
            impl_->requests.pop_front();
            try {
                impl_->request(request);
            } catch (const std::exception& e) {
                if (request.channel->open())
                    impl_->errors.push_back(e.what());
            }
        }
        while (!impl_->offers.empty()) {
            auto offer = std::move(impl_->offers.front());
            impl_->offers.pop_front();
            try {
                impl_->offer(offer.first, offer.second);
            } catch (...) {
                offer.second->reject("Offer validation failed");
            }
        }
        impl_->prepareAutomatic(budget);
        std::vector<std::string> requests;
        for (const auto& [id, p] : impl_->pending) {
            (void)p;
            requests.push_back(id);
        }
        for (const auto& id : requests) {
            auto it = impl_->pending.find(id);
            if (it == impl_->pending.end())
                continue;
            auto& p = it->second;
            const auto now = std::chrono::steady_clock::now();
            if (p.transfer) {
                const auto snapshot = p.transfer->progress();
                const auto progress = snapshot.bytesTransferred;
                if (progress > p.progress) {
                    p.progress = progress;
                    p.deadline = std::chrono::steady_clock::now() + impl_->options.requestTimeout;
                }
                if (impl_->options.onProgress) {
                    AttachmentTransferProgress update{p.ref.id,
                                                      p.peer,
                                                      id,
                                                      p.tried.size(),
                                                      snapshot.bytesTotal,
                                                      progress,
                                                      snapshot.bytesResumed,
                                                      snapshot.wireBytes};
                    if (!p.lastProgress || *p.lastProgress != update) {
                        progressUpdates.push_back(update);
                        p.lastProgress = std::move(update);
                    }
                }
            }
            if (!allowed(impl_->engine, impl_->engine.peerId(), p.location.guildId, p.location.channelId)) {
                impl_->finish(id, {false, {}, "Access revoked"});
                continue;
            }
            if (p.automatic && !impl_->authorizationReady(p.location.guildId)) {
                impl_->finish(id, {false, {}, "Automatic resume is waiting for synchronized authorization"},
                              impl_->canRetain(id, p));
                continue;
            }
            if (!p.cacheChecked) {
                p.cacheChecked = true;
                try {
                    const auto cached = impl_->options.cacheDirectory / "objects" / p.ref.blake3Hash;
                    if (std::filesystem::is_regular_file(cached) && !std::filesystem::is_symlink(cached) &&
                        std::filesystem::file_size(cached) == p.ref.size &&
                        fileHash(cached) == p.ref.blake3Hash) {
                        impl_->remember(p.ref, p.location.guildId, p.location.channelId);
                        if (allowed(impl_->engine, impl_->engine.peerId(), p.location.guildId,
                                    p.location.channelId))
                            impl_->finish(id, {true, cached, {}});
                        else
                            impl_->finish(id, {false, {}, "Access revoked"});
                        continue;
                    }
                } catch (const std::exception&) {
                    // A missing, damaged or unreadable cache entry does not prevent peer recovery.
                }
            }
            if (p.transfer) {
                const auto manifest = p.transfer->manifest();
                if (manifest && !matchesReference(*manifest, p.ref)) {
                    p.discardPartial = true;
                    p.lastError = "Attachment manifest does not match the signed reference";
                    impl_->releaseAttempt(p);
                }
            }
            if (!p.peer.empty() && (!impl_->eligible(p, p.peer) || now > p.deadline ||
                                    (!p.transfer && (!p.control || !p.control->open())))) {
                p.lastError = "Source disconnected, revoked or timed out";
                impl_->releaseAttempt(p);
            }
            if (p.transfer && cypsend::isFinished(p.transfer->state())) {
                if (p.transfer->state() != cypsend::TransferState::Completed) {
                    p.lastError = p.transfer->errorMessage();
                    impl_->releaseAttempt(p);
                } else
                    try {
                        const auto manifest = p.transfer->manifest();
                        const auto files = p.transfer->receivedFiles();
                        if (!manifest || !matchesReference(*manifest, p.ref) || files.size() != 1 ||
                            std::filesystem::file_size(files.front()) != p.ref.size ||
                            fileHash(files.front()) != p.ref.blake3Hash) {
                            p.discardPartial = true;
                            throw std::runtime_error(
                                "Attachment content does not match the signed BLAKE3 reference");
                        }
                        const auto destination = impl_->options.cacheDirectory / "objects" / p.ref.blake3Hash;
                        try {
                            std::filesystem::copy_file(files.front(), destination,
                                                       std::filesystem::copy_options::overwrite_existing);
                            impl_->remember(p.ref, p.location.guildId, p.location.channelId);
                        } catch (const std::exception& e) {
                            impl_->finish(
                                id,
                                {false,
                                 {},
                                 "Cannot store attachment in local cache: " + std::string(e.what())},
                                impl_->canRetain(id, p));
                            continue; // A local storage error is not cured by downloading from another peer.
                        }
                        if (!allowed(impl_->engine, impl_->engine.peerId(), p.location.guildId,
                                     p.location.channelId)) {
                            impl_->finish(id, {false, {}, "Access revoked"});
                            continue;
                        }
                        if (!impl_->eligible(p, p.peer))
                            throw std::runtime_error("Source authorization or connection changed");
                        impl_->finish(id, {true, destination, {}});
                        continue;
                    } catch (const std::exception& e) {
                        p.lastError = e.what();
                        impl_->releaseAttempt(p);
                    }
            }
            impl_->discover(p);
            if (!p.peer.empty())
                continue;
            if (p.draining) {
                // CyPSend publishes completion only after closing part files and saving its bitfield.
                // Poll without blocking the host; no new worker may touch this operation's staging yet.
                if (!p.draining->waitUntilFinished(std::chrono::milliseconds(0)))
                    continue;
                p.draining.reset();
                if ((!impl_->options.resumeOnSourceChange && !p.tried.empty()) || p.discardPartial) {
                    const auto previous = p.staging, next = token();
                    if (p.persistent) {
                        detail::Statement update(impl_->catalog,
                                                 "UPDATE downloads SET staging=? WHERE operation=?");
                        update.bind(1, next);
                        update.bind(2, id);
                        (void)update.step();
                    }
                    p.staging = next;
                    impl_->cleanup(previous);
                }
                p.discardPartial = false;
                p.discoveryDeadline = std::max(p.discoveryDeadline, std::chrono::steady_clock::now() +
                                                                        impl_->options.discoveryTimeout);
            }
            if (p.tried.size() >= impl_->options.maximumSourceAttempts) {
                impl_->finish(id, {false, {}, "Attachment source attempts exhausted: " + p.lastError},
                              impl_->canRetain(id, p));
                continue;
            }
            std::string candidate;
            const auto preferred = impl_->preferred.find(p.ref.id);
            if (!p.automatic && p.tried.empty() && preferred != impl_->preferred.end() &&
                impl_->eligible(p, preferred->second))
                candidate = preferred->second;
            if (candidate.empty())
                for (const auto& [peer, probe] : p.probes)
                    if (probe.available == true && !p.tried.contains(peer) && impl_->eligible(p, peer)) {
                        candidate = peer;
                        break;
                    }
            // Legacy fetch-only peers or lost availability responses get one bounded direct attempt
            // after discovery expires. Explicit negative replies are never retried in this operation.
            if (!p.automatic && candidate.empty() && now >= p.discoveryDeadline)
                for (const auto& [peer, probe] : p.probes)
                    if (!probe.available.has_value() && !p.tried.contains(peer) && impl_->eligible(p, peer)) {
                        candidate = peer;
                        break;
                    }
            if (!candidate.empty())
                impl_->start(p, candidate);
            else if (now >= p.discoveryDeadline) {
                impl_->finish(id,
                              {false,
                               {},
                               "No authorized attachment source available" +
                                   (p.lastError.empty() ? std::string{} : ": " + p.lastError)},
                              impl_->canRetain(id, p));
            }
        }
        for (auto& s : impl_->sending)
            if (!allowed(impl_->engine, s.peer, s.guild, s.channel) ||
                !allowed(impl_->engine, impl_->engine.peerId(), s.guild, s.channel))
                s.transfer->cancel();
        std::erase_if(impl_->sending, [](const auto& s) { return cypsend::isFinished(s.transfer->state()); });
        for (const auto& c : impl_->channels)
            if (std::chrono::steady_clock::now() >= c.expires)
                c.channel->close();
        std::erase_if(impl_->channels, [](const auto& c) { return !c.channel->open(); });
        std::erase_if(impl_->retired, [&](const auto& r) {
            if (r.transfer && !r.transfer->waitUntilFinished(std::chrono::milliseconds(0)))
                return false;
            impl_->cleanup(r.staging);
            return true;
        });
        errors.insert(errors.end(), std::make_move_iterator(impl_->errors.begin()),
                      std::make_move_iterator(impl_->errors.end()));
        impl_->errors.clear();
        done.swap(impl_->completions);
    }
    if (impl_->options.onProgress)
        for (const auto& update : progressUpdates)
            try {
                impl_->options.onProgress(update);
            } catch (const std::exception& e) {
                errors.push_back(e.what());
            }
    for (auto& [callback, result] : done)
        try {
            callback(std::move(result));
        } catch (const std::exception& e) {
            errors.push_back(e.what());
        }
    return errors;
}
void CyPSendProvider::shutdown() { impl_->stop(); }
} // namespace cyptchat
