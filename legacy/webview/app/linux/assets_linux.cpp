#include "../assets.h"

#include "assets_data.h"

#include "../../../../core/util.h"

bool EmbeddedAsset(const std::wstring& name, std::vector<unsigned char>& data,
                   std::wstring& mime) {
    const std::string utf8 = voxel::WideToUtf8(name);
    for (std::size_t i = 0; i < voxel::assets_data::kAssetCount; ++i) {
        const auto& entry = voxel::assets_data::kAssets[i];
        if (utf8 != entry.name) continue;
        const unsigned char* begin = entry.data;
        data.assign(begin, begin + entry.size);
        mime = voxel::Utf8ToWide(entry.mime);
        return true;
    }
    return false;
}

bool HasEmbeddedAssets() { return voxel::assets_data::kAssetCount > 0; }
