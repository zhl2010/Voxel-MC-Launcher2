// 镜像路由：与传输层无关，WinHTTP / libcurl 两套实现共用。
//
// 策略复刻旧 Electron 版 network.js：piston-meta 的 JSON 文档优先官方
// （BMCLAPI 的清单端点会多跳一次且常更慢），大文件/资源/库优先镜像，失败再回落官方。
// 每个候选主机最多试 2 次；连续失败到阈值后本次运行直接换源，成功一次即恢复。
#pragma once

#include <nlohmann/json.hpp>

#include <cstdlib>
#include <cwctype>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace voxel::net {

struct UrlParts {
    std::wstring scheme;
    std::wstring host;
    std::wstring path;  // 含 query
    int port = 80;
    bool secure = false;
};

inline std::wstring Lower(std::wstring text) {
    for (auto& ch : text) ch = static_cast<wchar_t>(std::towlower(ch));
    return text;
}

inline bool ParseUrl(const std::wstring& url, UrlParts& out) {
    const size_t schemeEnd = url.find(L"://");
    if (schemeEnd == std::wstring::npos) return false;

    out.scheme = url.substr(0, schemeEnd);
    out.secure = Lower(out.scheme) == L"https";
    out.port = out.secure ? 443 : 80;

    const size_t hostStart = schemeEnd + 3;
    const size_t pathStart = url.find(L'/', hostStart);
    const std::wstring authority =
        pathStart == std::wstring::npos ? url.substr(hostStart)
                                        : url.substr(hostStart, pathStart - hostStart);
    out.path = pathStart == std::wstring::npos ? L"/" : url.substr(pathStart);
    if (out.path.empty()) out.path = L"/";

    const size_t colon = authority.find(L':');
    if (colon != std::wstring::npos) {
        out.host = authority.substr(0, colon);
        out.port = std::wcstol(authority.substr(colon + 1).c_str(), nullptr, 10);
        if (out.port <= 0) out.port = out.secure ? 443 : 80;
    } else {
        out.host = authority;
    }
    return !out.host.empty();
}

inline bool LooksLikeMetaDocument(const std::wstring& url) {
    UrlParts parts;
    if (!ParseUrl(url, parts)) return false;
    return Lower(parts.host) == L"piston-meta.mojang.com";
}

namespace detail {

constexpr int kSourceFailureLimit = 2;

struct SourceHealth {
    int mirrorFails = 0;
    int originFails = 0;
};

inline std::mutex& SourceMutex() {
    static std::mutex mutex;
    return mutex;
}

inline std::map<std::wstring, SourceHealth>& SourceMap() {
    static std::map<std::wstring, SourceHealth> map;
    return map;
}

inline bool SourceBroken(const std::wstring& host, bool mirror) {
    if (host.empty()) return false;
    std::lock_guard<std::mutex> lock(SourceMutex());
    const auto it = SourceMap().find(host);
    if (it == SourceMap().end()) return false;
    return (mirror ? it->second.mirrorFails : it->second.originFails) >= kSourceFailureLimit;
}

inline void NoteSourceResult(const std::wstring& host, bool mirror, bool ok) {
    if (host.empty()) return;
    std::lock_guard<std::mutex> lock(SourceMutex());
    int& fails = mirror ? SourceMap()[host].mirrorFails : SourceMap()[host].originFails;
    fails = ok ? 0 : fails + 1;
}

}  // namespace detail

inline constexpr wchar_t kBmclApi[] = L"https://bmclapi2.bangbang93.com";

inline std::wstring MirrorUrl(const std::wstring& url, const nlohmann::json& settings) {
    UrlParts parts;
    if (!ParseUrl(url, parts)) return std::wstring();

    const std::wstring host = Lower(parts.host);
    const std::wstring base = kBmclApi;
    const bool mirrorMojang = settings.value("mirrorMojang", true);
    const bool mirrorFabric = settings.value("mirrorFabric", true);
    const bool mirrorForge = settings.value("mirrorForge", true);
    const bool mirrorNeoForge = settings.value("mirrorNeoForge", true);

    if (mirrorMojang) {
        if (host == L"piston-meta.mojang.com" || host == L"piston-data.mojang.com" ||
            host == L"launchermeta.mojang.com") {
            return base + parts.path;
        }
        if (host == L"resources.download.minecraft.net") return base + L"/assets" + parts.path;
        if (host == L"libraries.minecraft.net") return base + L"/maven" + parts.path;
    }
    if (mirrorFabric) {
        if (host == L"meta.fabricmc.net") return base + L"/fabric-meta" + parts.path;
        if (host == L"maven.fabricmc.net") return base + L"/maven" + parts.path;
    }
    if (mirrorForge) {
        if (host == L"files.minecraftforge.net" || host == L"maven.minecraftforge.net") {
            return base + L"/maven" + parts.path;
        }
    }
    if (mirrorNeoForge && host == L"maven.neoforged.net") {
        std::wstring path = parts.path;
        const std::wstring releases = L"/releases";
        if (path.rfind(releases, 0) == 0) path = path.substr(releases.size());
        return base + L"/maven" + path;
    }
    return std::wstring();
}

inline std::vector<std::wstring> Candidates(const std::wstring& url,
                                            const nlohmann::json& settings) {
    std::vector<std::wstring> out;
    const std::wstring mirror = MirrorUrl(url, settings);
    if (mirror.empty() || mirror == url) {
        out.push_back(url);
        return out;
    }

    UrlParts parts;
    const std::wstring host = ParseUrl(url, parts) ? Lower(parts.host) : std::wstring();
    const bool mirrorBroken = detail::SourceBroken(host, true);
    const bool originBroken = detail::SourceBroken(host, false);

    // 资源对象（assets）优先官方 CDN：镜像要把请求 302 到第三方节点，
    // 实测单文件 15 秒且经常失败，而官方 CDN 只要 0.35 秒。
    // meta 文档也优先官方，保证版本清单权威；其余（maven 等）仍镜像优先。
    const bool preferOrigin =
        host == L"resources.download.minecraft.net" || LooksLikeMetaDocument(url);

    const bool originFirst = mirrorBroken || (!originBroken && preferOrigin);
    if (originFirst) {
        out.push_back(url);
        out.push_back(mirror);
    } else {
        out.push_back(mirror);
        out.push_back(url);
    }
    return out;
}

}  // namespace voxel::net
