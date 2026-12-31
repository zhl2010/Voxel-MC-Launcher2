// 宿主环境识别：CPU 架构。
//
// natives 分类器：aarch64 要 *-arm64 的原生库，而 Mojang 的版本清单里没有这个分类器，
// 只能按 maven 坐标自己去拼地址。
#pragma once

namespace voxel::platform {

// 编译期架构：判断要不要换 arm64 原生库。aarch64 二进制必然运行在 aarch64 上。
#if defined(__aarch64__) || defined(_M_ARM64)
inline constexpr bool kHostArm64 = true;
#else
inline constexpr bool kHostArm64 = false;
#endif

}  // namespace voxel::platform
