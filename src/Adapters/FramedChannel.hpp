#pragma once
#include "Core/Codec.hpp"
#include <CyTransport/IStream.hpp>
#include <deque>
#include <mutex>

namespace cyptchat::detail {
/// Small bounded control channel; handlers only enqueue work for the adapter's pump.
class FramedChannel : public std::enable_shared_from_this<FramedChannel> {
  public:
    using Handler = std::function<void(const Json&)>;
    static std::shared_ptr<FramedChannel> create(std::shared_ptr<cytransport::IStream>, Handler,
                                                 std::function<void(std::string)>);
    ~FramedChannel();
    void send(const Json&);
    void close();
    [[nodiscard]] bool open() const;

  private:
    explicit FramedChannel(std::shared_ptr<cytransport::IStream>);
    void flush();
    std::shared_ptr<cytransport::IStream> stream_;
    mutable std::recursive_mutex mutex_;
    Bytes input_;
    std::deque<Bytes> output_;
    std::size_t offset_{}, queued_{};
    bool closed_{};
};
} // namespace cyptchat::detail
