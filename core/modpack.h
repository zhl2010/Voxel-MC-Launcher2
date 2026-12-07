// 整合包：本地导入 + Modrinth 在线安装。
//
// 支持两种来源：
//   1. Modrinth 的 .mrpack（内部有 modrinth.index.json，声明了 mc 版本、加载器、
//      每个文件的下载地址和哈希，以及 overrides/ 覆盖目录）
//   2. 普通整合包 zip（只有 mods/ config/ 这类目录，没有清单）
//
// 落地模型和 PCL 一致：整合包 = 一个独立实例目录 versions/<名字>，
// 里面是 mods/ config/ 等真实文件，外加一份 voxel-modpack.json 记录来源，
// 方便以后显示"这是哪个整合包"。
#pragma once

#include <nlohmann/json.hpp>

#include <atomic>
#include <functional>
#include <string>

namespace voxel::modpack {

using ProgressFn = std::function<void(const nlohmann::json&)>;

// 本地 zip 导入。customName 为空时用整合包清单里的名字/文件名。
// 返回 { ok, id, name, loader, gameVersion, files, fromManifest }
nlohmann::json Import(const nlohmann::json& settings, const std::wstring& gameDir,
                      const std::wstring& zipPath, const std::string& customName,
                      std::atomic<bool>* cancel, const ProgressFn& progress);

// Modrinth 在线安装。versionId 为空时取该项目最新适配版本。
nlohmann::json InstallOnline(const nlohmann::json& settings, const std::wstring& gameDir,
                             const std::string& projectId, const std::string& versionId,
                             const std::string& customName, std::atomic<bool>* cancel,
                             const ProgressFn& progress);

// 本地已装整合包列表（读 instances 里的 voxel-modpack.json）
nlohmann::json Installed(const std::wstring& gameDir);

}  // namespace voxel::modpack