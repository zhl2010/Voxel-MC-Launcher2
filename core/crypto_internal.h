// 平台相关的摘要实现：只给 core/crypto.cpp 用。
// Windows 走 BCrypt（core/crypto_win.cpp），POSIX 走 OpenSSL（platform/crypto_openssl.cpp）。
#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace voxel::crypto::detail {

bool DigestSha1(const unsigned char* data, size_t size, std::vector<unsigned char>& out);
bool DigestMd5(const unsigned char* data, size_t size, std::vector<unsigned char>& out);
bool DigestSha1File(const std::wstring& path, std::vector<unsigned char>& out);

}  // namespace voxel::crypto::detail
