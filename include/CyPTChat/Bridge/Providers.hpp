#pragma once
#include <CyPTChat/Core/Model.hpp>
#include <filesystem>
#include <functional>
#include <memory>

namespace cyptchat {
struct TransferResult {
    bool success{};
    std::filesystem::path path;
    std::string error;
};
/// Host bridge to CyPSend: resolve peers, negotiate the content-addressed transfer, verify BLAKE3 and size.
/// Completion may run asynchronously; providers must release callbacks on cancellation/destruction.
class IAttachmentTransferProvider {
  public:
    virtual ~IAttachmentTransferProvider() = default;
    virtual void download(const AttachmentRef&, std::function<void(TransferResult)> completion) = 0;
    virtual void cancel(const std::string& attachmentId) = 0;
};
/// Host bridge to CyRTC pipelines. Engine permissions are checked before these methods are invoked.
class IVoiceVideoSessionProvider {
  public:
    virtual ~IVoiceVideoSessionProvider() = default;
    virtual void join(const std::string& channelId) = 0;
    virtual void leave(const std::string& channelId) = 0;
    virtual void setCamera(const std::string& channelId, bool enabled) = 0;
    virtual void setScreenShare(const std::string& channelId, bool enabled) = 0;
};
/// Channel overrides user defaults. Zero disables automatic downloads; manual requests remain available.
struct AttachmentPolicy {
    std::uint64_t automaticImageBytes{5 * 1024 * 1024};
    [[nodiscard]] bool automatic(const AttachmentRef& ref) const noexcept {
        return automaticImageBytes != 0 && ref.mime.starts_with("image/") && ref.size < automaticImageBytes;
    }
};
} // namespace cyptchat
