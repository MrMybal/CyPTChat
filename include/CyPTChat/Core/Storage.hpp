#pragma once
#include <CyPTChat/Core/Event.hpp>
#include <filesystem>
#include <memory>

namespace cyptchat {
/// Status is derived by replay. Duplicate reports a pre-existing ID without inserting a new record.
enum class EventStatus { Accepted, Pending, Rejected, Duplicate };
struct IngestResult {
    EventStatus status;
    std::string reason;
};
/// SQLite WAL event store. Engine commits incrementally update views; causal recovery may rebuild them.
/// One Engine owns one database; direct access is intended for inspection, not bypassing validation.
class Storage {
  public:
    explicit Storage(const std::filesystem::path&);
    ~Storage();
    Storage(const Storage&) = delete;
    Storage& operator=(const Storage&) = delete;
    [[nodiscard]] std::vector<Event> events(bool includeQuarantine = false) const;
    [[nodiscard]] std::vector<Message> history(const std::string& channel, Hlc before,
                                               std::size_t limit) const;
    [[nodiscard]] std::vector<Channel> channels(const std::string& guild) const;
    [[nodiscard]] StateVector stateVector() const;

  private:
    class Impl;
    std::unique_ptr<Impl> impl_;
    friend class Engine;
};
} // namespace cyptchat
