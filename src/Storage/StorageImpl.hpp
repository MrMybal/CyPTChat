#pragma once
#include "Core/Codec.hpp"
#include <CyPTChat/Core/Storage.hpp>
#include <mutex>
#include <sqlite/sqlite3.h>

namespace cyptchat::detail {
/// All statements finalize on every exit path; bindings always use SQLITE_TRANSIENT.
class Statement {
  public:
    Statement(sqlite3* db, const char* sql) : db_(db) {
        if (sqlite3_prepare_v2(db, sql, -1, &stmt_, nullptr) != SQLITE_OK)
            fail();
    }
    ~Statement() { sqlite3_finalize(stmt_); }
    Statement(const Statement&) = delete;
    void bind(int n, const std::string& v) {
        if (sqlite3_bind_text(stmt_, n, v.data(), static_cast<int>(v.size()), SQLITE_TRANSIENT) != SQLITE_OK)
            fail();
    }
    void bind(int n, std::int64_t v) {
        if (sqlite3_bind_int64(stmt_, n, v) != SQLITE_OK)
            fail();
    }
    void bind(int n, const Bytes& v) {
        if (sqlite3_bind_blob(stmt_, n, v.empty() ? static_cast<const void*>("") : v.data(),
                              static_cast<int>(v.size()), SQLITE_TRANSIENT) != SQLITE_OK)
            fail();
    }
    bool step() {
        const int rc = sqlite3_step(stmt_);
        if (rc == SQLITE_ROW)
            return true;
        if (rc != SQLITE_DONE)
            fail();
        return false;
    }
    std::string text(int col) const {
        const auto* p = sqlite3_column_text(stmt_, col);
        return p ? std::string(reinterpret_cast<const char*>(p),
                               static_cast<std::size_t>(sqlite3_column_bytes(stmt_, col)))
                 : std::string{};
    }
    Bytes blob(int col) const {
        const auto* p = static_cast<const std::uint8_t*>(sqlite3_column_blob(stmt_, col));
        const auto n = sqlite3_column_bytes(stmt_, col);
        return n ? Bytes(p, p + n) : Bytes{};
    }
    std::int64_t integer(int col) const { return sqlite3_column_int64(stmt_, col); }

  private:
    [[noreturn]] void fail() const { throw std::runtime_error(sqlite3_errmsg(db_)); }
    sqlite3* db_{};
    sqlite3_stmt* stmt_{};
};
struct Candidate {
    Event event;
    EventStatus status{EventStatus::Pending};
    std::string reason;
};
struct StoredMessage {
    Message view;
    Bytes body;
    std::uint32_t epoch{};
    std::string guildId;
    bool hasAttachments{};
    std::uint64_t latestOrder{};
};
} // namespace cyptchat::detail

namespace cyptchat {
class Storage::Impl {
  public:
    explicit Impl(const std::filesystem::path&);
    ~Impl();
    void exec(const char* sql);
    [[nodiscard]] std::vector<detail::Candidate> candidates() const;
    void insert(const Event&);
    void updateReceipt(const Event&, bool persistBody = true);
    [[nodiscard]] std::optional<Event> event(const std::string&) const;
    void status(const detail::Candidate&);
    void saveChannel(const Channel&);
    void saveMessage(const detail::StoredMessage&);
    mutable std::recursive_mutex mutex;
    sqlite3* db{};
};
} // namespace cyptchat
