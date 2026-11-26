#include "FramedChannel.hpp"
#include <algorithm>

namespace cyptchat::detail {
FramedChannel::FramedChannel(std::shared_ptr<cytransport::IStream> stream) : stream_(std::move(stream)) {}
FramedChannel::~FramedChannel() { close(); }
std::shared_ptr<FramedChannel> FramedChannel::create(std::shared_ptr<cytransport::IStream> stream,
                                                     Handler handler,
                                                     std::function<void(std::string)> error) {
    auto channel = std::shared_ptr<FramedChannel>(new FramedChannel(std::move(stream)));
    std::weak_ptr<FramedChannel> weak = channel;
    cytransport::StreamCallbacks callbacks;
    callbacks.onData = [weak, handler, error](std::span<const std::uint8_t> data) noexcept {
        auto self = weak.lock();
        if (!self)
            return;
        try {
            std::vector<Bytes> ready;
            {
                std::lock_guard lock(self->mutex_);
                if (data.size() > 65536 - self->input_.size())
                    throw std::runtime_error("Adapter input limit");
                self->input_.insert(self->input_.end(), data.begin(), data.end());
                std::size_t pos = 0;
                while (self->input_.size() - pos >= 4) {
                    std::uint32_t size = 0;
                    for (unsigned i = 0; i < 4; ++i)
                        size |= static_cast<std::uint32_t>(self->input_[pos + i]) << (8 * i);
                    if (!size || size > 32768)
                        throw std::runtime_error("Adapter frame size");
                    if (self->input_.size() - pos < size + 4)
                        break;
                    ready.emplace_back(self->input_.begin() + static_cast<std::ptrdiff_t>(pos + 4),
                                       self->input_.begin() + static_cast<std::ptrdiff_t>(pos + 4 + size));
                    pos += size + 4;
                }
                self->input_.erase(self->input_.begin(),
                                   self->input_.begin() + static_cast<std::ptrdiff_t>(pos));
            }
            for (const auto& frame : ready)
                handler(parseCbor(frame));
        } catch (const std::exception& e) {
            self->close();
            try {
                error(e.what());
            } catch (...) {
            }
        }
    };
    callbacks.onWritable = [weak]() noexcept {
        if (auto self = weak.lock()) {
            std::lock_guard lock(self->mutex_);
            self->flush();
        }
    };
    callbacks.onClosed = [weak](cytransport::TransportError) noexcept {
        if (auto self = weak.lock()) {
            std::lock_guard lock(self->mutex_);
            self->closed_ = true;
            self->output_.clear();
            self->queued_ = 0;
        }
    };
    channel->stream_->setCallbacks(std::move(callbacks));
    return channel;
}
void FramedChannel::flush() {
    while (!closed_ && !output_.empty()) {
        auto& bytes = output_.front();
        auto count = std::min<std::size_t>(16384, bytes.size() - offset_);
        auto status = stream_->send(std::span(bytes).subspan(offset_, count));
        if (!status) {
            if (status.error() == cytransport::TransportError::BufferFull)
                return;
            closed_ = true;
            return;
        }
        offset_ += count;
        queued_ -= count;
        if (offset_ == bytes.size()) {
            output_.pop_front();
            offset_ = 0;
        }
    }
}
void FramedChannel::send(const Json& message) {
    auto bytes = Json::to_cbor(message);
    if (bytes.empty() || bytes.size() > 32768)
        throw std::invalid_argument("Adapter frame size");
    Bytes frame;
    const auto size = static_cast<std::uint32_t>(bytes.size());
    for (unsigned i = 0; i < 4; ++i)
        frame.push_back(static_cast<std::uint8_t>(size >> (8 * i)));
    frame.insert(frame.end(), bytes.begin(), bytes.end());
    std::lock_guard lock(mutex_);
    if (closed_ || frame.size() > 1024 * 1024 - queued_)
        throw std::runtime_error("Adapter closed or queue full");
    queued_ += frame.size();
    output_.push_back(std::move(frame));
    flush();
}
void FramedChannel::close() {
    std::lock_guard lock(mutex_);
    if (closed_)
        return;
    closed_ = true;
    stream_->setCallbacks({});
    stream_->close();
    output_.clear();
    queued_ = 0;
}
bool FramedChannel::open() const {
    std::lock_guard lock(mutex_);
    return !closed_ && stream_->isOpen();
}
} // namespace cyptchat::detail
