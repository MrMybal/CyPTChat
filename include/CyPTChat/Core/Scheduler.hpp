#pragma once
#include <CyPTChat/Core/Hlc.hpp>
#include <array>
#include <deque>
#include <optional>

namespace cyptchat {
enum class SyncPriority : std::uint8_t { Realtime, ActiveViewport, BackgroundBackfill };
enum class BackfillPolicy { None, RecentDays, FullHistory };
struct HistoryRequest {
    std::string channelId;
    Hlc before{Hlc::maximum()};
    std::size_t limit{50};
};
struct SyncWork {
    SyncPriority priority;
    HistoryRequest history;
};
/// Bounded weighted scheduling: 8 realtime, 4 viewport, 1 backfill slot per cycle avoids starvation.
class SyncScheduler {
  public:
    explicit SyncScheduler(std::size_t capacity = 1024);
    bool enqueue(SyncWork);
    [[nodiscard]] std::optional<SyncWork> take();
    [[nodiscard]] std::size_t size() const;

  private:
    mutable std::mutex mutex_;
    std::array<std::deque<SyncWork>, 3> queues_;
    std::size_t capacity_, cursor_{};
};
} // namespace cyptchat
