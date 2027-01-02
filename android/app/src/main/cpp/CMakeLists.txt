cmake_minimum_required(VERSION 3.22.1)
project(voxelbridge LANGUAGES CXX)

# Android 端复用仓库现有的 C++ crypto 核心；密码学摘要使用本地 NDK 实现，
# 不依赖 OpenSSL / Windows BCrypt。
get_filename_component(VOXEL_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../../.." ABSOLUTE)
add_library(voxelbridge SHARED
    voxel_bridge.cpp
    crypto_android.cpp
    "${VOXEL_REPO_ROOT}/core/crypto.cpp"
)
target_compile_features(voxelbridge PRIVATE cxx_std_20)
target_include_directories(voxelbridge PRIVATE "${VOXEL_REPO_ROOT}")
target_link_libraries(voxelbridge PRIVATE log)
