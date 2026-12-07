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

// 零依赖方案：把皮肤做成一资源包，直接替换游戏内置的那几套默认皮肤贴图，
// 再把它写进 options.txt 的资源包列表。原版版本也能看见，不需要任何模组。
//
// 代价（与 PCL 那套换贴图一样）：只在本机屏幕生效，联机时别人看你还是默认皮肤，
// 而且同一套贴图会被所有"没设皮肤"的玩家共用。
// 返回 true 表示资源包已铺好；false 表示当前账户没有自定义皮肤（同时会撤掉旧包）。
bool WriteLocalSkinPack(const std::wstring& runtimeDir, const std::wstring& gameDir,
                        const std::string& versionId, const Account& account);

}  // namespace voxel::skin
