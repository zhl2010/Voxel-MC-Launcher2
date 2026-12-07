// 文件系统小工具：路径拼接、读写、目录枚举。
//
// 统一用 std::filesystem 的 *ec 重载，任何目录不存在/权限不足都返回 false 而不是抛异常 ——
// 启动器的容错语义是"能继续就继续"，不让一个可选目录把整个流程炸掉。
//
// 跨平台：接口仍用 std::wstring。Windows 直接构造 path；
// POSIX 的 wchar_t 是 UTF-32，统一经 ToPath() 转成 UTF-8 再交给 std::filesystem。
#pragma once

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "platform/os.h"
#include "platform/utf.h"
#include "util.h"

namespace voxel::fs {

namespace stdfs = std::filesystem;

inline stdfs::path ToPath(const std::wstring& path) {
#ifdef _WIN32
    return stdfs::path(path);
#else
    // POSIX 的原生窄编码就是 UTF-8，直接交给 path 即可；
    // 不用 u8path 是因为 C++20 起它的返回类型换成了 u8string，和字符串接口对不上。
    return stdfs::path(voxel::WideToUtf8(path));
#endif
}

inline std::wstring FromPath(const stdfs::path& path) {
#ifdef _WIN32
    return path.wstring();
#else
    return voxel::Utf8ToWide(path.string());
#endif
}

inline bool IsAbsolutePath(const std::wstring& path) {
#ifdef _WIN32
    if (path.size() >= 2 && path[1] == L':') return true;   // C:\...
    if (path.rfind(L"\\\\", 0) == 0) return true;            // UNC \\server\share
    return false;
#else
    return !path.empty() && path[0] == L'/';
#endif
}

inline std::wstring Join(const std::wstring& a, const std::wstring& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    // b 是绝对路径时不能再拼，否则会得到 a\C:\... 这种无法打开的怪路径
    if (IsAbsolutePath(b)) return b;
    const wchar_t last = a.back();
    if (last == L'\\' || last == L'/') return a + b;
#ifdef _WIN32
    return a + L"\\" + b;
#else
    return a + L"/" + b;
#endif
}

inline bool Exists(const std::wstring& path) {
    std::error_code ec;
    return stdfs::exists(ToPath(path), ec);
}

inline bool IsDirectory(const std::wstring& path) {
    std::error_code ec;
    return stdfs::is_directory(ToPath(path), ec);
}

inline bool EnsureDir(const std::wstring& path) {
    if (path.empty()) return false;
    std::error_code ec;
    if (stdfs::is_directory(ToPath(path), ec)) return true;
    stdfs::create_directories(ToPath(path), ec);
    return !ec && stdfs::is_directory(ToPath(path), ec);
}

inline std::string ReadText(const std::wstring& path) {
    std::ifstream in(ToPath(path), std::ios::binary | std::ios::ate);
    if (!in) return std::string();

    // 用 istreambuf_iterator 读是整个文件里最慢的读法之一（逐字符过一次 streambuf）。
    // 这里先问出文件大小、一次性 resize 再 read，配置/版本 JSON 这种几百 KB 的
    // 文件能快一个数量级，也省掉反复 realloc。
    const std::streamoff size = in.tellg();
    if (size < 0) return std::string();
    in.seekg(0, std::ios::beg);

    std::string data;
    data.resize(static_cast<size_t>(size));
    if (size > 0) in.read(data.data(), size);
    // 读得比预期少时按实际长度收缩（文件可能被并发截断）
    const std::streamoff got = in.gcount();
    if (got >= 0 && got < size) data.resize(static_cast<size_t>(got));

    // 旧版启动器写文件时可能带 UTF-8 BOM，nlohmann 遇到会直接抛 parse_error
    if (data.size() >= 3 && data[0] == '\xEF' && data[1] == '\xBB' && data[2] == '\xBF') {
        data.erase(0, 3);
    }
    return data;
}

inline bool WriteText(const std::wstring& path, const std::string& text) {
    EnsureDir(FromPath(ToPath(path).parent_path()));
    std::ofstream out(ToPath(path), std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    return static_cast<bool>(out);
}

inline std::uint64_t FileSize(const std::wstring& path) {
    std::error_code ec;
    const auto size = stdfs::file_size(ToPath(path), ec);
    return ec ? 0 : static_cast<std::uint64_t>(size);
}

// 原子替换写：先写 .tmp 再 rename，避免半个文件把配置/清单弄坏。
// std::filesystem::rename 在 Windows 与 POSIX 上都会替换已存在的目标文件。
inline bool WriteTextAtomic(const std::wstring& path, const std::string& text) {
    static std::atomic<unsigned> counter{0};
    const std::wstring temp = path + L".tmp-" + std::to_wstring(platform::NowMs()) + L"-" +
                              std::to_wstring(counter.fetch_add(1));
    if (!WriteText(temp, text)) return false;
    std::error_code ec;
    stdfs::rename(ToPath(temp), ToPath(path), ec);
    if (ec) {
        std::error_code ignored;
        stdfs::remove(ToPath(temp), ignored);  // 替换失败别留下垃圾
        return false;
    }
    return true;
}

// 移动 / 重命名。replace 为 false 时目标已存在则失败。
inline bool MoveFile(const std::wstring& from, const std::wstring& to, bool replace) {
    std::error_code ec;
    if (!replace && stdfs::exists(ToPath(to), ec)) return false;
    stdfs::rename(ToPath(from), ToPath(to), ec);
    return !ec;
}

inline bool CopyFile(const std::wstring& from, const std::wstring& to, bool failIfExists) {
    std::error_code ec;
    const auto options =
        failIfExists ? stdfs::copy_options::none : stdfs::copy_options::overwrite_existing;
    return stdfs::copy_file(ToPath(from), ToPath(to), options, ec) && !ec;
}

inline bool DeleteTree(const std::wstring& path) {
    std::error_code ec;
    stdfs::remove_all(ToPath(path), ec);
    return !ec;
}

inline std::vector<std::wstring> ListDirs(const std::wstring& path) {
    std::vector<std::wstring> out;
    std::error_code ec;
    stdfs::directory_iterator it(ToPath(path), ec), end;
    if (ec) return out;
    for (; it != end; it.increment(ec)) {
        if (ec) break;
        std::error_code inner;
        if (it->is_directory(inner)) out.push_back(FromPath(it->path().filename()));
    }
    return out;
}

inline std::vector<std::wstring> ListFiles(const std::wstring& path, bool recursive = false) {
    std::vector<std::wstring> out;
    std::error_code ec;
    if (recursive) {
        stdfs::recursive_directory_iterator it(ToPath(path), ec), end;
        if (ec) return out;
        for (; it != end; it.increment(ec)) {
            if (ec) break;
            std::error_code inner;
            if (it->is_regular_file(inner)) out.push_back(FromPath(it->path()));
        }
        return out;
    }
    stdfs::directory_iterator it(ToPath(path), ec), end;
    if (ec) return out;
    for (; it != end; it.increment(ec)) {
        if (ec) break;
        std::error_code inner;
        if (it->is_regular_file(inner)) out.push_back(FromPath(it->path()));
    }
    return out;
}

inline std::wstring BaseName(const std::wstring& path) {
    return FromPath(ToPath(path).filename());
}

inline std::wstring ParentDir(const std::wstring& path) {
    return FromPath(ToPath(path).parent_path());
}

inline std::wstring TempDir() {
#ifdef _WIN32
    wchar_t buf[MAX_PATH * 2]{};
    if (GetTempPathW(MAX_PATH * 2, buf) == 0) return L".";
    return std::wstring(buf);
#else
    const char* tmp = std::getenv("TMPDIR");
    const std::string dir = (tmp && *tmp) ? std::string(tmp) : std::string("/tmp");
    return voxel::Utf8ToWide(dir);
#endif
}

inline std::wstring UniqueTempPath(const std::wstring& prefix) {
    static std::atomic<unsigned> counter{0};
    const unsigned seq = counter.fetch_add(1);
    return Join(TempDir(), prefix + L"-" + std::to_wstring(platform::NowMs()) + L"-" +
                               std::to_wstring(seq));
}

}  // namespace voxel::fs
