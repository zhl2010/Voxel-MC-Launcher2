// 由 tools/gen_assets.cmake 生成的资源表接口。
#pragma once

#include <cstddef>

namespace voxel::assets_data {

struct Asset {
    const char* name;
    const unsigned char* data;
    std::size_t size;
    const char* mime;
};

extern const Asset kAssets[];
extern const std::size_t kAssetCount;

}  // namespace voxel::assets_data
