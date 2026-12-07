// 零碎工具：编码转换
//
// 具体实现放在 platform/utf.h：Windows 用 MultiByteToWideChar，
// POSIX 用手写 UTF-8 ⇄ UTF-32，避免依赖系统 locale。
#pragma once

#include <string>

#include "platform/utf.h"

namespace voxel {

using platform::Utf8ToWide;
using platform::WideToUtf8;

}  // namespace voxel
