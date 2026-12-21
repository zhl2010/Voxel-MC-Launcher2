#ifndef _WIN32
#define _GNU_SOURCE  // posix_spawn_file_actions_addchdir_np
#endif

#include "platform/process.h"

#include "platform/utf.h"

#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <csignal>
#include <cstring>
#include <string>
#include <vector>

extern char** environ;

namespace voxel::platform {
namespace {

int FdOf(void* output) { return static_cast<int>(reinterpret_cast<std::intptr_t>(output)); }

// posix_spawn 只有在支持的平台上才带 addchdir_np；bionic（Termux）、musl 与老 glibc 都没有，
// 这时 fork 一份自己 chdir 再 exec。子进程里只调用 async-signal-safe 的函数。
bool SpawnForked(const std::string& exe, char* const* argv, const std::string& cwd, int stdoutFd,
                 pid_t* pidOut) {
    const pid_t pid = fork();
    if (pid < 0) return false;
    if (pid == 0) {
        setpgid(0, 0);
        if (chdir(cwd.c_str()) != 0) _exit(127);
        if (dup2(stdoutFd, STDOUT_FILENO) < 0 || dup2(stdoutFd, STDERR_FILENO) < 0) _exit(127);
        if (stdoutFd > STDERR_FILENO) close(stdoutFd);
        execvp(exe.c_str(), argv);
        _exit(127);
    }
    *pidOut = pid;
    return true;
}

}  // namespace

bool SpawnCaptured(const std::wstring& exe, const std::vector<std::wstring>& args,
                   const std::wstring& cwd, ChildProcess* out, std::wstring* error) {
    int fds[2] = {-1, -1};
    if (pipe(fds) != 0) {
        if (error) *error = L"无法创建输出管道";
        return false;
    }

    // posix_spawn 要求 argv 以空指针结尾，且字符串生命周期覆盖整个调用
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
    constexpr bool kHaveAddChdir = true;
    if (!cwdText.empty()) posix_spawn_file_actions_addchdir_np(&actions, cwdText.c_str());
#else
    // bionic / musl / 老 glibc 上没有这个扩展，连符号都不存在，必须整段编译掉
    constexpr bool kHaveAddChdir = false;
#endif

    pid_t pid = 0;

    // 工作目录没法交给 posix_spawn 时走 fork：安卓 / Termux 会落到这条路径上，
    // 少了 chdir，java 的工作目录会停在启动器自己的目录，相对路径的资源和存档全找错。
    if (!cwdText.empty() && !kHaveAddChdir) {
        posix_spawn_file_actions_destroy(&actions);
        const bool forked = SpawnForked(exeText, argv.data(), cwdText, fds[1], &pid);
        const int forkErrno = errno;
        close(fds[1]);
        if (!forked) {
            close(fds[0]);
            if (error) {
                *error = L"无法启动 " + exe + L"（" + Utf8ToWide(std::strerror(forkErrno)) + L"）";
            }
            return false;
        }
        out->process = static_cast<ProcessHandle>(pid);
        out->output = reinterpret_cast<void*>(static_cast<std::intptr_t>(fds[0]));
        out->pid = static_cast<int>(pid);
        return true;
    }

    posix_spawnattr_t attributes;
    posix_spawnattr_init(&attributes);
    // 新进程组：取消时能一次杀掉 java 派生的所有子进程
    posix_spawnattr_setpgroup(&attributes, 0);
    posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP);

    const int rc = posix_spawnp(&pid, exeText.c_str(), &actions, &attributes, argv.data(), environ);

    posix_spawn_file_actions_destroy(&actions);
    posix_spawnattr_destroy(&attributes);
    close(fds[1]);

    if (rc != 0) {
        close(fds[0]);
        if (error) {
            *error = L"无法启动 " + exe + L"（" + Utf8ToWide(std::strerror(rc)) + L"）";
        }
        return false;
    }

    out->process = static_cast<ProcessHandle>(pid);
    out->output = reinterpret_cast<void*>(static_cast<std::intptr_t>(fds[0]));
    out->pid = static_cast<int>(pid);
    return true;
}

int ReadCaptured(void* output, char* buffer, int size) {
    for (;;) {
        const ssize_t got = read(FdOf(output), buffer, static_cast<size_t>(size));
        if (got < 0 && errno == EINTR) continue;
        if (got < 0) return -1;
        return static_cast<int>(got);
    }
}

bool WaitProcess(ProcessHandle process, int timeoutMs, int* exitCode, bool* timedOut) {
    if (timedOut) *timedOut = false;
    const pid_t pid = static_cast<pid_t>(process);
    int status = 0;

    if (timeoutMs < 0) {
        for (;;) {
            const pid_t got = waitpid(pid, &status, 0);
            if (got == pid) break;
            if (got < 0 && errno == EINTR) continue;
            return false;
        }
    } else {
        int waited = 0;
        for (;;) {
            const pid_t got = waitpid(pid, &status, WNOHANG);
            if (got == pid) break;
            if (got < 0 && errno != EINTR) return false;
            if (waited >= timeoutMs) {
                if (timedOut) *timedOut = true;
                return true;
            }
            usleep(10 * 1000);
            waited += 10;
        }
    }

    if (WIFEXITED(status)) {
        if (exitCode) *exitCode = WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
        if (exitCode) *exitCode = 128 + WTERMSIG(status);
    }
    return true;
}

void TerminateProcessHandle(ProcessHandle process) {
    const pid_t pid = static_cast<pid_t>(process);
    if (pid <= 0) return;
    // SpawnCaptured 把子进程放进独立进程组，负 pid 一次发给整组
    kill(-pid, SIGTERM);
    usleep(200 * 1000);
    kill(-pid, SIGKILL);
    kill(pid, SIGKILL);
}

void CloseProcess(ChildProcess& child) {
    if (child.output) {
        close(FdOf(child.output));
        child.output = nullptr;
    }
    child.process = kInvalidProcess;
}

}  // namespace voxel::platform
