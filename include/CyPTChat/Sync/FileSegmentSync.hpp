#pragma once
#include <CyPTChat/Core/Engine.hpp>

namespace cyptchat {
struct SegmentOptions {
    std::filesystem::path directory;
    std::int64_t bucketMs{3600000};
    std::size_t maximumSegmentBytes{16 * 1024 * 1024};
};
struct SegmentReport {
    std::size_t files{}, accepted{}, pending{}, rejected{};
    std::vector<std::string> errors;
};
/// Append records grouped by author/time bucket/size part. Only the local identity writes its files.
/// An exclusive OS file lock rejects a second writer. Never sync the SQLite database or identity seed.
/// Syncthing must map each author identity to exactly one device; cloned identities violate this contract.
class FileSegmentSync {
  public:
    FileSegmentSync(Engine&, SegmentOptions);
    ~FileSegmentSync();
    FileSegmentSync(const FileSegmentSync&) = delete;
    FileSegmentSync& operator=(const FileSegmentSync&) = delete;
    [[nodiscard]] SegmentReport exportLocal();
    /// Truncated final records are deferred until the next import; damaged complete records are rejected.
    [[nodiscard]] SegmentReport importSegments();

  private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace cyptchat
