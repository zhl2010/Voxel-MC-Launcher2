#ifndef _WIN32
#define _GNU_SOURCE  // posix_spawn_file_actions_addchdir_np
#endif

#include "proc.h"

#include "util.h"

#ifdef _WIN32

#include <windows.h>
#include <algorithm>

namespace voxel::proc {

std::wstring Quote(const std::wstring& arg) {
    if (arg.empty()) return L"\"\"";
    if (arg.find_first_of(L" \t\"") == std::wstring::npos) return arg;

    std::wstring out = L"\"";
    int backslashes = 0;
    for (wchar_t ch : arg) {
        if (ch == L'\\') {
            ++backslashes;
            continue;
        }
        if (ch == L'"') {
            out.append(static_cast<size_t>(backslashes * 2 + 1), L'\\');
            out.push_back(ch);
            backslashes = 0;
            continue;
        }
        out.append(static_cast<size_t>(backslashes), L'\\');
        backslashes = 0;
        out.push_back(ch);
    }
    out.append(static_cast<size_t>(backslashes * 2), L'\\');
    out.push_back(L'"');
    return out;
}

bool RunCapture(const std::wstring& exe, const std::vector<std::wstring>& args,
                const std::wstring& cwd, int timeoutMs, int* exitCode, std::wstring* error,
                std::string* outputText) {
    SECURITY_ATTRIBUTES attributes{};
    attributes.nLength = sizeof(attributes);
    attributes.bInheritHandle = TRUE;

    HANDLE readPipe = nullptr;
    HANDLE writePipe = nullptr;
    if (!CreatePipe(&readPipe, &writePipe, &attributes, 0)) {
        if (error) *error = L"创建管道失败";
        return false;
    }
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);

    std::wstring commandLine = Quote(exe);
    for (const auto& arg : args) commandLine += L" " + Quote(arg);

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = writePipe;
    startup.hStdError = writePipe;
    startup.hStdInput = nullptr;

    PROCESS_INFORMATION info{};
    const BOOL created = CreateProcessW(exe.c_str(), commandLine.data(), nullptr, nullptr, TRUE,
                                        CREATE_NO_WINDOW, nullptr, cwd.empty() ? nullptr : cwd.c_str(),
                                        &startup, &info);
    CloseHandle(writePipe);
    if (!created) {
        CloseHandle(readPipe);
        if (error) *error = L"无法启动 " + exe + L"（错误码 " + std::to_wstring(GetLastError()) + L"）";
        return false;
    }

    // 输出只用于诊断。这里不能直接 ReadFile 读到 EOF：子进程如果派生出孙进程
    // （bInheritHandles=TRUE，孙进程也握着写端），ReadFile 会永久阻塞，
    // timeoutMs 就形同虚设。改成"有数据就读、没数据看进程还在不在"的轮询。
    const DWORD deadline = GetTickCount() + timeoutMs;
    std::string output;
    char buffer[4096];
    bool timedOut = false;

    auto drainOnce = [&]() -> bool {
        DWORD available = 0;
        if (!PeekNamedPipe(readPipe, nullptr, 0, nullptr, &available, nullptr)) return false;
        if (available == 0) return false;
        DWORD read = 0;
        const DWORD want = available < sizeof(buffer) ? available : sizeof(buffer);
        if (!ReadFile(readPipe, buffer, want, &read, nullptr) || read == 0) return false;
        if (output.size() < 64 * 1024) output.append(buffer, read);
        return true;
    };

    for (;;) {
        if (drainOnce()) continue;
        if (WaitForSingleObject(info.hProcess, 0) == WAIT_OBJECT_0) break;
        if (GetTickCount() > deadline) {
            timedOut = true;
            break;
        }
        Sleep(10);
    }
    if (!timedOut) {
        while (drainOnce()) {
        }
    }
    CloseHandle(readPipe);

    if (timedOut) {
        TerminateProcess(info.hProcess, 1);
        CloseHandle(info.hThread);
        CloseHandle(info.hProcess);
        if (error) *error = L"命令超时：" + exe;
        return false;
    }

    DWORD code = 0;
    GetExitCodeProcess(info.hProcess, &code);
    CloseHandle(info.hThread);
    CloseHandle(info.hProcess);

    if (outputText) *outputText = output;
    if (exitCode) *exitCode = static_cast<int>(code);
    if (code != 0) {
        if (error) *error = exe + L" 返回错误码 " + std::to_wstring(code);
        return false;
    }
    return true;
}

}  // namespace voxel::proc

#else  // ---------------------------------------------------------------- POSIX

#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <csignal>
#include <cstring>
#include <cwctype>
#include <string>
#include <vector>

extern char** environ;

namespace voxel::proc {
namespace {

bool NeedsQuote(wchar_t ch) {
    return !(iswalnum(ch) || ch == L'_' || ch == L'-' || ch == L'.' || ch == L'/' ||
             ch == L':' || ch == L'+' || ch == L',' || ch == L'=' || ch == L'@');
}

}  // namespace

std::wstring Quote(const std::wstring& arg) {
    if (arg.empty()) return L"''";
    bool plain = true;
    for (const wchar_t ch : arg) {
        if (NeedsQuote(ch)) {
            plain = false;
            break;
        }
    }
    if (plain) return arg;

    std::wstring out = L"'";
    for (const wchar_t ch : arg) {
        if (ch == L'\'') {
            out += L"'\\''";
        } else {
            out.push_back(ch);
        }
    }
    out.push_back(L'\'');
    return out;
}

bool RunCapture(const std::wstring& exe, const std::vector<std::wstring>& args,
                const std::wstring& cwd, int timeoutMs, int* exitCode, std::wstring* error,
                std::string* outputText) {
    int fds[2] = {-1, -1};
    if (pipe(fds) != 0) {
        if (error) *error = L"创建管道失败";
        return false;
    }

    std::vector<std::string> storage;
    storage.reserve(args.size() + 1);
    const std::string exeText = WideToUtf8(exe);
    storage.push_back(exeText);
    for (const auto& arg : args) storage.push_back(WideToUtf8(arg));

    std::vector<char*> argv;
    argv.reserve(storage.size() + 1);
    for (auto& item : storage) argv.push_back(item.data());
    argv.push_back(nullptr);

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, fds[1], STDOUT_FILENO);
    posix_spawn_file_actions_adddup2(&actions, fds[1], STDERR_FILENO);
    posix_spawn_file_actions_addclose(&actions, fds[0]);
    posix_spawn_file_actions_addclose(&actions, fds[1]);

    const std::string cwdText = WideToUtf8(cwd);
#if defined(__GLIBC__) && (__GLIBC__ > 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 29))
    if (!cwdText.empty()) posix_spawn_file_actions_addchdir_np(&actions, cwdText.c_str());
#endif

    posix_spawnattr_t attributes;
    posix_spawnattr_init(&attributes);
    posix_spawnattr_setpgroup(&attributes, 0);
    posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP);

    pid_t pid = 0;
    const int rc = posix_spawnp(&pid, exeText.c_str(), &actions, &attributes, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    posix_spawnattr_destroy(&attributes);
    close(fds[1]);

    if (rc != 0) {
        close(fds[0]);
        if (error) *error = L"无法启动 " + exe + L"（" + Utf8ToWide(std::strerror(rc)) + L"）";
        return false;
    }

    const int deadline = timeoutMs;
    int waited = 0;
    char buffer[4096];
    bool exited = false;
    int status = 0;

    for (;;) {
        pollfd entry{fds[0], POLLIN, 0};
        const int ready = poll(&entry, 1, 50);
        if (ready > 0 && (entry.revents & (POLLIN | POLLHUP))) {
            const ssize_t got = read(fds[0], buffer, sizeof(buffer));
            if (got > 0) {
                if (outputText) outputText->append(buffer, static_cast<size_t>(got));
                continue;
            }
            if (got < 0 && errno == EINTR) continue;
        }

        const pid_t got = waitpid(pid, &status, WNOHANG);
        if (got == pid) {
            exited = true;
            break;
        }
        if (got < 0 && errno != EINTR) break;

        waited += 50;
        if (deadline >= 0 && waited >= deadline) break;
    }

    close(fds[0]);

    if (!exited) {
        kill(-pid, SIGTERM);
        usleep(200 * 1000);
        kill(-pid, SIGKILL);
        waitpid(pid, &status, 0);
        if (error) *error = L"命令超时：" + exe;
        return false;
    }

    int code = 0;
    if (WIFEXITED(status)) {
        code = WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
        code = 128 + WTERMSIG(status);
    }

    if (exitCode) *exitCode = code;
    if (code != 0) {
        if (error) *error = exe + L" 返回错误码 " + std::to_wstring(code);
        return false;
    }
    return true;
}

}  // namespace voxel::proc

#endif
