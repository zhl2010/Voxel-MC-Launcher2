#include "assets.h"

#include <windows.h>

namespace {

// ID 必须与 resources.rc 保持一致。
struct AssetEntry {
    int id;
    const wchar_t* name;
    const wchar_t* mime;
};

const AssetEntry kAssets[] = {
    {101, L"index.html", L"text/html; charset=utf-8"},
    {102, L"styles.css", L"text/css; charset=utf-8"},
    {103, L"app.js", L"application/javascript; charset=utf-8"},
    {104, L"voxel-api.js", L"application/javascript; charset=utf-8"},
    // 应用图标：界面里当 logo 用，和 exe 图标是同一张图
    {105, L"icon.png", L"image/png"},
    // 默认皮肤（史蒂夫 / 爱丽克丝），没上传皮肤时随机挑一张裁头像
    {106, L"skin-steve.png", L"image/png"},
    {107, L"skin-alex.png", L"image/png"},
    // 版本图标：内置图标选择器里的候选图
    {108, L"vi-grass.png", L"image/png"},
    {109, L"vi-dirt.png", L"image/png"},
    {110, L"vi-cobblestone.png", L"image/png"},
    {111, L"vi-coal-ore.png", L"image/png"},
    {112, L"vi-iron-ore.png", L"image/png"},
    {113, L"vi-diamond-ore.png", L"image/png"},
    {114, L"vi-copper-ore.png", L"image/png"},
    {115, L"vi-iron-block.png", L"image/png"},
    {116, L"vi-gold-block.png", L"image/png"},
    {117, L"vi-lapis-block.png", L"image/png"},
    {118, L"vi-emerald-block.png", L"image/png"},
    {119, L"vi-ice.png", L"image/png"},
    {120, L"vi-netherite-block.png", L"image/png"},
    // 模组加载器图标（版本图标选项 + 加载器版本默认图标）
    {121, L"forge.png", L"image/png"},
    {122, L"neoforge.png", L"image/png"},
    {123, L"fabric.png", L"image/png"},
    {124, L"quilt.png", L"image/png"},
    {125, L"liteloader.png", L"image/png"},
};

bool LoadResourceBytes(int id, std::vector<unsigned char>& data) {
    // RT_RCDATA == 10；这里用整数避免某些 SDK 头把宏定义成字符串
    HRSRC res = FindResourceW(nullptr, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
    if (!res) return false;

    HGLOBAL loaded = LoadResource(nullptr, res);
    if (!loaded) return false;

    const DWORD size = SizeofResource(nullptr, res);
    const void* bytes = LockResource(loaded);
    if (!bytes || size == 0) return false;

    const auto* begin = static_cast<const unsigned char*>(bytes);
    data.assign(begin, begin + size);
    return true;
}

}  // namespace

bool EmbeddedAsset(const std::wstring& name, std::vector<unsigned char>& data, std::wstring& mime) {
    for (const auto& entry : kAssets) {
        if (name != entry.name) continue;
        if (!LoadResourceBytes(entry.id, data)) return false;
        mime = entry.mime;
        return true;
    }
    return false;
}

bool HasEmbeddedAssets() {
    std::vector<unsigned char> data;
    std::wstring mime;
    return EmbeddedAsset(L"index.html", data, mime);
}
