// 在线账户皮肤/头像获取。
//
// 两条数据源，按账户类型选：
//   1. 账户令牌直连（最准）：Microsoft → /minecraft/profile/skins（带 Bearer）；
//      Yggdrasil  → <server>/sessionserver/session/minecraft/profile/<uuid>（签名纹理）
//   2. 公开渲染服务兜底：Crafatar 按 UUID 出头像，无需令牌，覆盖面最广。
//
// 界面上只用到 8×8 的头部，所以返回的是裁好的头像 data URL，不是整张皮肤。
#pragma once

#include <nlohmann/json.hpp>
#include <string>

#include "core/auth.h"

namespace voxel::skin {

// 取得该账户的头像（data URL）。取不到返回空串。
// 离线账户直接返回空——由调用方回退到内置 Steve / Alex。
std::string OnlineFaceDataUrl(const nlohmann::json& settings, const Account& account);

// 取得整张皮肤 PNG（data URL），用于将来做换肤预览；取不到返回空串。
std::string OnlineSkinDataUrl(const nlohmann::json& settings, const Account& account);

// 把账户上传的本地皮肤铺进实例，让游戏里真的能看见。
//
// 游戏本身不会读启动器的 skins 目录，这里落到通用皮肤补丁（CustomSkinLoader）
// 约定的位置：<runtimeDir>/CustomSkinLoader/LocalSkin/skins/<玩家名>.png。
// 补丁模组由调用方负责安装；没装补丁时这一步只是写文件，不会报错。
// 返回 true 表示账户有自定义皮肤并且已铺好；false 表示没有自定义皮肤
// （同时会把上一次留下的文件清掉，免得换账户后还显示别人的皮肤）。
bool PrepareGameSkin(const std::wstring& runtimeDir, const Account& account);

// 版本实例对应的原版版本号（loader 版本取 json 里的 inheritsFrom）。
// 用于给补丁模组挑一个适配当前版本的构建；取不到时返回 versionId 本身。
std::string BaseGameVersion(const std::wstring& gameDir, const std::string& versionId);

// 本地皮肤模组在 Modrinth 上的项目 ID（CustomSkinLoader）。
inline constexpr const char* kSkinModProjectId = "idMHQ4n2";

}  // namespace voxel::skin
