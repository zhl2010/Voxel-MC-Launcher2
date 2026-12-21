// 宿主环境识别：CPU 架构、是否运行在 Android 的 Termux 里。
//
// 只影响两件事：
//   1. 默认目录。Termux 的可执行文件在 $PREFIX/bin（PREFIX=/data/data/com.termux/files/usr），
//      按「exe 同级 VOXEL / .minecraft」的便携规则会把数据塞进 bin 目录，必须换到 $HOME。
//   2. natives 分类器。aarch64 要 linux-arm64 的原生库，而 Mojang 的版本清单里没有这个分类器，
//      只能按 maven 坐标自己去拼地址。
#pragma once

#include <cstdlib>
#include <string>

namespace voxel::platform {

// 编译期架构：判断要不要换 arm64 原生库。aarch64 二进制必然运行在 aarch64 上，
// 所以在 proot 的 Debian 里这个常量同样成立。
#if defined(__aarch64__) || defined(_M_ARM64)
inline constexpr bool kHostArm64 = true;
#else
inline constexpr bool kHostArm64 = false;
#endif

// Termux 的 PREFIX 形如 /data/data/com.termux/files/usr。
// proot-distro 登录后 PREFIX 会变成 /usr，这里自然返回 false——那已经是普通 Linux 了。
inline bool IsTermux() {
#ifdef _WIN32
    return false;
#else
    const char* prefix = std::getenv("PREFIX");
    if (!prefix || !*prefix) return false;
    return std::string(prefix).find("com.termux") != std::string::npos;
#endif
}

}  // namespace voxel::platform
