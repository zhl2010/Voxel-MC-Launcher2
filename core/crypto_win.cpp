// Windows 摘要与凭据保护：BCrypt（SHA1/MD5）+ DPAPI。
#include "crypto.h"

#include "crypto_internal.h"
#include "fs.h"

#include <windows.h>
#include <wincrypt.h>
#include <bcrypt.h>

#include <fstream>
#include <vector>

#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "crypt32.lib")

namespace voxel::crypto::detail {
namespace {

// 通用 CNG 摘要：algo 用 BCRYPT_SHA1_ALGORITHM / BCRYPT_MD5_ALGORITHM。
bool Digest(const wchar_t* algo, const unsigned char* data, size_t size,
            std::vector<unsigned char>& out) {
    BCRYPT_ALG_HANDLE provider = nullptr;
    if (BCryptOpenAlgorithmProvider(&provider, algo, nullptr, 0) != 0) return false;

    DWORD hashSize = 0;
    DWORD written = 0;
    bool ok = BCryptGetProperty(provider, BCRYPT_HASH_LENGTH,
                                reinterpret_cast<PUCHAR>(&hashSize),
                                sizeof(hashSize), &written, 0) == 0;

    BCRYPT_HASH_HANDLE hash = nullptr;
    if (ok) {
        ok = BCryptCreateHash(provider, &hash, nullptr, 0, nullptr, 0, 0) == 0;
    }
    if (ok) {
        // BCryptHashData 的长度参数是 ULONG：一次传 size 会在超大输入上截断，
        // 这里按 1MB 分块喂，语义与一次性喂完全相同。
        constexpr size_t kChunk = 1u << 20;
        const unsigned char* cursor = data;
        size_t remaining = size;
        do {
            const size_t step = remaining < kChunk ? remaining : kChunk;
            if (BCryptHashData(hash, const_cast<PUCHAR>(cursor), static_cast<ULONG>(step), 0) != 0) {
                ok = false;
                break;
            }
            cursor += step;
            remaining -= step;
        } while (remaining > 0);
    }
    if (ok) {
        out.resize(hashSize);
        ok = BCryptFinishHash(hash, out.data(), hashSize, 0) == 0;
    }
    if (hash) BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(provider, 0);
    return ok;
}

}  // namespace

bool DigestSha1(const unsigned char* data, size_t size, std::vector<unsigned char>& out) {
    return Digest(BCRYPT_SHA1_ALGORITHM, data, size, out);
}

bool DigestMd5(const unsigned char* data, size_t size, std::vector<unsigned char>& out) {
    return Digest(BCRYPT_MD5_ALGORITHM, data, size, out);
}

bool DigestSha1File(const std::wstring& path, std::vector<unsigned char>& out) {
    std::ifstream in(fs::ToPath(path), std::ios::binary);
    if (!in) return false;

    BCRYPT_ALG_HANDLE provider = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    DWORD hashSize = 20;
    DWORD written = 0;

    if (BCryptOpenAlgorithmProvider(&provider, BCRYPT_SHA1_ALGORITHM, nullptr, 0) != 0) return false;
    BCryptGetProperty(provider, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&hashSize),
                      sizeof(hashSize), &written, 0);
    if (BCryptCreateHash(provider, &hash, nullptr, 0, nullptr, 0, 0) == 0) {
        std::vector<char> buffer(64 * 1024);
        while (in) {
            in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
            const std::streamsize got = in.gcount();
            if (got <= 0) break;
            BCryptHashData(hash, reinterpret_cast<PUCHAR>(buffer.data()),
                           static_cast<ULONG>(got), 0);
        }
        out.resize(hashSize);
        BCryptFinishHash(hash, out.data(), hashSize, 0);
    }
    if (hash) BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(provider, 0);
    return !out.empty();
}

}  // namespace voxel::crypto::detail

namespace voxel::crypto {

bool ProtectData(const std::string& plain, std::string& out) {
    DATA_BLOB input{};
    input.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(plain.data()));
    input.cbData = static_cast<DWORD>(plain.size());
    DATA_BLOB result{};
    if (!CryptProtectData(&input, nullptr, nullptr, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &result)) {
        return false;
    }
    out.assign(reinterpret_cast<const char*>(result.pbData), result.cbData);
    LocalFree(result.pbData);
    return true;
}

bool UnprotectData(const std::string& blob, std::string& out) {
    if (blob.empty()) return false;
    DATA_BLOB input{};
    input.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(blob.data()));
    input.cbData = static_cast<DWORD>(blob.size());
    DATA_BLOB result{};
    if (!CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr,
                            CRYPTPROTECT_UI_FORBIDDEN, &result)) {
        return false;
    }
    out.assign(reinterpret_cast<const char*>(result.pbData), result.cbData);
    LocalFree(result.pbData);
    return true;
}

}  // namespace voxel::crypto
