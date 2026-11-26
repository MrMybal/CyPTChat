#include <CyPTChat/Core/Hlc.hpp>
#include <algorithm>
#include <charconv>
#include <chrono>
#include <limits>
#include <stdexcept>

namespace cyptchat {
std::string Hlc::toString() const { return std::to_string(physicalMs) + ":" + std::to_string(logical); }
Hlc Hlc::parse(const std::string& text) {
    Hlc out;
    const auto pos = text.find(':');
    if (pos == std::string::npos)
        throw std::invalid_argument("HLC must be milliseconds:counter");
    const auto a = std::from_chars(text.data(), text.data() + pos, out.physicalMs);
    const auto b = std::from_chars(text.data() + pos + 1, text.data() + text.size(), out.logical);
    if (a.ec != std::errc{} || b.ec != std::errc{} || a.ptr != text.data() + pos ||
        b.ptr != text.data() + text.size() || out.physicalMs < 0)
        throw std::invalid_argument("Invalid HLC");
    return out;
}
Hlc Hlc::maximum() noexcept { return {std::numeric_limits<std::int64_t>::max(), UINT32_MAX}; }
std::int64_t HybridLogicalClock::wallTimeMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}
HybridLogicalClock::HybridLogicalClock(Now now) : now_(now ? std::move(now) : Now{wallTimeMs}) {}
Hlc HybridLogicalClock::tick() { return observe({}); }
Hlc HybridLogicalClock::observe(Hlc remote) {
    std::lock_guard lock(mutex_);
    const auto physical = std::max({std::int64_t{0}, now_(), last_.physicalMs, remote.physicalMs});
    std::uint64_t logical = 0;
    if (physical == last_.physicalMs && physical == remote.physicalMs)
        logical = std::max(last_.logical, remote.logical) + std::uint64_t{1};
    else if (physical == last_.physicalMs)
        logical = last_.logical + std::uint64_t{1};
    else if (physical == remote.physicalMs)
        logical = remote.logical + std::uint64_t{1};
    if (logical > UINT32_MAX) {
        if (physical == INT64_MAX)
            throw std::overflow_error("HLC exhausted");
        last_ = {physical + 1, 0};
    } else
        last_ = {physical, static_cast<std::uint32_t>(logical)};
    return last_;
}
void HybridLogicalClock::restore(Hlc persisted) {
    std::lock_guard lock(mutex_);
    last_ = std::max(last_, persisted);
}
} // namespace cyptchat
