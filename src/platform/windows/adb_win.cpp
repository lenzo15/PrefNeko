#include "adb_win.hpp"

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <stdexcept>

namespace {
volatile LONG stopping = 0;
BOOL WINAPI ctrlHandler(DWORD event) {
    if (event != CTRL_C_EVENT && event != CTRL_BREAK_EVENT) return FALSE;
    InterlockedExchange(&stopping, 1);
    return TRUE;
}

struct Handle {
    HANDLE value{};
    Handle() = default;
    explicit Handle(HANDLE h) : value(h) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { close(); }
    void close() {
        if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value);
        value = nullptr;
    }
};

std::wstring wide(std::string_view text) {
    if (text.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (size == 0) throw std::runtime_error("Cannot convert ADB command to UTF-16.");
    std::wstring result(size, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size);
    return result;
}

// Encode one argument for Windows' usual CRT command-line parsing.
std::wstring quote(const std::wstring& arg) {
    std::wstring result(1, L'"');
    std::size_t slashes = 0;
    for (const auto ch : arg) {
        if (ch == L'\\') { ++slashes; continue; }
        result.append(ch == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        result += ch;
        slashes = 0;
    }
    result.append(slashes * 2, L'\\');
    return result + L'"';
}
}  // namespace

bool interrupted() { return InterlockedCompareExchange(&stopping, 0, 0) != 0; }
void installInterruptHandler() { SetConsoleCtrlHandler(ctrlHandler, TRUE); }

Adb::Adb() {
    std::wstring buffer(32768, L'\0');
    const DWORD n = SearchPathW(nullptr, L"adb.exe", nullptr, static_cast<DWORD>(buffer.size()), buffer.data(), nullptr);
    if (!n || n >= buffer.size()) throw std::runtime_error("adb.exe was not found on PATH.");
    buffer.resize(n);
    path_ = std::move(buffer);
}

AdbResult Adb::shell(const std::string& serial, std::string_view command, std::stop_token stop, bool ignoreInterrupt) const {
    return run({"-s", serial, "shell", std::string(command)}, stop, ignoreInterrupt);
}

AdbResult Adb::run(const std::vector<std::string>& args, std::stop_token stop, bool ignoreInterrupt) const {
    if (stop.stop_requested() || (!ignoreInterrupt && interrupted())) return {false, "Stopped."};
    // Only the child should inherit the write end. Serialize creation so concurrent
    // ADB invocations cannot keep one another's write handles open.
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    PROCESS_INFORMATION pi{};
    Handle read, write, devNull;
    std::wstring cmd = quote(path_);
    for (const auto& a : args) cmd += L' ' + quote(wide(a));
    {
        static SRWLOCK spawnLock = SRWLOCK_INIT;
        AcquireSRWLockExclusive(&spawnLock);
        const bool pipeOk = CreatePipe(&read.value, &write.value, &sa, 0) &&
                            SetHandleInformation(read.value, HANDLE_FLAG_INHERIT, 0);
        if (pipeOk) devNull.value = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                              &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        startup.hStdInput = devNull.value;
        startup.hStdOutput = startup.hStdError = write.value;
        const bool created = pipeOk && devNull.value != INVALID_HANDLE_VALUE &&
            CreateProcessW(path_.c_str(), cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                           nullptr, nullptr, &startup, &pi);
        write.close();
        devNull.close();
        ReleaseSRWLockExclusive(&spawnLock);
        if (!created) return {false, "Cannot start adb.exe."};
    }
    Handle child(pi.hProcess), thread(pi.hThread);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    std::string output;
    for (;;) {
        if (stop.stop_requested() || (!ignoreInterrupt && interrupted()) || std::chrono::steady_clock::now() >= deadline) {
            TerminateProcess(child.value, 1);
            return {false, "ADB command stopped or timed out."};
        }
        DWORD ready = 0;
        if (PeekNamedPipe(read.value, nullptr, 0, nullptr, &ready, nullptr) && ready > 0) {
            char buffer[8192];
            DWORD n = 0;
            if (ReadFile(read.value, buffer, std::min<DWORD>(sizeof(buffer), ready), &n, nullptr) && n) {
                output.append(buffer, n);
                if (output.size() > 4 * 1024 * 1024) {
                    TerminateProcess(child.value, 1);
                    return {false, "ADB output exceeded the monitor's limit."};
                }
                continue;
            }
        }
        if (WaitForSingleObject(child.value, 0) == WAIT_OBJECT_0) {
            // A final write may have arrived between the peek and process exit.
            if (PeekNamedPipe(read.value, nullptr, 0, nullptr, &ready, nullptr) && ready > 0) continue;
            DWORD exitCode = 1;
            GetExitCodeProcess(child.value, &exitCode);
            return {exitCode == 0, std::move(output)};
        }
        Sleep(10);
    }
}
