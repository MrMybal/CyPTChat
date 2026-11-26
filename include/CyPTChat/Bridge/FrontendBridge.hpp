#pragma once
#include <CyPTChat/Bridge/Providers.hpp>
#include <CyPTChat/Core/Engine.hpp>
#include <CyPTChat/Core/SyncProvider.hpp>

namespace cyptchat {
struct FrontendEvent {
    std::string method, json;
};
/// UI-neutral facade. Call dispatch() on a trusted local UI boundary, never expose it as network RPC.
/// Notifications run synchronously on the caller/pump thread. Marshal them to the UI dispatcher.
class FrontendBridge {
  public:
    FrontendBridge(Engine&, ISyncProvider* = nullptr);
    ~FrontendBridge();
    FrontendBridge(const FrontendBridge&) = delete;
    FrontendBridge& operator=(const FrontendBridge&) = delete;
    void setAttachmentProvider(std::shared_ptr<IAttachmentTransferProvider>);
    void setVoiceVideoProvider(std::shared_ptr<IVoiceVideoSessionProvider>);
    void setAttachmentPolicy(AttachmentPolicy, const std::string& channelId = {});
    void requestHistoryWindow(const std::string&, Hlc before, std::size_t limit);
    void downloadAttachment(const std::string& attachmentId);
    /// JSON-RPC 2.0 request/response; malformed requests produce structured standard errors.
    /// Methods: guild.upsert, channel.upsert/key.generate/key.share, role.upsert, member.role.assign,
    /// message.send/edit/delete/react, history.request, channels.list,
    /// attachment.download, voice.join/leave/camera/screen, ephemeral.send.
    [[nodiscard]] std::string dispatch(const std::string& jsonRpc);
    using Observer = std::function<void(const FrontendEvent&)>;
    [[nodiscard]] std::uint64_t subscribe(Observer);
    void unsubscribe(std::uint64_t);

  private:
    class Impl;
    std::shared_ptr<Impl> impl_;
};
} // namespace cyptchat
