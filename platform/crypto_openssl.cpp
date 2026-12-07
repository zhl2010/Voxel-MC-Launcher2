// POSIX 摘要与凭据保护：OpenSSL EVP（SHA1/MD5）+ AES-256-GCM（密钥文件 0600）。
#include "core/crypto.h"
#include "core/crypto_internal.h"
#include "core/fs.h"

#include <openssl/evp.h>
#include <openssl/rand.h>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdlib>
#include <fstream>
#include <utility>
#include <vector>

namespace voxel::crypto::detail {
namespace {

bool DigestWith(const EVP_MD* md, const unsigned char* data, size_t size,
                std::vector<unsigned char>& out) {
    if (!md) return false;
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (!ctx) return false;
    bool ok = EVP_DigestInit_ex(ctx, md, nullptr) == 1;
    if (ok && size > 0) {
        // EVP_DigestUpdate 的 length 是 size_t，直接一次喂即可
        ok = EVP_DigestUpdate(ctx, data, size) == 1;
    }
    unsigned char buffer[EVP_MAX_MD_SIZE]{};
    unsigned int length = 0;
    if (ok) ok = EVP_DigestFinal_ex(ctx, buffer, &length) == 1;
    EVP_MD_CTX_free(ctx);
    if (!ok) return false;
    out.assign(buffer, buffer + length);
    return true;
}

}  // namespace

bool DigestSha1(const unsigned char* data, size_t size, std::vector<unsigned char>& out) {
    return DigestWith(EVP_sha1(), data, size, out);
}

bool DigestMd5(const unsigned char* data, size_t size, std::vector<unsigned char>& out) {
    return DigestWith(EVP_md5(), data, size, out);
}

bool DigestSha1File(const std::wstring& path, std::vector<unsigned char>& out) {
    std::ifstream in(fs::ToPath(path), std::ios::binary);
    if (!in) return false;

    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (!ctx) return false;
    bool ok = EVP_DigestInit_ex(ctx, EVP_sha1(), nullptr) == 1;
    std::vector<char> buffer(64 * 1024);
    while (ok && in) {
        in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const std::streamsize got = in.gcount();
        if (got <= 0) break;
        ok = EVP_DigestUpdate(ctx, buffer.data(), static_cast<size_t>(got)) == 1;
    }
    unsigned char digest[EVP_MAX_MD_SIZE]{};
    unsigned int length = 0;
    if (ok) ok = EVP_DigestFinal_ex(ctx, digest, &length) == 1;
    EVP_MD_CTX_free(ctx);
    if (!ok) return false;
    out.assign(digest, digest + length);
    return true;
}

}  // namespace voxel::crypto::detail

namespace voxel::crypto {
namespace {

// 密钥与用户数据放在同一个 XDG 目录下；取不到 XDG_DATA_HOME 时用 ~/.local/share。
std::wstring KeyDir() {
    if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg) {
        return voxel::Utf8ToWide(xdg);
    }
    if (const char* home = std::getenv("HOME"); home && *home) {
        return fs::Join(voxel::Utf8ToWide(home), L".local/share");
    }
    return L".";
}

std::string KeyPath() {
    return voxel::WideToUtf8(fs::Join(fs::Join(KeyDir(), L"VoxelLauncher"), L"secret.key"));
}

bool LoadOrCreateKey(unsigned char* key) {
    const std::string path = KeyPath();
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        const ssize_t got = ::read(fd, key, 32);
        ::close(fd);
        return got == 32;
    }

    // 首次使用：生成 32 字节随机密钥，以 0600 落盘
    fs::EnsureDir(fs::Join(KeyDir(), L"VoxelLauncher"));
    if (RAND_bytes(key, 32) != 1) return false;

    fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) {
        // 并发下别人已经建好了：读回来即可
        fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) return false;
        const ssize_t got = ::read(fd, key, 32);
        ::close(fd);
        return got == 32;
    }
    const ssize_t written = ::write(fd, key, 32);
    ::close(fd);
    if (written != 32) return false;
    ::chmod(path.c_str(), 0600);
    return true;
}

}  // namespace

bool ProtectData(const std::string& plain, std::string& out) {
    unsigned char key[32]{};
    if (!LoadOrCreateKey(key)) return false;

    unsigned char nonce[12]{};
    if (RAND_bytes(nonce, sizeof(nonce)) != 1) return false;

    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (!ctx) return false;

    std::string cipher(plain.size() + 16, '\0');
    int written = 0;
    bool ok = EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, key, nonce) == 1 &&
              EVP_EncryptUpdate(ctx, reinterpret_cast<unsigned char*>(cipher.data()), &written,
                                reinterpret_cast<const unsigned char*>(plain.data()),
                                static_cast<int>(plain.size())) == 1;
    int final = 0;
    if (ok) ok = EVP_EncryptFinal_ex(ctx, reinterpret_cast<unsigned char*>(cipher.data()) + written,
                                     &final) == 1;
    unsigned char tag[16]{};
    if (ok) ok = EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, sizeof(tag), tag) == 1;
    EVP_CIPHER_CTX_free(ctx);
    if (!ok) return false;

    cipher.resize(static_cast<size_t>(written + final));
    out.assign(reinterpret_cast<const char*>(nonce), sizeof(nonce));
    out.append(reinterpret_cast<const char*>(tag), sizeof(tag));
    out += cipher;
    return true;
}

bool UnprotectData(const std::string& blob, std::string& out) {
    // 布局：nonce(12) | tag(16) | ciphertext
    constexpr size_t kNonce = 12;
    constexpr size_t kTag = 16;
    if (blob.size() < kNonce + kTag) return false;

    unsigned char key[32]{};
    if (!LoadOrCreateKey(key)) return false;

    const unsigned char* nonce = reinterpret_cast<const unsigned char*>(blob.data());
    const unsigned char* tag = nonce + kNonce;
    const unsigned char* cipher = tag + kTag;
    const int cipherSize = static_cast<int>(blob.size() - kNonce - kTag);

    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (!ctx) return false;

    std::string plain(static_cast<size_t>(cipherSize) + 16, '\0');
    int written = 0;
    bool ok = EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, key, nonce) == 1;
    if (ok && cipherSize > 0) {
        ok = EVP_DecryptUpdate(ctx, reinterpret_cast<unsigned char*>(plain.data()), &written,
                               cipher, cipherSize) == 1;
    }
    if (ok) {
        ok = EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, kTag,
                                 const_cast<unsigned char*>(tag)) == 1;
    }
    int final = 0;
    if (ok) {
        ok = EVP_DecryptFinal_ex(ctx, reinterpret_cast<unsigned char*>(plain.data()) + written,
                                 &final) == 1;
    }
    EVP_CIPHER_CTX_free(ctx);
    if (!ok) return false;

    plain.resize(static_cast<size_t>(written + final));
    out = std::move(plain);
    return true;
}

}  // namespace voxel::crypto
