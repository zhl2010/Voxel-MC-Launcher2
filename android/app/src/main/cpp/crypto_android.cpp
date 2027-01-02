#include <jni.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "core/crypto.h"
#include "core/crypto_internal.h"

namespace voxel::crypto::detail {
namespace {
inline uint32_t Rotl32(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }
inline uint32_t Rotr32(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

std::string WideToUtf8Local(const std::wstring& text) {
    std::string out;
    for (wchar_t ch : text) {
        uint32_t cp = static_cast<uint32_t>(ch);
        if (cp < 0x80) out.push_back(static_cast<char>(cp));
        else if (cp < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }
    return out;
}
}  // namespace

bool DigestMd5(const unsigned char* data, size_t size, std::vector<unsigned char>& out) {
    static const uint32_t k[64] = {
        0xd76aa478,0xe8c7b756,0x242070db,0xc1bdceee,0xf57c0faf,0x4787c62a,0xa8304613,0xfd469501,
        0x698098d8,0x8b44f7af,0xffff5bb1,0x895cd7be,0x6b901122,0xfd987193,0xa679438e,0x49b40821,
        0xf61e2562,0xc040b340,0x265e5a51,0xe9b6c7aa,0xd62f105d,0x02441453,0xd8a1e681,0xe7d3fbc8,
        0x21e1cde6,0xc33707d6,0xf4d50d87,0x455a14ed,0xa9e3e905,0xfcefa3f8,0x676f02d9,0x8d2a4c8a,
        0xfffa3942,0x8771f681,0x6d9d6122,0xfde5380c,0xa4beea44,0x4bdecfa9,0xf6bb4b60,0xbebfbc70,
        0x289b7ec6,0xeaa127fa,0xd4ef3085,0x04881d05,0xd9d4d039,0xe6db99e5,0x1fa27cf8,0xc4ac5665,
        0xf4292244,0x432aff97,0xab9423a7,0xfc93a039,0x655b59c3,0x8f0ccc92,0xffeff47d,0x85845dd1,
        0x6fa87e4f,0xfe2ce6e0,0xa3014314,0x4e0811a1,0xf7537e82,0xbd3af235,0x2ad7d2bb,0xeb86d391};
    static const uint32_t s[64] = {
        7,12,17,22,7,12,17,22,7,12,17,22,7,12,17,22,
        5,9,14,20,5,9,14,20,5,9,14,20,5,9,14,20,
        4,11,16,23,4,11,16,23,4,11,16,23,4,11,16,23,
        6,10,15,21,6,10,15,21,6,10,15,21,6,10,15,21};
    uint32_t a0 = 0x67452301, b0 = 0xefcdab89, c0 = 0x98badcfe, d0 = 0x10325476;
    size_t padded = ((size + 8) / 64 + 1) * 64;
    std::vector<unsigned char> msg(padded, 0);
    if (size > 0) std::memcpy(msg.data(), data, size);
    msg[size] = 0x80;
    uint64_t bits = static_cast<uint64_t>(size) * 8;
    for (int i = 0; i < 8; ++i) msg[padded - 8 + i] = static_cast<unsigned char>((bits >> (8 * i)) & 0xFF);
    for (size_t offset = 0; offset < padded; offset += 64) {
        uint32_t m[16];
        for (int i = 0; i < 16; ++i) {
            m[i] = static_cast<uint32_t>(msg[offset + i * 4]) |
                   (static_cast<uint32_t>(msg[offset + i * 4 + 1]) << 8) |
                   (static_cast<uint32_t>(msg[offset + i * 4 + 2]) << 16) |
                   (static_cast<uint32_t>(msg[offset + i * 4 + 3]) << 24);
        }
        uint32_t A = a0, B = b0, C = c0, D = d0;
        for (int i = 0; i < 64; ++i) {
            uint32_t f, g;
            if (i < 16) { f = (B & C) | (~B & D); g = i; }
            else if (i < 32) { f = (D & B) | (~D & C); g = (5 * i + 1) % 16; }
            else if (i < 48) { f = B ^ C ^ D; g = (3 * i + 5) % 16; }
            else { f = C ^ (B | ~D); g = (7 * i) % 16; }
            uint32_t temp = D;
            D = C;
            C = B;
            B = B + Rotl32(A + f + k[i] + m[g], static_cast<int>(s[i]));
            A = temp;
        }
        a0 += A; b0 += B; c0 += C; d0 += D;
    }
    out.assign(16, 0);
    uint32_t hs[4] = {a0, b0, c0, d0};
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) out[i * 4 + j] = static_cast<unsigned char>((hs[i] >> (8 * j)) & 0xFF);
    return true;
}

bool DigestSha1(const unsigned char* data, size_t size, std::vector<unsigned char>& out) {
    uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    size_t padded = ((size + 8) / 64 + 1) * 64;
    std::vector<unsigned char> msg(padded, 0);
    if (size > 0) std::memcpy(msg.data(), data, size);
    msg[size] = 0x80;
    uint64_t bits = static_cast<uint64_t>(size) * 8;
    for (int i = 0; i < 8; ++i) msg[padded - 8 + i] = static_cast<unsigned char>((bits >> (56 - 8 * i)) & 0xFF);
    for (size_t offset = 0; offset < padded; offset += 64) {
        uint32_t w[80];
        for (int i = 0; i < 16; ++i) {
            w[i] = (static_cast<uint32_t>(msg[offset + i * 4]) << 24) |
                   (static_cast<uint32_t>(msg[offset + i * 4 + 1]) << 16) |
                   (static_cast<uint32_t>(msg[offset + i * 4 + 2]) << 8) |
                   static_cast<uint32_t>(msg[offset + i * 4 + 3]);
        }
        for (int i = 16; i < 80; ++i) w[i] = Rotl32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; ++i) {
            uint32_t f, k;
            if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999; }
            else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
            else { f = b ^ c ^ d; k = 0xCA62C1D6; }
            uint32_t temp = Rotl32(a, 5) + f + e + k + w[i];
            e = d; d = c; c = Rotl32(b, 30); b = a; a = temp;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
    out.assign(20, 0);
    for (int i = 0; i < 5; ++i) for (int j = 0; j < 4; ++j) out[i * 4 + j] = static_cast<unsigned char>((h[i] >> (24 - 8 * j)) & 0xFF);
    return true;
}

bool DigestSha1File(const std::wstring& path, std::vector<unsigned char>& out) {
    const std::string utf8 = WideToUtf8Local(path);
    std::ifstream in(std::filesystem::u8path(utf8), std::ios::binary);
    if (!in) return false;
    uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    uint64_t total = 0;
    unsigned char block[64];
    size_t fill = 0;
    auto process = [&](const unsigned char* b) {
        uint32_t w[80];
        for (int i = 0; i < 16; ++i) w[i] = (static_cast<uint32_t>(b[i * 4]) << 24) | (static_cast<uint32_t>(b[i * 4 + 1]) << 16) | (static_cast<uint32_t>(b[i * 4 + 2]) << 8) | b[i * 4 + 3];
        for (int i = 16; i < 80; ++i) w[i] = Rotl32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = h[0], bb = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; ++i) {
            uint32_t f, k;
            if (i < 20) { f = (bb & c) | (~bb & d); k = 0x5A827999; }
            else if (i < 40) { f = bb ^ c ^ d; k = 0x6ED9EBA1; }
            else if (i < 60) { f = (bb & c) | (bb & d) | (c & d); k = 0x8F1BBCDC; }
            else { f = bb ^ c ^ d; k = 0xCA62C1D6; }
            uint32_t temp = Rotl32(a, 5) + f + e + k + w[i];
            e = d; d = c; c = Rotl32(bb, 30); bb = a; a = temp;
        }
        h[0] += a; h[1] += bb; h[2] += c; h[3] += d; h[4] += e;
    };
    char chunk[8192];
    while (in) {
        in.read(chunk, sizeof(chunk));
        std::streamsize n = in.gcount();
        if (n <= 0) break;
        const unsigned char* p = reinterpret_cast<const unsigned char*>(chunk);
        uint64_t left = static_cast<uint64_t>(n);
        total += left;
        while (left > 0) {
            const size_t take = static_cast<size_t>(std::min<uint64_t>(left, 64 - fill));
            std::memcpy(block + fill, p, take);
            fill += take;
            p += take;
            left -= take;
            if (fill == 64) { process(block); fill = 0; }
        }
    }
    block[fill++] = 0x80;
    if (fill > 56) {
        while (fill < 64) block[fill++] = 0;
        process(block);
        fill = 0;
    }
    while (fill < 56) block[fill++] = 0;
    const uint64_t bits = total * 8;
    for (int i = 0; i < 8; ++i) block[63 - i] = static_cast<unsigned char>((bits >> (8 * i)) & 0xFF);
    process(block);
    out.assign(20, 0);
    for (int i = 0; i < 5; ++i) for (int j = 0; j < 4; ++j) out[i * 4 + j] = static_cast<unsigned char>((h[i] >> (24 - 8 * j)) & 0xFF);
    return true;
}
}  // namespace voxel::crypto::detail

namespace {
std::string JStringToUtf8(JNIEnv* env, jstring value) {
    if (!value) return std::string();
    const char* chars = env->GetStringUTFChars(value, nullptr);
    if (!chars) return std::string();
    std::string out(chars);
    env->ReleaseStringUTFChars(value, chars);
    return out;
}
std::wstring Utf8ToWideLocal(const std::string& text) {
    std::wstring out;
    for (size_t i = 0; i < text.size();) {
        unsigned char c = static_cast<unsigned char>(text[i]);
        uint32_t cp = 0;
        int extra = 0;
        if (c < 0x80) { cp = c; extra = 0; }
        else if ((c >> 5) == 0x6) { cp = c & 0x1F; extra = 1; }
        else if ((c >> 4) == 0xE) { cp = c & 0x0F; extra = 2; }
        else { cp = c & 0x07; extra = 3; }
        i++;
        for (int k = 0; k < extra && i < text.size(); ++k, ++i) cp = (cp << 6) | (static_cast<unsigned char>(text[i]) & 0x3F);
        out.push_back(static_cast<wchar_t>(cp));
    }
    return out;
}
}  // namespace

extern "C" JNIEXPORT jstring JNICALL
Java_com_voxel_launcher_bridge_NativeBridge_nativeCryptoVersion(JNIEnv* env, jobject) {
    return env->NewStringUTF("Voxel C++ core/crypto.cpp · Android NDK");
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_voxel_launcher_bridge_NativeBridge_nativeOfflineUuid(JNIEnv* env, jobject, jstring name) {
    const std::string result = voxel::crypto::OfflineUuid(JStringToUtf8(env, name));
    return env->NewStringUTF(result.c_str());
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_voxel_launcher_bridge_NativeBridge_nativeSha1Hex(JNIEnv* env, jobject, jstring text) {
    const std::string result = voxel::crypto::Sha1Hex(JStringToUtf8(env, text));
    return env->NewStringUTF(result.c_str());
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_voxel_launcher_bridge_NativeBridge_nativeSha1FileHex(JNIEnv* env, jobject, jstring path) {
    const std::string result = voxel::crypto::Sha1FileHex(Utf8ToWideLocal(JStringToUtf8(env, path)));
    return env->NewStringUTF(result.c_str());
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_voxel_launcher_bridge_NativeBridge_nativeMd5Hex(JNIEnv* env, jobject, jstring text) {
    const std::string result = voxel::crypto::Md5Hex(JStringToUtf8(env, text));
    return env->NewStringUTF(result.c_str());
}
