#pragma once
#include <filesystem>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace cyptchat::detail {
/// A cache has one live provider/writer. The OS releases this lock on process death.
class CacheLock {
  public:
    explicit CacheLock(const std::filesystem::path& directory) {
        const auto path = directory / ".attachments.lock";
#ifdef _WIN32
        handle_ = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                              OPEN_ALWAYS, FILE_ATTRIBUTE_HIDDEN, nullptr);
        if (handle_ == INVALID_HANDLE_VALUE)
            throw std::runtime_error("Attachment cache already has an active provider");
#else
        handle_ = ::open(path.c_str(), O_CREAT | O_RDWR, 0600);
        if (handle_ < 0 || flock(handle_, LOCK_EX | LOCK_NB) != 0) {
            if (handle_ >= 0)
                ::close(handle_);
            throw std::runtime_error("Attachment cache already has an active provider");
        }
#endif
    }
    ~CacheLock() {
#ifdef _WIN32
        CloseHandle(handle_);
#else
        flock(handle_, LOCK_UN);
        ::close(handle_);
#endif
    }
    CacheLock(const CacheLock&) = delete;
    CacheLock& operator=(const CacheLock&) = delete;

  private:
#ifdef _WIN32
    HANDLE handle_{INVALID_HANDLE_VALUE};
#else
    int handle_{-1};
#endif
};
} // namespace cyptchat::detail
