#include "platform/process.h"

#include "../core/proc.h"

#include <windows.h>

#include <algorithm>

namespace voxel::platform {
namespace {

std::wstring Quote(const std::wstring& arg) {
    // Java 的 @argfile 必须写成 @"路径"：先给路径加引号，再在引号前补 @
    if (arg.size() > 1 && arg.front() == L'@') {
        return L"@" + voxel::proc::Quote(arg.substr(1));
    }
    return voxel::proc::Quote(arg);
}

}  // namespace

bool SpawnCaptured(const std::wstring& exe, const std::vector<std::wstring>& args,
                   const std::wstring& cwd, ChildProcess* out, std::wstring* error) {
    SECURITY_ATTRIBUTES attributes{};
    attributes.nLength = sizeof(attributes);
    attributes.bInheritHandle = TRUE;

    HANDLE readPipe = nullptr;
    HANDLE writePipe = nullptr;
    if (!CreatePipe(&readPipe, &writePipe, &attributes, 0)) {
        if (error) *error = L"无法创建输出管道";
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

    PROCESS_INFORMATION process{};
    // 游戏要脱离启动器：加 CREATE_NEW_PROCESS_GROUP，并尽量从作业对象里 breakaway，
    // 这样关掉启动器（或被作业对象回收）时游戏进程不会被一起带走。
    // 有些环境不允许 breakaway，失败时退回不带该标志的普通创建。
    DWORD flags = CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP;
    BOOL created = CreateProcessW(exe.c_str(), commandLine.data(), nullptr, nullptr, TRUE,
                                  flags | CREATE_BREAKAWAY_FROM_JOB, nullptr,
                                  cwd.empty() ? nullptr : cwd.c_str(), &startup, &process);
    if (!created) {
        created = CreateProcessW(exe.c_str(), commandLine.data(), nullptr, nullptr, TRUE, flags,
                                 nullptr, cwd.empty() ? nullptr : cwd.c_str(), &startup, &process);
    }
    CloseHandle(writePipe);
    if (!created) {
        CloseHandle(readPipe);
        if (error) *error = L"无法启动 " + exe + L"（错误码 " + std::to_wstring(GetLastError()) + L"）";
        return false;
    }
    CloseHandle(process.hThread);

    out->process = process.hProcess;
    out->output = readPipe;
    out->pid = static_cast<int>(process.dwProcessId);
    return true;
}

int ReadCaptured(void* output, char* buffer, int size) {
    DWORD read = 0;
    if (!ReadFile(static_cast<HANDLE>(output), buffer, static_cast<DWORD>(size), &read, nullptr)) {
        return -1;
    }
    return static_cast<int>(read);
}

bool WaitProcess(ProcessHandle process, int timeoutMs, int* exitCode, bool* timedOut) {
    if (timedOut) *timedOut = false;
    const DWORD wait = WaitForSingleObject(process, timeoutMs < 0 ? INFINITE : static_cast<DWORD>(timeoutMs));
    if (wait == WAIT_TIMEOUT) {
        if (timedOut) *timedOut = true;
        return true;
    }
    DWORD code = 0;
    if (!GetExitCodeProcess(process, &code)) return false;
    if (exitCode) *exitCode = static_cast<int>(code);
    return true;
}

void TerminateProcessHandle(ProcessHandle process) {
    if (process) TerminateProcess(process, 1);
}

void CloseProcess(ChildProcess& child) {
    if (child.output) {
        CloseHandle(static_cast<HANDLE>(child.output));
        child.output = nullptr;
    }
    if (child.process) {
        CloseHandle(child.process);
        child.process = kInvalidProcess;
    }
}

}  // namespace voxel::platform
