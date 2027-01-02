#include "skin.h"

#include "crypto.h"
#include "config.h"
#include "dirs.h"
#include "fs.h"
#include "util.h"

#include "../net/http.h"

#include <utility>
#include <vector>

namespace voxel::skin {
namespace {

bool FetchFaceViaCrafatar(const nlohmann::json& settings, const Account& account,
                          std::string& outPng);
bool FetchMicrosoftFace(const nlohmann::json& settings, const Account& account,
                        std::string& outPng);

// 令牌直连取整张皮肤。成功时 outPng 是完整 PNG 字节。
bool FetchSkinViaToken(const nlohmann::json& settings, const Account& account,
                       std::string& outPng) {
    outPng.clear();
    if (account.accessToken.empty() || account.accessToken == "0") return false;

    std::wstring url;
    if (account.type == "msa") {
        // 正版账户走公开渲染服务（见 FetchMicrosoftFace 的说明）
        return FetchMicrosoftFace(settings, account, outPng);
    }

    if (account.type == "yggdrasil" && !account.server.empty() && !account.uuid.empty()) {
        std::string hex = account.uuid;
        hex.erase(std::remove(hex.begin(), hex.end(), '-'), hex.end());
        url = Utf8ToWide(account.server + "/sessionserver/session/minecraft/profile/" + hex);
        std::string body;
        std::wstring error;
        if (!net::GetText(url, settings, body, &error)) return false;
        nlohmann::json doc = nlohmann::json::parse(body, nullptr, false);
        if (doc.is_discarded() || !doc.is_object()) return false;
        if (!doc.contains("properties") || !doc["properties"].is_array()) return false;
        for (const auto& prop : doc["properties"]) {
            if (prop.value("name", std::string()) != "textures") continue;
            const std::string b64 = prop.value("value", std::string());
            const std::string decoded = crypto::Base64Decode(b64);
            if (decoded.empty()) continue;
            nlohmann::json tex = nlohmann::json::parse(decoded, nullptr, false);
            if (tex.is_discarded()) continue;
            if (!tex.contains("textures") || !tex["textures"].contains("SKIN")) continue;
            const std::string skinUrl =
                tex["textures"]["SKIN"].value("url", std::string());
            if (skinUrl.empty()) continue;

            const std::wstring temp = fs::UniqueTempPath(L"voxel-skin");
            std::wstring getErr;
            if (!net::GetFile(Utf8ToWide(skinUrl), temp, settings, &getErr, [](uint64_t) {},
                              nullptr)) {
                fs::DeleteTree(temp);
                continue;
            }
            outPng = fs::ReadText(temp);
            fs::DeleteTree(temp);
            if (!outPng.empty()) return true;
        }
    }
    return false;
}

/**
 * 微软账户：官方皮肤需要 Authorization: Bearer 头，现有的 net::GetText 只发裸 GET。
 * 与其复制一份带头的 HTTP 客户端，这里直接用 Minecraft 官方的公开渲染服务——
 * Crafatar 按 UUID 出图，对正版账户同样有效，且没有令牌过期问题。
 */
bool FetchMicrosoftFace(const nlohmann::json& settings, const Account& account,
                        std::string& outPng) {
    outPng.clear();
    if (account.uuid.empty()) return false;
    std::string hex = account.uuid;
    hex.erase(std::remove(hex.begin(), hex.end(), '-'), hex.end());
    if (hex.size() != 32) return false;

    // 优先读取 Minecraft 官方会话服务器的签名 textures，拿到玩家当前真正使用的皮肤。
    // Crafatar 在国内网络经常不可达，失败后会退化成内置默认头像，看起来就是“头像没同步”。
    std::string body;
    std::wstring error;
    const std::wstring profileUrl =
        Utf8ToWide("https://sessionserver.mojang.com/session/minecraft/profile/" + hex);
    if (net::GetText(profileUrl, settings, body, &error)) {
        nlohmann::json doc = nlohmann::json::parse(body, nullptr, false);
        if (doc.is_object() && doc.contains("properties") && doc["properties"].is_array()) {
            for (const auto& prop : doc["properties"]) {
                if (prop.value("name", std::string()) != "textures") continue;
                const std::string decoded = crypto::Base64Decode(prop.value("value", std::string()));
                if (decoded.empty()) continue;
                nlohmann::json tex = nlohmann::json::parse(decoded, nullptr, false);
                if (!tex.is_object() || !tex.contains("textures") ||
                    !tex["textures"].contains("SKIN"))
                    continue;
                const std::string skinUrl =
                    tex["textures"]["SKIN"].value("url", std::string());
                if (skinUrl.empty()) continue;
                const std::wstring temp = fs::UniqueTempPath(L"voxel-face");
                std::wstring getErr;
                if (net::GetFile(Utf8ToWide(skinUrl), temp, settings, &getErr, [](uint64_t) {},
                                 nullptr)) {
                    std::string png = fs::ReadText(temp);
                    fs::DeleteTree(temp);
                    if (png.size() >= 8 && static_cast<unsigned char>(png[0]) == 0x89 &&
                        png[1] == 'P') {
                        outPng = std::move(png);
                        return true;
                    }
                } else {
                    fs::DeleteTree(temp);
                }
            }
        }
    }
    // 官方会话服务器不可用时再尝试 Crafatar。
    return FetchFaceViaCrafatar(settings, account, outPng);
}

// Crafatar：公开的 MC 头像渲染服务，按 UUID 出头像，不用令牌。
bool FetchFaceViaCrafatar(const nlohmann::json& settings, const Account& account,
                          std::string& outPng) {
    outPng.clear();
    if (account.uuid.empty()) return false;
    std::string hex = account.uuid;
    hex.erase(std::remove(hex.begin(), hex.end(), '-'), hex.end());
    if (hex.size() != 32) return false;

    const std::wstring url =
        Utf8ToWide("https://crafatar.com/avatars/" + hex + "?size=64&overlay");

    const std::wstring temp = fs::UniqueTempPath(L"voxel-face");
    std::wstring error;
    if (!net::GetFile(url, temp, settings, &error, [](uint64_t) {}, nullptr)) {
        fs::DeleteTree(temp);
        return false;
    }
    outPng = fs::ReadText(temp);
    fs::DeleteTree(temp);

    // Crafatar 对不存在的 UUID 会返回一个默认图，尺寸仍是 PNG，直接用没问题
    if (outPng.size() < 8) {
        outPng.clear();
        return false;
    }
    if (static_cast<unsigned char>(outPng[0]) != 0x89 || outPng[1] != 'P') {
        outPng.clear();
        return false;
    }
    return true;
}

std::string ToDataUrl(const std::string& png) {
    if (png.empty()) return std::string();
    return "data:image/png;base64," + crypto::Base64Encode(png);
}

}  // namespace

std::string OnlineSkinDataUrl(const nlohmann::json& settings, const Account& account) {
    if (account.type == "crack" || account.IsEmpty()) return std::string();

    // 1) 令牌直连拿官方皮肤（Yggdrasil 的签名纹理最准）
    std::string png;
    if (FetchSkinViaToken(settings, account, png)) {
        return ToDataUrl(png);
    }

    // 2) 回退 Crafatar。它给的是头像不是整张皮肤，但前端裁头逻辑对两者都成立
    //    （小图会等比放大），所以这里直接返回即可。
    std::string face;
    if (FetchFaceViaCrafatar(settings, account, face)) {
        return ToDataUrl(face);
    }
    return std::string();
}

std::string OnlineFaceDataUrl(const nlohmann::json& settings, const Account& account) {
    // 头像和皮肤走同一条链路；真正的裁剪在前端 canvas 完成
    return OnlineSkinDataUrl(settings, account);
}

namespace {

// 与 auth.cpp 里 ApplySkin 的落盘位置保持一致：<数据目录>/skins/<uuid>.png
std::wstring LocalSkinPath(const Account& account) {
    if (account.uuid.empty()) return std::wstring();
    return fs::Join(fs::Join(UserDataDir(), L"skins"), Utf8ToWide(account.uuid) + L".png");
}

}  // namespace

namespace {

// ---- 极简 ZIP 打包（只用存储，不压缩）----
// 资源包里有几张图完全一样，压不压缩无所谓；自己写几十行比引一个库省事。
uint32_t Crc32(const std::string& data) {
    static uint32_t table[256];
    static bool ready = false;
    if (!ready) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : (c >> 1);
            table[i] = c;
        }
        ready = true;
    }
    uint32_t crc = 0xFFFFFFFFu;
    for (unsigned char ch : data) crc = table[(crc ^ ch) & 0xFF] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFu;
}

void PutLe16(std::string& out, uint32_t value) {
    out.push_back(static_cast<char>(value & 0xFF));
    out.push_back(static_cast<char>((value >> 8) & 0xFF));
}

void PutLe32(std::string& out, uint32_t value) {
    PutLe16(out, value & 0xFFFF);
    PutLe16(out, (value >> 16) & 0xFFFF);
}

std::string BuildStoredZip(const std::vector<std::pair<std::string, std::string>>& entries) {
    std::string body;
    std::string central;

    for (const auto& entry : entries) {
        const uint32_t crc = Crc32(entry.second);
        const uint32_t size = static_cast<uint32_t>(entry.second.size());
        const uint32_t offset = static_cast<uint32_t>(body.size());

        body += "PK\x03\x04";
        PutLe16(body, 20);        // version needed
        PutLe16(body, 0x0800);    // UTF-8 文件名
        PutLe16(body, 0);         // 存储
        PutLe16(body, 0);         // time
        PutLe16(body, 0);         // date
        PutLe32(body, crc);
        PutLe32(body, size);
        PutLe32(body, size);
        PutLe16(body, static_cast<uint32_t>(entry.first.size()));
        PutLe16(body, 0);         // extra
        body += entry.first;
        body += entry.second;

        central += "PK\x01\x02";
        PutLe16(central, 20);
        PutLe16(central, 20);
        PutLe16(central, 0x0800);
        PutLe16(central, 0);
        PutLe16(central, 0);
        PutLe16(central, 0);
        PutLe32(central, crc);
        PutLe32(central, size);
        PutLe32(central, size);
        PutLe16(central, static_cast<uint32_t>(entry.first.size()));
        PutLe16(central, 0);
        PutLe16(central, 0);
        PutLe16(central, 0);
        PutLe16(central, 0);
        PutLe32(central, 0);
        PutLe32(central, offset);
        central += entry.first;
    }

    const uint32_t centralOffset = static_cast<uint32_t>(body.size());
    std::string out = body + central;
    out += "PK\x05\x06";
    PutLe16(out, 0);
    PutLe16(out, 0);
    PutLe16(out, static_cast<uint32_t>(entries.size()));
    PutLe16(out, static_cast<uint32_t>(entries.size()));
    PutLe32(out, static_cast<uint32_t>(central.size()));
    PutLe32(out, centralOffset);
    PutLe16(out, 0);
    return out;
}

constexpr char kSkinPackName[] = "voxel-local-skin.zip";
constexpr char kSkinPackEntry[] = "file/voxel-local-skin.zip";

// 在 options.txt 里加/删我们这一条资源包，其它行原样保留
std::string ToggleSkinPack(const std::string& raw, bool enable) {
    std::vector<std::string> lines;
    size_t begin = 0;
    while (begin < raw.size()) {
        const size_t end = raw.find('\n', begin);
        std::string line = end == std::string::npos ? raw.substr(begin) : raw.substr(begin, end - begin);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(line);
        if (end == std::string::npos) break;
        begin = end + 1;
    }

    bool found = false;
    for (auto& line : lines) {
        if (line.rfind("resourcePacks:", 0) != 0) continue;
        found = true;
        const nlohmann::json list =
            nlohmann::json::parse(line.substr(std::string("resourcePacks:").size()), nullptr, false);
        nlohmann::json next = nlohmann::json::array();
        if (list.is_array()) {
            for (const auto& item : list) {
                if (item.is_string() && item.get<std::string>() != kSkinPackEntry) {
                    next.push_back(item);
                }
            }
        }
        if (enable) {
            nlohmann::json head = nlohmann::json::array({kSkinPackEntry});
            for (const auto& item : next) head.push_back(item);
            next = head;
        }
        line = "resourcePacks:" + next.dump();
    }

    if (!found && enable) {
        lines.push_back(std::string("resourcePacks:") +
                        nlohmann::json::array({kSkinPackEntry}).dump());
    }

    std::string out;
    for (const auto& line : lines) {
        out += line;
        out.push_back('\n');
    }
    return out;
}

// 版本实例对应的原版版本号（loader 版本取 json 里的 inheritsFrom）
std::string BaseVersionOf(const std::wstring& gameDir, const std::string& versionId) {
    if (gameDir.empty() || versionId.empty()) return versionId;
    const std::wstring path = fs::Join(
        fs::Join(fs::Join(gameDir, L"versions"), Utf8ToWide(versionId)),
        Utf8ToWide(versionId) + L".json");
    const std::string raw = fs::ReadText(path);
    if (!raw.empty()) {
        const nlohmann::json doc = nlohmann::json::parse(raw, nullptr, false);
        if (doc.is_object()) {
            const std::string parent = doc.value("inheritsFrom", std::string());
            if (!parent.empty()) return parent;
            // 独立化后的实例没有 inheritsFrom，来源版本记在 voxelBase
            const std::string base = doc.value("voxelBase", std::string());
            if (!base.empty()) return base;
        }
    }
    return versionId;
}

bool StartsWith(const std::string& text, const char* prefix) {
    return text.rfind(prefix, 0) == 0;
}

// 老格式（pack_format）只对 1.20.2 以前的版本有意义；新格式用 min_format/max_format。
// 26.x 起只认新格式，实测 pack_format 会被完全忽略。
int PackFormatFor(const std::string& version) {
    if (StartsWith(version, "26.")) return 97;
    if (StartsWith(version, "1.21")) return 34;
    if (StartsWith(version, "1.20")) return 15;
    if (StartsWith(version, "1.19")) return 9;
    if (StartsWith(version, "1.18")) return 8;
    if (StartsWith(version, "1.17")) return 7;
    if (StartsWith(version, "1.16")) return 6;
    if (StartsWith(version, "1.15")) return 5;
    if (StartsWith(version, "1.14") || StartsWith(version, "1.13")) return 4;
    return 3;
}

}  // namespace

bool WriteLocalSkinPack(const std::wstring& runtimeDir, const std::wstring& gameDir,
                        const std::string& versionId, const Account& account) {
    if (runtimeDir.empty()) return false;

    const std::wstring packDir = fs::Join(runtimeDir, L"resourcepacks");
    const std::wstring packPath = fs::Join(packDir, Utf8ToWide(kSkinPackName));
    const std::wstring optionsPath = fs::Join(runtimeDir, L"options.txt");
    const std::string rawOptions = fs::ReadText(optionsPath);

    std::string bytes;
    const std::wstring source = LocalSkinPath(account);
    if (!source.empty() && fs::Exists(source)) bytes = fs::ReadText(source);

    // 一张图要复制成 20 份，皮肤本身不该有几百 KB；超了就是用户塞了别的东西
    const bool usable = bytes.size() >= 8 && bytes.size() <= 512 * 1024;
    if (!usable) {
        if (fs::Exists(packPath)) fs::DeleteTree(packPath);
        if (!rawOptions.empty()) fs::WriteTextAtomic(optionsPath, ToggleSkinPack(rawOptions, false));
        return false;
    }

    // 1.20.2 之后默认皮肤改成「按 UUID 从多套里挑」，所以九套 × 两种手臂模型都要换，
    // 老版本则是 entity/steve.png、entity/alex.png 两个路径
    static const char* kModels[] = {"wide", "slim"};
    static const char* kDefaults[] = {"steve", "alex", "ari", "efe", "kai",
                                      "makena", "noor", "sunny", "zuri"};
    std::vector<std::pair<std::string, std::string>> entries;

    // mcmeta 有两代写法：老版本读 pack_format / supported_formats，
    // 26.x 起只认 min_format / max_format（数组形式：[主版本, 次版本]）。
    // 两代字段混在同一个文件里没实测过，所以按版本各写一套，不赌兼容。
    const std::string baseVersion = BaseVersionOf(gameDir, versionId);
    nlohmann::json pack;
    pack["description"] = "Voxel 本地皮肤";
    if (StartsWith(baseVersion, "26.")) {
        pack["min_format"] = nlohmann::json::array({1, 0});
        pack["max_format"] = nlohmann::json::array({999, 0});
    } else {
        pack["pack_format"] = PackFormatFor(baseVersion);
        pack["supported_formats"] = {{"min_inclusive", 1}, {"max_inclusive", 999}};
    }
    entries.emplace_back("pack.mcmeta", nlohmann::json{{"pack", pack}}.dump());
    for (const char* model : kModels) {
        for (const char* name : kDefaults) {
            entries.emplace_back(std::string("assets/minecraft/textures/entity/player/") + model +
                                     "/" + name + ".png",
                                 bytes);
        }
    }
    entries.emplace_back("assets/minecraft/textures/entity/steve.png", bytes);
    entries.emplace_back("assets/minecraft/textures/entity/alex.png", bytes);

    if (!fs::EnsureDir(packDir)) return false;
    if (!fs::WriteTextAtomic(packPath, BuildStoredZip(entries))) return false;
    fs::WriteTextAtomic(optionsPath, ToggleSkinPack(rawOptions, true));
    return true;
}

}  // namespace voxel::skin
