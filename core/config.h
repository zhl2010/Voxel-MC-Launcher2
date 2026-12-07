// 配置存取
//
// 便携模式：用户数据默认放在 exe 同目录的 VOXEL\ 下，整个文件夹可以整体拷贝。
// 若该目录不可写（例如装在 Program Files），自动退回 %APPDATA%\Voxel Launcher。

#pragma once

#include <string>
#include <nlohmann/json.hpp>

namespace voxel {

// exe 所在目录；取不到返回空串
std::wstring ExeDir();

// exe 同目录下的 VOXEL；取不到 exe 路径时返回空串
std::wstring PortableDataDir();

// 用户数据目录：
//   1. exe 同目录\VOXEL（可写时）
//   2. %APPDATA%\Voxel Launcher（兜底）
std::wstring UserDataDir();

// 首次进入便携模式时，把 %APPDATA%\Voxel Launcher 下的配置/账户/皮肤
// 搬到便携目录。便携目录已有配置则跳过。
void MigrateLegacyDataIfNeeded();

// %APPDATA%\Voxel Launcher\launcher-config.json
std::wstring ConfigFile();

// 与旧 config-store.js 的 DEFAULT_SETTINGS 逐字段一致
nlohmann::json DefaultSettings();

// 读配置；文件缺失或损坏时返回默认值（绝不因为配置坏了就起不来）
nlohmann::json LoadSettings();

// 原子写入（先写 .tmp 再替换），避免断电留下半个文件
bool SaveSettings(const nlohmann::json& settings);

// 只保留合法键，并把读到的值覆盖到 base 上
nlohmann::json MergeAllowed(const nlohmann::json& patch, const nlohmann::json& base);

}  // namespace voxel
