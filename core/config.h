// 配置存取
//
// 便携模式：用户数据默认放在 exe 同目录的 VOXEL\ 下，整个文件夹可以整体拷贝。
// 若该目录不可写（例如装在 Program Files），自动退回 %APPDATA%\Voxel Launcher。

#pragma once

#include <mutex>
#include <string>
#include <nlohmann/json.hpp>

namespace voxel {

// 实例文件系统全局操作锁：安装/更新/校验/整合包导入/删除/启动准备统一串行，
// 防止删除正在启动的实例、安装写文件与启动读文件互相踩踏。同一线程内可重入。
inline std::recursive_mutex& InstanceOperationMutex() {
    static std::recursive_mutex mutex;
    return mutex;
}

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

// ---- PCL 风格版本隔离 ----
//
// 全局三档（isolationMode）：
//   "off"    不隔离：所有版本共用 .minecraft 根下的 mods / saves / resourcepacks
//   "modded" 只隔离装得下模组的版本（带 Fabric/Forge/NeoForge/Quilt/OptiFine 的实例）
//   "all"    全部隔离
// 单版本可以在 version-meta 里覆盖（isolation = "on" / "off"），对应 PCL 的「单独版本隔离」。
bool VersionLooksModded(const std::wstring& gameDir, const std::string& versionId);

// 这个版本实际要不要用独立运行目录（versions/<id>\）
bool InstanceIsolated(const nlohmann::json& settings, const std::wstring& gameDir,
                      const std::string& versionId);

// 隔离时是 versions/<id>，否则是游戏根目录
std::wstring RuntimeDirFor(const nlohmann::json& settings, const std::wstring& gameDir,
                           const std::string& versionId);

}  // namespace voxel
