#pragma once
#include <compare>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>

namespace cyptchat {
/// Hybrid logical timestamp. Events break equal timestamps by author, sequence and event ID.
struct Hlc {
    std::int64_t physicalMs{};
    std::uint32_t logical{};
    auto operator<=>(const Hlc&) const = default;
    [[nodiscard]] std::string toString() const;
    [[nodiscard]] static Hlc parse(const std::string& text);
    [[nodiscard]] static Hlc maximum() noexcept;
};
/// Thread-safe clock with injectable physical time for simulation; overflow throws.
class HybridLogicalClock {
  public:
    using Now = std::function<std::int64_t()>;
    explicit HybridLogicalClock(Now now = {});
    [[nodiscard]] Hlc tick();
    [[nodiscard]] Hlc observe(Hlc remote);
    void restore(Hlc persisted);
    [[nodiscard]] static std::int64_t wallTimeMs();

  private:
    Now now_;
    Hlc last_{};
    std::mutex mutex_;
};
} // namespace cyptchat
