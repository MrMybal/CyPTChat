#pragma once
#include <filesystem>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <csignal>
#include <sys/wait.h>
#include <unistd.h>
#endif

class CrashProcess {
  public:
    CrashProcess(const std::filesystem::path& executable, const std::filesystem::path& directory,
                 bool paused = false) {
#ifdef _WIN32
        const auto mode = paused ? L"--attachment-paused-crash-writer" : L"--attachment-crash-writer";
        std::wstring command =
            L"\"" + executable.native() + L"\" " + mode + L" \"" + directory.native() + L"\"";
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION info{};
        if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                            nullptr, nullptr, &startup, &info))
            throw std::runtime_error("Cannot launch attachment crash-test child");
        CloseHandle(info.hThread);
        process_ = info.hProcess;
#else
        process_ = fork();
        if (process_ < 0)
            throw std::runtime_error("Cannot fork attachment crash-test child");
        if (!process_) {
            execl(executable.c_str(), executable.c_str(),
                  paused ? "--attachment-paused-crash-writer" : "--attachment-crash-writer",
                  directory.c_str(), static_cast<char*>(nullptr));
            _exit(127);
        }
#endif
    }
    void kill() {
#ifdef _WIN32
        if (process_) {
            TerminateProcess(process_, 86);
            WaitForSingleObject(process_, 10000);
            CloseHandle(process_);
            process_ = nullptr;
        }
#else
        if (process_ > 0) {
            ::kill(process_, SIGKILL);
            waitpid(process_, nullptr, 0);
            process_ = -1;
        }
#endif
    }
    ~CrashProcess() { kill(); }
    CrashProcess(const CrashProcess&) = delete;
    CrashProcess& operator=(const CrashProcess&) = delete;

  private:
#ifdef _WIN32
    HANDLE process_{};
#else
    pid_t process_{-1};
#endif
};
