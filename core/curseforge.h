// CurseForge 官方 API（需要 x-api-key）：模组/资源包/光影包的内容搜索、文件列表与安装。
#pragma once

#include <nlohmann/json.hpp>

#include <atomic>
#include <functional>
#include <string>

namespace voxel::mods {
using InstallProgressFn = std::function<void(const nlohmann::json&)>;
}

namespace voxel::curseforge {

nlohmann::json Search(const nlohmann::json& settings, const nlohmann::json& payload);
nlohmann::json Versions(const nlohmann::json& settings, const nlohmann::json& payload);
nlohmann::json Install(const nlohmann::json& settings, const std::wstring& gameDir,
                       const nlohmann::json& payload, std::atomic<bool>* cancel = nullptr,
                       const voxel::mods::InstallProgressFn& progress = {});

}  // namespace voxel::curseforge
