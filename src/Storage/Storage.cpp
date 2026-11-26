#include "StorageImpl.hpp"
#include <algorithm>

namespace cyptchat {
using detail::Json;
using detail::Statement;
Storage::Impl::Impl(const std::filesystem::path& path) {
    const auto utf8 = path.u8string();
    if (sqlite3_open_v2(reinterpret_cast<const char*>(utf8.c_str()), &db,
                        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
                        nullptr) != SQLITE_OK) {
        const std::string error = db ? sqlite3_errmsg(db) : "SQLite open failed";
        sqlite3_close(db);
        db = nullptr;
        throw std::runtime_error(error);
    }
    try {
        sqlite3_busy_timeout(db, 5000);
        sqlite3_limit(db, SQLITE_LIMIT_LENGTH, 2 * static_cast<int>(MaxEventBytes));
        {
            Statement version(db, "PRAGMA user_version");
            if (version.step() && version.integer(0) > 1)
                throw std::runtime_error("Database schema is newer than CyPTChat");
        }
        exec(
            "PRAGMA journal_mode=WAL; PRAGMA synchronous=FULL; PRAGMA foreign_keys=ON; PRAGMA "
            "trusted_schema=OFF;"
            "CREATE TABLE IF NOT EXISTS events(id TEXT PRIMARY KEY,author TEXT NOT NULL,seq INTEGER NOT NULL,"
            "physical INTEGER NOT NULL,logical INTEGER NOT NULL,guild TEXT NOT NULL,channel TEXT NOT NULL,"
            "control INTEGER NOT NULL,data BLOB NOT NULL,status INTEGER NOT NULL DEFAULT 1,reason TEXT NOT "
            "NULL DEFAULT '');"
            "CREATE INDEX IF NOT EXISTS events_order ON events(physical,logical,author,seq,id);"
            "CREATE INDEX IF NOT EXISTS events_author ON events(author,seq);"
            "CREATE INDEX IF NOT EXISTS events_status ON events(status);"
            "CREATE INDEX IF NOT EXISTS events_channel ON events(channel,physical,logical);"
            "CREATE TABLE IF NOT EXISTS guilds(id TEXT PRIMARY KEY,name TEXT NOT NULL,owner TEXT NOT NULL);"
            "CREATE TABLE IF NOT EXISTS roles(id TEXT PRIMARY KEY,guild TEXT NOT NULL,channel TEXT NOT "
            "NULL,data BLOB NOT NULL);"
            "CREATE INDEX IF NOT EXISTS roles_guild ON roles(guild,channel);"
            "CREATE TABLE IF NOT EXISTS member_roles(member TEXT NOT NULL,role TEXT NOT NULL,issuer TEXT NOT "
            "NULL,PRIMARY KEY(member,role));"
            "CREATE TABLE IF NOT EXISTS channels(id TEXT PRIMARY KEY,guild TEXT NOT NULL,data BLOB NOT NULL);"
            "CREATE TABLE IF NOT EXISTS messages(id TEXT PRIMARY KEY,channel TEXT NOT NULL,author TEXT NOT "
            "NULL,"
            "physical INTEGER NOT NULL,logical INTEGER NOT NULL,modified_p INTEGER NOT NULL,modified_l "
            "INTEGER NOT NULL,"
            "body BLOB NOT NULL,encrypted INTEGER NOT NULL,epoch INTEGER NOT NULL,deleted INTEGER NOT "
            "NULL,reactions BLOB NOT NULL);"
            "CREATE INDEX IF NOT EXISTS messages_history ON messages(channel,physical DESC,logical DESC,id "
            "DESC);"
            "CREATE TABLE IF NOT EXISTS authority_receipts(event TEXT PRIMARY KEY,guild TEXT NOT NULL,ord "
            "INTEGER NOT NULL,rev INTEGER NOT NULL,head TEXT NOT NULL,approved INTEGER NOT NULL);"
            "CREATE UNIQUE INDEX IF NOT EXISTS authority_order ON authority_receipts(guild,ord);"
            "CREATE TABLE IF NOT EXISTS attachment_index(token TEXT NOT NULL,message TEXT NOT NULL,PRIMARY "
            "KEY(token,message));"
            "CREATE TABLE IF NOT EXISTS local_state(owner TEXT PRIMARY KEY,seq INTEGER NOT NULL,physical INTEGER NOT NULL,logical INTEGER NOT NULL);"
            "CREATE TABLE IF NOT EXISTS local_keys(channel TEXT NOT NULL,epoch INTEGER NOT NULL,envelope "
            "BLOB NOT NULL,PRIMARY KEY(channel,epoch));"
            "PRAGMA user_version=1;");
    } catch (...) {
        sqlite3_close(db);
        db = nullptr;
        throw;
    }
}
Storage::Impl::~Impl() { sqlite3_close(db); }
void Storage::Impl::exec(const char* sql) {
    char* message = nullptr;
    if (sqlite3_exec(db, sql, nullptr, nullptr, &message) != SQLITE_OK) {
        std::string error = message ? message : "SQLite error";
        sqlite3_free(message);
        throw std::runtime_error(error);
    }
}
std::vector<detail::Candidate> Storage::Impl::candidates() const {
    Statement q(db, "SELECT data,status,reason FROM events ORDER BY physical,logical,author,seq,id");
    std::vector<detail::Candidate> result;
    while (q.step())
        result.push_back({decodeEvent(q.blob(0)), static_cast<EventStatus>(q.integer(1)), q.text(2)});
    return result;
}
void Storage::Impl::insert(const Event& e) {
    Statement s(db, "INSERT INTO events(id,author,seq,physical,logical,guild,channel,control,data) "
                    "VALUES(?,?,?,?,?,?,?,?,?)");
    s.bind(1, e.id);
    s.bind(2, e.authorId());
    s.bind(3, static_cast<std::int64_t>(e.sequence));
    s.bind(4, e.time.physicalMs);
    s.bind(5, static_cast<std::int64_t>(e.time.logical));
    s.bind(6, e.guildId);
    s.bind(7, e.channelId());
    s.bind(8, e.isControl() ? 1LL : 0LL);
    s.bind(9, encodeEvent(e));
    (void)s.step();
}
void Storage::Impl::updateReceipt(const Event& e, bool persistBody) {
    if (persistBody) {
        Statement q(db, "UPDATE events SET data=? WHERE id=?");
        q.bind(1, encodeEvent(e));
        q.bind(2, e.id);
        (void)q.step();
    }
    if (e.authority) {
        const auto& a = *e.authority;
        Statement s(db, "INSERT INTO authority_receipts VALUES(?,?,?,?,?,?) ON CONFLICT(event) DO UPDATE SET "
                        "ord=excluded.ord,rev=excluded.rev,head=excluded.head,approved=excluded.approved");
        s.bind(1, e.id);
        s.bind(2, e.guildId);
        s.bind(3, static_cast<std::int64_t>(a.order));
        s.bind(4, static_cast<std::int64_t>(a.revision));
        s.bind(5, a.controlHead);
        s.bind(6, a.approved ? 1LL : 0LL);
        (void)s.step();
    }
}
std::optional<Event> Storage::Impl::event(const std::string& id) const {
    Statement q(db, "SELECT data FROM events WHERE id=?");
    q.bind(1, id);
    if (q.step())
        return decodeEvent(q.blob(0));
    return std::nullopt;
}
void Storage::Impl::status(const detail::Candidate& c) {
    Statement s(db, "UPDATE events SET status=?,reason=? WHERE id=?");
    s.bind(1, static_cast<std::int64_t>(c.status));
    s.bind(2, c.reason);
    s.bind(3, c.event.id);
    (void)s.step();
}
void Storage::Impl::saveChannel(const Channel& c) {
    Statement s(db, "INSERT INTO channels VALUES(?,?,?) ON CONFLICT(id) DO UPDATE SET data=excluded.data");
    s.bind(1, c.id);
    s.bind(2, c.guildId);
    s.bind(3, Json::to_cbor(detail::channel(c)));
    (void)s.step();
}
void Storage::Impl::saveMessage(const detail::StoredMessage& m) {
    const auto& v = m.view;
    Statement s(
        db, "INSERT INTO messages VALUES(?,?,?,?,?,?,?,?,?,?,?,?) ON CONFLICT(id) DO UPDATE SET "
            "modified_p=excluded.modified_p,modified_l=excluded.modified_l,body=excluded.body,encrypted="
            "excluded.encrypted,epoch=excluded.epoch,deleted=excluded.deleted,reactions=excluded.reactions");
    s.bind(1, v.id);
    s.bind(2, v.channelId);
    s.bind(3, v.author);
    s.bind(4, v.created.physicalMs);
    s.bind(5, static_cast<std::int64_t>(v.created.logical));
    s.bind(6, v.modified.physicalMs);
    s.bind(7, static_cast<std::int64_t>(v.modified.logical));
    s.bind(8, m.body);
    s.bind(9, v.encrypted ? 1LL : 0LL);
    s.bind(10, static_cast<std::int64_t>(m.epoch));
    s.bind(11, v.deleted ? 1LL : 0LL);
    s.bind(12, Json::to_cbor(Json(v.reactions)));
    (void)s.step();
}
Storage::Storage(const std::filesystem::path& path) : impl_(std::make_unique<Impl>(path)) {}
Storage::~Storage() = default;
std::vector<Event> Storage::events(bool quarantine) const {
    std::lock_guard lock(impl_->mutex);
    std::vector<Event> result;
    for (auto& c : impl_->candidates())
        if (quarantine || c.status == EventStatus::Accepted)
            result.push_back(std::move(c.event));
    return result;
}
StateVector Storage::stateVector() const {
    std::lock_guard lock(impl_->mutex);
    StateVector result;
    Statement q(impl_->db, "SELECT DISTINCT author,seq FROM events WHERE status=0 ORDER BY author,seq");
    while (q.step()) {
        auto& ranges = result[q.text(0)];
        const auto seq = static_cast<std::uint64_t>(q.integer(1));
        if (!ranges.empty() && ranges.back().last + 1 == seq)
            ranges.back().last = seq;
        else
            ranges.push_back({seq, seq});
    }
    return result;
}
std::vector<Channel> Storage::channels(const std::string& guild) const {
    std::lock_guard lock(impl_->mutex);
    Statement q(impl_->db, "SELECT data FROM channels WHERE guild=? ORDER BY id");
    q.bind(1, guild);
    std::vector<Channel> result;
    while (q.step())
        result.push_back(detail::channel(detail::parseCbor(q.blob(0))));
    return result;
}
std::vector<Message> Storage::history(const std::string& channel, Hlc before, std::size_t limit) const {
    if (limit == 0 || limit > 1000)
        throw std::invalid_argument("History limit must be 1..1000");
    std::lock_guard lock(impl_->mutex);
    Statement q(impl_->db,
                "SELECT id,author,physical,logical,modified_p,modified_l,body,encrypted,deleted,reactions "
                "FROM messages "
                "WHERE channel=? AND (physical<? OR (physical=? AND logical<?)) ORDER BY physical "
                "DESC,logical DESC,id DESC LIMIT ?");
    q.bind(1, channel);
    q.bind(2, before.physicalMs);
    q.bind(3, before.physicalMs);
    q.bind(4, static_cast<std::int64_t>(before.logical));
    q.bind(5, static_cast<std::int64_t>(limit));
    std::vector<Message> result;
    while (q.step()) {
        Message m;
        m.id = q.text(0);
        m.channelId = channel;
        m.author = q.text(1);
        m.created = {q.integer(2), static_cast<std::uint32_t>(q.integer(3))};
        m.modified = {q.integer(4), static_cast<std::uint32_t>(q.integer(5))};
        m.encrypted = q.integer(7) != 0;
        m.locked = m.encrypted;
        m.deleted = q.integer(8) != 0;
        m.reactions = detail::parseCbor(q.blob(9)).get<decltype(m.reactions)>();
        if (!m.encrypted && !m.deleted)
            decodeMessageBody(q.blob(6), m.markdown, m.attachments);
        result.push_back(std::move(m));
    }
    return result;
}
} // namespace cyptchat
