#include <CyPTChat/Sync/FileSegmentSync.hpp>
#include <algorithm>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace cyptchat {
namespace {
constexpr std::size_t HeaderSize = 60;
void put(Bytes& out, std::uint64_t value, unsigned count) {
    for (unsigned i = 0; i < count; ++i)
        out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
}
std::uint64_t get(std::span<const std::uint8_t> data, std::size_t offset, unsigned count) {
    if (offset + count > data.size())
        throw std::runtime_error("Segment integer truncated");
    std::uint64_t value = 0;
    for (unsigned i = 0; i < count; ++i)
        value |= static_cast<std::uint64_t>(data[offset + i]) << (8 * i);
    return value;
}
std::string name(const std::string& author, std::uint64_t bucket, std::uint32_t part) {
    return "author_" + author + "_" + std::to_string(bucket) + "_" + std::to_string(part) + ".cypseg";
}
Bytes header(const PublicKey& author, std::int64_t bucketMs, std::uint64_t bucket, std::uint32_t part) {
    Bytes out = {'C', 'Y', 'P', 'S', 'E', 'G', '1', 0};
    out.insert(out.end(), author.begin(), author.end());
    put(out, static_cast<std::uint64_t>(bucketMs), 8);
    put(out, bucket, 8);
    put(out, part, 4);
    return out;
}
struct Scan {
    PublicKey author{};
    std::uint64_t bucketMs{}, bucket{};
    std::uint32_t part{};
    std::size_t complete{HeaderSize};
    std::vector<Event> events;
};
Scan scan(const std::filesystem::path& path, std::size_t maximum) {
    const auto size = std::filesystem::file_size(path);
    if (size < HeaderSize || size > maximum)
        throw std::runtime_error("Segment size outside bounds");
    Bytes data(static_cast<std::size_t>(size));
    std::ifstream input(path, std::ios::binary);
    if (!input.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size())))
        throw std::runtime_error("Cannot read segment");
    const Bytes magic = {'C', 'Y', 'P', 'S', 'E', 'G', '1', 0};
    if (!std::equal(magic.begin(), magic.end(), data.begin()))
        throw std::runtime_error("Invalid segment magic/version");
    Scan out;
    std::copy_n(data.begin() + 8, 32, out.author.begin());
    out.bucketMs = get(data, 40, 8);
    out.bucket = get(data, 48, 8);
    out.part = static_cast<std::uint32_t>(get(data, 56, 4));
    if (!out.bucketMs || out.bucketMs > INT64_MAX ||
        path.filename() != name(hex(out.author), out.bucket, out.part))
        throw std::runtime_error("Segment filename/header mismatch");
    auto pos = HeaderSize;
    while (pos < data.size()) {
        if (data.size() - pos < 4)
            break;
        const auto length = get(data, pos, 4);
        if (!length || length > MaxEventBytes)
            throw std::runtime_error("Invalid segment record length");
        if (length + 36 > data.size() - pos)
            break;
        const auto record = std::span(data).subspan(pos + 4, static_cast<std::size_t>(length));
        if (digest(record) != hex(std::span(data).subspan(pos + 4 + static_cast<std::size_t>(length), 32)))
            throw std::runtime_error("Segment record checksum mismatch");
        auto event = decodeEvent(record);
        if ((event.author != out.author && !verifyAuthority(event, out.author)) ||
            event.time.physicalMs < 0 ||
            static_cast<std::uint64_t>(event.time.physicalMs) / out.bucketMs != out.bucket ||
            !verifyEvent(event))
            throw std::runtime_error("Segment event author/bucket/signature mismatch");
        out.events.push_back(std::move(event));
        pos += static_cast<std::size_t>(length) + 36;
        out.complete = pos;
    }
    return out;
}
void write(const std::filesystem::path& path, std::span<const std::uint8_t> data, bool append) {
    std::ofstream output(path, std::ios::binary | (append ? std::ios::app : std::ios::trunc));
    output.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    output.flush();
    if (!output)
        throw std::runtime_error("Cannot flush segment file");
}
} // namespace
class FileSegmentSync::Impl {
  public:
    Impl(Engine& e, SegmentOptions o) : engine(e), options(std::move(o)) {
        if (options.directory.empty() || options.bucketMs <= 0 ||
            options.maximumSegmentBytes < MaxEventBytes + HeaderSize + 36 ||
            options.maximumSegmentBytes > 256 * 1024 * 1024)
            throw std::invalid_argument("Invalid segment options");
        std::filesystem::create_directories(options.directory);
        const auto lockPath = options.directory / (".writer_" + engine.peerId() + ".lock");
#ifdef _WIN32
        lock = CreateFileW(lockPath.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_HIDDEN, nullptr);
        if (lock == INVALID_HANDLE_VALUE)
            throw std::runtime_error("Another segment writer owns this identity");
#else
        lock = ::open(lockPath.c_str(), O_CREAT | O_RDWR, 0600);
        if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB) != 0) {
            if (lock >= 0)
                ::close(lock);
            throw std::runtime_error("Another segment writer owns this identity");
        }
#endif
    }
    ~Impl() {
#ifdef _WIN32
        CloseHandle(lock);
#else
        flock(lock, LOCK_UN);
        ::close(lock);
#endif
    }
    Engine& engine;
    SegmentOptions options;
    std::mutex mutex;
#ifdef _WIN32
    HANDLE lock{INVALID_HANDLE_VALUE};
#else
    int lock{-1};
#endif
};
FileSegmentSync::FileSegmentSync(Engine& engine, SegmentOptions options)
    : impl_(std::make_unique<Impl>(engine, std::move(options))) {}
FileSegmentSync::~FileSegmentSync() = default;
SegmentReport FileSegmentSync::exportLocal() {
    std::lock_guard guard(impl_->mutex);
    SegmentReport report;
    std::set<std::string> written;
    std::map<std::uint64_t, std::uint32_t> parts;
    for (const auto& entry : std::filesystem::directory_iterator(impl_->options.directory)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".cypseg" ||
            !entry.path().filename().string().starts_with("author_" + impl_->engine.peerId() + "_"))
            continue;
        if (entry.is_symlink())
            throw std::runtime_error("Refusing a symlink in the author's segment namespace");
        if (std::filesystem::file_size(entry.path()) < HeaderSize) {
            std::filesystem::resize_file(entry.path(), 0);
            continue;
        }
        auto s = scan(entry.path(), impl_->options.maximumSegmentBytes);
        if (s.bucketMs != static_cast<std::uint64_t>(impl_->options.bucketMs))
            throw std::runtime_error("Cannot change bucket duration in an existing author directory");
        // Recover a torn local append before making the file visible to further records.
        if (std::filesystem::file_size(entry.path()) != s.complete)
            std::filesystem::resize_file(entry.path(), s.complete);
        parts[s.bucket] = std::max(parts[s.bucket], s.part);
        for (const auto& e : s.events)
            written.insert(digest(encodeEvent(e)));
    }
    for (const auto& event : impl_->engine.events(true)) {
        if ((event.authorId() != impl_->engine.peerId() &&
             !verifyAuthority(event, impl_->engine.publicKey())) ||
            written.contains(digest(encodeEvent(event))))
            continue;
        const auto bucket = static_cast<std::uint64_t>(event.time.physicalMs / impl_->options.bucketMs);
        auto& part = parts[bucket];
        auto bytes = encodeEvent(event);
        Bytes record;
        put(record, bytes.size(), 4);
        record.insert(record.end(), bytes.begin(), bytes.end());
        const auto hash = unhex(digest(bytes));
        record.insert(record.end(), hash.begin(), hash.end());
        auto path = impl_->options.directory / name(impl_->engine.peerId(), bucket, part);
        if (std::filesystem::exists(path) &&
            std::filesystem::file_size(path) + record.size() > impl_->options.maximumSegmentBytes) {
            if (part == UINT32_MAX)
                throw std::overflow_error("Segment part exhausted");
            path = impl_->options.directory / name(impl_->engine.peerId(), bucket, ++part);
        }
        if (!std::filesystem::exists(path) || std::filesystem::file_size(path) == 0) {
            auto h = header(impl_->engine.publicKey(), impl_->options.bucketMs, bucket, part);
            h.insert(h.end(), record.begin(), record.end());
            write(path, h, false);
            ++report.files;
        } else
            write(path, record, true);
        ++report.accepted;
    }
    return report;
}
SegmentReport FileSegmentSync::importSegments() {
    std::lock_guard guard(impl_->mutex);
    SegmentReport report;
    std::vector<Event> incoming;
    for (const auto& entry : std::filesystem::directory_iterator(impl_->options.directory)) {
        if (!entry.is_regular_file() || entry.is_symlink() || entry.path().extension() != ".cypseg")
            continue;
        try {
            if (std::filesystem::file_size(entry.path()) < HeaderSize) {
                ++report.pending;
                continue;
            }
            auto s = scan(entry.path(), impl_->options.maximumSegmentBytes);
            ++report.files;
            incoming.insert(incoming.end(), std::make_move_iterator(s.events.begin()),
                            std::make_move_iterator(s.events.end()));
        } catch (const std::exception& e) {
            ++report.rejected;
            report.errors.push_back(entry.path().filename().string() + ": " + e.what());
        }
    }
    std::sort(incoming.begin(), incoming.end(), [](const auto& a, const auto& b) {
        return std::tie(a.time, a.author, a.sequence, a.id) < std::tie(b.time, b.author, b.sequence, b.id);
    });
    for (const auto& event : incoming) {
        const auto r = impl_->engine.ingest(event);
        if (r.status == EventStatus::Accepted)
            ++report.accepted;
        else if (r.status == EventStatus::Pending)
            ++report.pending;
        else if (r.status == EventStatus::Rejected) {
            ++report.rejected;
            report.errors.push_back(event.id + ": " + r.reason);
        }
    }
    return report;
}
} // namespace cyptchat
