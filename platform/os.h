// 平台基础类型与时间工具。
//
// 目标：让 core/net/launch 只依赖本头文件，而不直接包含 <windows.h>。
// Windows 上 WindowHandle 是 HWND、ProcessHandle 是 HANDLE；
// POSIX 上 WindowHandle 是 GtkWindow*（void*），ProcessHandle 是 pid。
#pragma once

#include <cstdint>
#include <chrono>
#include <string>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#include <climits>
#include <cstdlib>
#endif

namespace voxel::platform {

#ifdef _WIN32
using WindowHandle = HWND;
using ProcessHandle = HANDLE;
inline constexpr ProcessHandle kInvalidProcess = nullptr;
#else
using WindowHandle = void*;
using ProcessHandle = long long;
inline constexpr ProcessHandle kInvalidProcess = 0;
#endif

// 单调时钟毫秒数，只用于计算时间差 / 生成临时文件名，不代表真实时间。
inline std::uint64_t NowMs() {
    using namespace std::chrono;
    return static_cast<std::uint64_t>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

inline void SleepMs(int ms) {
    if (ms <= 0) return;
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

inline int CurrentProcessId() {
#ifdef _WIN32
    return static_cast<int>(GetCurrentProcessId());
#else
    return static_cast<int>(getpid());
#endif
}

// 当前可执行文件的完整路径；取不到时返回空串。
inline std::wstring ExePath();

}  // namespace voxel::platform

#include "platform/utf.h"

namespace voxel::platform {

inline std::wstring ExePath() {
#ifdef _WIN32
    wchar_t buffer[32768]{};
    const DWORD length = GetModuleFileNameW(nullptr, buffer, 32768);
    if (length == 0 || length >= 32768) return std::wstring();
    return std::wstring(buffer, length);
#elif defined(__APPLE__)
    // macOS 没有 /proc/self/exe：用 dyld 取得可执行路径并解析符号链接；
    // .app 包内即 .../Voxel Launcher.app/Contents/MacOS/voxel-launcher-macos。
    char raw[PATH_MAX]{};
    uint32_t size = sizeof(raw);
    if (_NSGetExecutablePath(raw, &size) != 0) return std::wstring();
    char resolved[PATH_MAX]{};
    if (realpath(raw, resolved)) return Utf8ToWide(std::string(resolved));
    return Utf8ToWide(std::string(raw));
#else
    char buffer[4096]{};
    const ssize_t length = readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
    if (length <= 0) return std::wstring();
    return Utf8ToWide(std::string(buffer, static_cast<size_t>(length)));
#endif
}

}  // namespace voxel::platform
