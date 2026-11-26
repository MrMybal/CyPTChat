#pragma once
#include <CyPTChat/Core/Event.hpp>

namespace cyptchat {
enum class EphemeralKind : std::uint8_t { Typing, Presence, VoiceState };
struct EphemeralState {
    EphemeralKind kind{};
    std::string guildId, channelId, value;
    std::int64_t expiresMs{};
    bool expired{};
};
/// UI-facing synchronization contract without any concrete transport dependency.
class ISyncProvider {
  public:
    virtual ~ISyncProvider() = default;
    virtual void publish(const Event&) = 0;
    virtual void requestHistoryWindow(const std::string&, Hlc, std::size_t) = 0;
    virtual void requestHistoryPage(const std::string&, HistoryCursor, std::size_t) = 0;
    virtual void sendEphemeral(const EphemeralState&) = 0;
};
} // namespace cyptchat
