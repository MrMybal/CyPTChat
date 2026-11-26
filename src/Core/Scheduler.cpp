#include <CyPTChat/Core/Scheduler.hpp>
#include <stdexcept>

namespace cyptchat {
SyncScheduler::SyncScheduler(std::size_t capacity) : capacity_(capacity) {
    if (!capacity)
        throw std::invalid_argument("Zero scheduler capacity");
}
bool SyncScheduler::enqueue(SyncWork work) {
    const auto p = static_cast<std::size_t>(work.priority);
    if (p >= 3 || work.history.limit == 0 || work.history.limit > 1000)
        return false;
    std::lock_guard lock(mutex_);
    if (queues_[0].size() + queues_[1].size() + queues_[2].size() >= capacity_)
        return false;
    queues_[p].push_back(std::move(work));
    return true;
}
std::optional<SyncWork> SyncScheduler::take() {
    constexpr std::size_t slots[] = {0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 2};
    std::lock_guard lock(mutex_);
    for (std::size_t i = 0; i < 13; ++i) {
        auto p = slots[cursor_++ % 13];
        if (!queues_[p].empty()) {
            auto result = std::move(queues_[p].front());
            queues_[p].pop_front();
            return result;
        }
    }
    return std::nullopt;
}
std::size_t SyncScheduler::size() const {
    std::lock_guard lock(mutex_);
    return queues_[0].size() + queues_[1].size() + queues_[2].size();
}
} // namespace cyptchat
