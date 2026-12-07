// 目录选择、游戏目录切换、Java 探测。
//
// 对话框在 Windows 走 IFileOpenDialog（必须在 STA 主线程调用），
// Linux 走 GtkFileChooserNative；因此这几个命令都注册成"同步命令"，由 UI 线程直接执行。
#pragma once

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "platform/os.h"

namespace voxel {

struct JavaInfo {
    std::wstring home;
    std::wstring path;    // Windows 优先 java.exe，POSIX 为 bin/java
    int major = 0;
    std::wstring version;  // release 文件里的原始版本号
};

// 扫描 JAVA_HOME / 注册表（Windows）/ 常见安装目录 / PATH / 游戏目录自带 runtime
std::vector<JavaInfo> DetectJava(const std::wstring& gameDir);

// 按设置与版本要求挑一个 Java；失败时把原因写进 error
JavaInfo SelectJava(const nlohmann::json& settings, const std::wstring& gameDir, int requiredMajor,
                    std::wstring* error);

int SystemMemoryMb();

std::wstring PickFolder(platform::WindowHandle owner, const std::wstring& initial);
std::wstring PickJavaFile(platform::WindowHandle owner);
std::wstring PickPngFile(platform::WindowHandle owner);

// 选择版本自定义图标（PNG）
std::wstring PickIconFile(platform::WindowHandle owner);

// 选择整合包（zip / mrpack）
std::wstring PickZipFile(platform::WindowHandle owner);

namespace detail {

// kind：0=文件夹 1=Java 可执行文件 2=PNG 图片。
// POSIX 下由 GTK 壳在启动时注册；voxel-core 本身不依赖 GTK。
using FilePickerHook = std::wstring (*)(platform::WindowHandle owner,
                                        const std::wstring& initial, int kind);
void SetFilePickerHook(FilePickerHook hook);

}  // namespace detail

}  // namespace voxel
