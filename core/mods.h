// Modrinth 内容下载：模组 / 资源包 / 光影包。
//
// 三者共用 Modrinth 的 v2 API，区别只在 project_type 与落盘目录：
//   mod          → <gameDir>/mods                     或 <version>/mods
//   resourcepack → <gameDir>/resourcepacks            或 <version>/resourcepacks
//   shader       → <gameDir>/shaderpacks              或 <version>/shaderpacks
//
// 关键设计：安装目标由调用方显式指定（versionId 为空 = 当前选择的版本，
// 否则落到该实例自己的目录），不再隐式跟随"当前选中版本"——
// 用户可以直接给某个实例下载模组，而不必先切换过去。
#pragma once

#include <nlohmann/json.hpp>

#include <atomic>
#include <functional>
#include <string>

namespace voxel {
using InstallProgressFn = std::function<void(const nlohmann::json&)>;
}

namespace voxel::mods {

// 内容类型 → 落盘目录名
std::string DirNameFor(const std::string& projectType);

// 搜索。payload:
//   { query, projectType: mod|resourcepack|shader, gameVersion, loader, limit, offset }
// 返回 { hits: [...], total, query, page, pageSize }
nlohmann::json Search(const nlohmann::json& settings, const nlohmann::json& payload);

// 某项目的可用版本列表。payload: { projectId, gameVersion, loader }
nlohmann::json Versions(const nlohmann::json& settings, const nlohmann::json& payload);

// 安装。payload:
//   { projectId, projectType, versionId, targetVersionId }
// targetVersionId 为空时用启动器当前选择的版本；给出则装进那个实例。
// 返回 { ok, path, fileName, id, projectType, targetVersionId }
nlohmann::json Install(const nlohmann::json& settings, const std::wstring& gameDir,
                       const nlohmann::json& payload, std::atomic<bool>* cancel = nullptr,
                       const InstallProgressFn& progress = {});

// 列出某个目标目录下已安装的内容文件名。目录位置按 PCL 风格的隔离策略决定。
nlohmann::json Installed(const nlohmann::json& settings, const std::wstring& gameDir,
                         const std::string& targetVersionId);

// ---- 本地内容管理（模组 / 资源包 / 光影包）----
// payload: { projectType, targetVersionId }，targetVersionId 非空表示只读该实例自己的目录。
// 返回 { dir, items:[{ name, disabled, size, loader, enabled, selected }] }
//   mods         → disabled 看 .disabled 后缀（与 PCL 一致）
//   resourcepack → enabled 看 options.txt 的 resourcePacks
//   shader       → selected 看 config/iris.properties 的 shaderPack
nlohmann::json LocalList(const nlohmann::json& settings, const std::wstring& gameDir,
                         const nlohmann::json& payload);

// payload: { projectType, targetVersionId, name, enabled }
// mods 走改名，资源包走 options.txt，光影走 iris.properties（启用=选中为当前光影）。
nlohmann::json SetEnabled(const nlohmann::json& settings, const std::wstring& gameDir,
                          const nlohmann::json& payload);

// payload: { projectType, targetVersionId, names:[...] }
nlohmann::json Remove(const nlohmann::json& settings, const std::wstring& gameDir,
                      const nlohmann::json& payload);

// 取项目图标（返回 data URL，避免页面跨域）。payload: { iconUrl }
nlohmann::json Icon(const nlohmann::json& settings, const nlohmann::json& payload);

}  // namespace voxel::mods
