#include "launch.h"

#include "core/config.h"
#include "core/dirs.h"
#include "core/fs.h"
#include "core/installer.h"
#include "core/proc.h"
#include "core/util.h"

#include "platform/process.h"
#include "net/http.h"

#ifdef _WIN32
#include <windows.h>
#endif

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <cwctype>
#include <fstream>
#include <map>
#include <sstream>
#include <vector>

namespace voxel {
namespace {

// Windows 命令行上限 32767，留一点余量；POSIX 的 ARG_MAX 通常约 2MB，
// 但 Java 的 @argfile 仍适合在参数很多时提前启用。
#ifdef _WIN32
constexpr long long kCommandLineLimit = 30000;
#else
constexpr long long kCommandLineLimit = 120000;
#endif

// 游戏/Java 的 stdout 在中文 Windows 上可能是 GBK 等本地代码页（不是 UTF-8）；
// 直接塞进 nlohmann JSON 会在 dump() 抛 type_error.316，导致启动流程被误报失败。
// 优先按 UTF-8 验证，失败则按系统 ANSI 代码页（CP_ACP）解码为 UTF-8。
std::string DecodeConsoleText(const std::string& raw) {
#ifdef _WIN32
    if (raw.empty()) return raw;
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, raw.data(), static_cast<int>(raw.size()),
                            nullptr, 0) > 0) {
        return raw;
    }
    const UINT acp = GetACP();
    const int wideLen = MultiByteToWideChar(acp, 0, raw.data(), static_cast<int>(raw.size()),
                                            nullptr, 0);
    if (wideLen > 0) {
        std::wstring wide(static_cast<size_t>(wideLen), L'\0');
        MultiByteToWideChar(acp, 0, raw.data(), static_cast<int>(raw.size()), wide.data(), wideLen);
        return WideToUtf8(wide);
    }
#endif
    // 兜底：保留 ASCII，非法字节替换为占位符，绝不让 JSON 序列化崩溃
    std::string out;
    out.reserve(raw.size());
    for (unsigned char ch : raw) out.push_back(ch < 0x80 ? static_cast<char>(ch) : '?');
    return out;
}

std::string NowIso() {
    using namespace std::chrono;
    const std::time_t seconds = system_clock::to_time_t(system_clock::now());
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &seconds);
#else
    gmtime_r(&seconds, &utc);
#endif
    char buffer[64]{};
    std::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02dT%02d:%02d:%02dZ", utc.tm_year + 1900,
                  utc.tm_mon + 1, utc.tm_mday, utc.tm_hour, utc.tm_min, utc.tm_sec);
    return buffer;
}

// 首次启动时游戏默认英文界面，还会弹无障碍引导页。启动前改写 options.txt：
// 语言设为简体中文、onboardAccessibility 设为 false。
// 只覆盖这两个键，玩家在游戏里调过的其它选项原样保留。
void ApplyChineseDefaults(const std::wstring& runtimeDir) {
    const std::wstring path = fs::Join(runtimeDir, L"options.txt");
    const std::string raw = fs::ReadText(path);

    std::vector<std::string> lines;
    size_t begin = 0;
    while (begin < raw.size()) {
        const size_t end = raw.find('\n', begin);
        std::string line =
            end == std::string::npos ? raw.substr(begin) : raw.substr(begin, end - begin);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(line);
        if (end == std::string::npos) break;
        begin = end + 1;
    }

    bool hasLang = false;
    bool hasOnboard = false;
    for (auto& line : lines) {
        if (line.rfind("lang:", 0) == 0) {
            line = "lang:zh_cn";
            hasLang = true;
        } else if (line.rfind("onboardAccessibility:", 0) == 0) {
            line = "onboardAccessibility:false";
            hasOnboard = true;
        }
    }
    if (!hasLang) lines.push_back("lang:zh_cn");
    if (!hasOnboard) lines.push_back("onboardAccessibility:false");

    std::string out;
    for (const auto& line : lines) {
        out += line;
        out.push_back('\n');
    }
    fs::WriteTextAtomic(path, out);
}

bool UsableArgument(const std::string& value) {
    if (value.find_first_not_of(" \t") == std::string::npos) return false;
    if (value.find("${") != std::string::npos) return false;
    return true;
}

std::vector<std::string> SplitArgs(const std::string& text) {
    std::vector<std::string> out;
    std::string current;
    bool quoted = false;
    char quoteChar = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        const char ch = text[i];
        if (quoted) {
            if (ch == quoteChar) {
                quoted = false;
                continue;
            }
            current.push_back(ch);
            continue;
        }
        if (ch == '"' || ch == '\'') {
            quoted = true;
            quoteChar = ch;
            continue;
        }
        if (ch == ' ' || ch == '\t') {
            if (!current.empty()) {
                out.push_back(current);
                current.clear();
            }
            continue;
        }
        current.push_back(ch);
    }
    if (!current.empty()) out.push_back(current);
    return out;
}

std::string Substitute(const std::string& input, const std::map<std::string, std::string>& values) {
    std::string out;
    out.reserve(input.size());
    size_t index = 0;
    while (index < input.size()) {
        if (input.compare(index, 2, "${") == 0) {
            const size_t close = input.find('}', index + 2);
            if (close != std::string::npos) {
                const std::string key = input.substr(index + 2, close - index - 2);
                const auto it = values.find(key);
                if (it != values.end()) {
                    out += it->second;
                } else {
                    out.append(input, index, close - index + 1);  // 保留原样，交给 UsableArgument 丢弃
                }
                index = close + 1;
                continue;
            }
        }
        out.push_back(input[index]);
        ++index;
    }
    return out;
}

std::vector<std::string> CollectArguments(const nlohmann::json& entries,
                                          const std::map<std::string, std::string>& values) {
    std::vector<std::string> out;
    if (!entries.is_array()) return out;
    for (const auto& entry : entries) {
        if (entry.is_string()) {
            const std::string raw = entry.get<std::string>();
            const std::string resolved = Substitute(raw, values);
            if (UsableArgument(resolved)) {
                out.push_back(resolved);
            } else if (raw.rfind("${", 0) == 0 && !out.empty() && out.back().rfind("--", 0) == 0) {
                // 纯占位符解析不出来时，把前一个参数也丢掉，
                // 否则会留下一个悬空的 --versionType，把后面的 --width 吃掉
                out.pop_back();
            }
            continue;
        }
        if (!entry.is_object()) continue;
        if (entry.contains("rules") && !RulesAllowJson(entry["rules"])) continue;

        std::vector<std::string> raw;
        if (entry.contains("value") && entry["value"].is_string()) {
            raw.push_back(entry["value"].get<std::string>());
        } else if (entry.contains("value") && entry["value"].is_array()) {
            for (const auto& item : entry["value"]) {
                if (item.is_string()) raw.push_back(item.get<std::string>());
            }
        }
        std::vector<std::string> resolved;
        bool usable = true;
        for (const auto& item : raw) {
            const std::string value = Substitute(item, values);
            if (!UsableArgument(value)) {
                usable = false;
                break;
            }
            resolved.push_back(value);
        }
        if (!usable) continue;  // 整条丢弃，避免留下一个悬空的 flag
        out.insert(out.end(), resolved.begin(), resolved.end());
    }
    return out;
}

// 清单里的 -cp / -Djava.class.path 必须清掉：类路径由启动器统一生成，
// 否则命令行里会出现两个 -cp，Java 直接用空的那一个。
std::vector<std::string> SanitizeJvmArguments(const std::vector<std::string>& input,
                                             bool blockAgents = false) {
    std::vector<std::string> out;
    for (size_t index = 0; index < input.size(); ++index) {
        const std::string value = input[index];
        if (value.empty()) continue;
        if (value == "-cp" || value == "-classpath" || value == "--class-path") {
            if (index + 1 < input.size()) ++index;
            continue;
        }
        if (value.rfind("-cp=", 0) == 0 || value.rfind("-classpath=", 0) == 0) continue;
        if (value.rfind("-Djava.class.path", 0) == 0) continue;
        if (value.find("${") != std::string::npos) continue;
        // 版本 json 是外部内容：-javaagent / -agentlib / -Xbootclasspath 都能让 JVM
        // 在启动时加载任意本地代码，等于把「下载了一个版本」变成「执行了别人的程序」。
        // 用户自己在设置里填的 JVM 参数不受这条限制。
        if (blockAgents && (value.rfind("-javaagent", 0) == 0 ||
                            value.rfind("-agentlib", 0) == 0 ||
                            value.rfind("-agentpath", 0) == 0 ||
                            value.rfind("-Xbootclasspath", 0) == 0)) {
            continue;
        }
        out.push_back(value);
    }
    return out;
}

std::vector<std::string> SanitizeGameArguments(const std::vector<std::string>& input,
                                               const std::string& mainClass) {
    std::vector<std::string> out;
    for (const auto& value : input) {
        if (value.empty()) continue;
        if (value == "-cp" || value == "-classpath") continue;
        if (value.rfind("-Djava.class.path", 0) == 0) continue;
        if (!mainClass.empty() && value == mainClass) continue;
        out.push_back(value);
    }
    return out;
}

std::string LevelOf(const std::string& line) {
    if (line.find("ERROR") != std::string::npos || line.find("Exception") != std::string::npos ||
        line.find("FATAL") != std::string::npos) {
        return "ERROR";
    }
    if (line.find("WARN") != std::string::npos) return "WARN";
    return "INFO";
}

std::wstring LogFile() {
    const std::wstring dir = fs::Join(UserDataDir(), L"logs");
    fs::EnsureDir(dir);
    return fs::Join(dir, L"latest.log");
}

// 每个会话一份日志：同时开两个游戏时各自写各自的文件，不会互相覆盖
std::wstring SessionLogFile(int sessionId) {
    const std::wstring dir = fs::Join(UserDataDir(), L"logs");
    fs::EnsureDir(dir);
    if (sessionId <= 1) return fs::Join(dir, L"latest.log");
    return fs::Join(dir, L"latest-" + std::to_wstring(sessionId) + L".log");
}

struct BuiltArguments {
    std::vector<std::wstring> commandLine;
    std::vector<std::wstring> classpath;
    std::wstring mainClass;
    std::vector<std::wstring> notes;
    std::wstring error;
};

bool FileEx(const std::wstring& path) { return fs::Exists(path); }

// 外置 Yggdrasil（LittleSkin 等）账户：确保 authlib-injector 已缓存到本机。
// 该代理会把游戏的认证/皮肤请求重定向到账户的认证服务器，否则第三方 JWT 会被发给
// Mojang 官方服务，游戏日志出现大量 401（Failed to fetch user properties / Realms）。
std::wstring EnsureAuthlibInjector(const nlohmann::json& settings, std::wstring* error) {
    const std::wstring dir = fs::Join(UserDataDir(), L"runtime");
    const std::wstring jar = fs::Join(dir, L"authlib-injector.jar");
    if (fs::Exists(jar) && fs::FileSize(jar) > 16384) return jar;
    if (!fs::EnsureDir(dir)) {
        if (error) *error = L"无法创建运行库目录";
        return std::wstring();
    }
    const std::wstring metaUrls[] = {
        L"https://authlib-injector.yushi.moe/artifact/latest.json",
        L"https://bmclapi2.bangbang93.com/mirrors/authlib-injector/artifact/latest.json",
    };
    std::string body;
    std::wstring netError;
    nlohmann::json meta;
    for (const auto& url : metaUrls) {
        body.clear();
        if (!net::GetText(url, settings, body, &netError)) continue;
        meta = nlohmann::json::parse(body, nullptr, false);
        if (meta.is_object() && meta.contains("download_url")) break;
        meta = nlohmann::json();
    }
    if (!meta.is_object() || !meta.contains("download_url")) {
        if (error) *error = L"无法获取 authlib-injector 版本信息" +
                             (netError.empty() ? std::wstring() : L"：" + netError);
        return std::wstring();
    }
    std::vector<std::string> candidates;
    const auto addCandidate = [&](const std::string& url) {
        if (url.rfind("https://", 0) == 0) candidates.push_back(url);
    };
    addCandidate(meta.value("download_url", std::string()));
    const int build = meta.value("build_number", 0);
    const std::string version = meta.value("version", std::string());
    if (build > 0 && !version.empty()) {
        addCandidate("https://bmclapi2.bangbang93.com/mirrors/authlib-injector/artifact/" +
                     std::to_string(build) + "/authlib-injector-" + version + ".jar");
    }
    for (const auto& url : candidates) {
        const std::wstring temp = fs::UniqueTempPath(L"authlib-injector");
        std::wstring dlError;
        if (!net::GetFileParallel(Utf8ToWide(url), temp, settings, &dlError, {}, nullptr)) {
            fs::DeleteTree(temp);
            netError = dlError.empty() ? netError : dlError;
            continue;
        }
        // 下载结果必须是 JAR（ZIP）且体积合理；校验通过后原子替换缓存。
        std::string magic = fs::ReadText(temp).substr(0, 2);
        if (magic != "PK" || fs::FileSize(temp) < 16384) {
            fs::DeleteTree(temp);
            netError = L"下载到的文件不是有效的 JAR";
            continue;
        }
        if (fs::MoveFile(temp, jar, true)) return jar;
        fs::DeleteTree(temp);
        netError = L"无法写入 authlib-injector 缓存";
    }
    if (error) *error = L"下载 authlib-injector 失败（" +
                         (netError.empty() ? std::wstring(L"网络错误") : netError) + L"）";
    return std::wstring();
}

BuiltArguments BuildArguments(const ResolvedVersion& version, const nlohmann::json& settings,
                              const Account& account, const std::wstring& gameDir,
                              const std::wstring& runtimeDir) {
    BuiltArguments built;
    const nlohmann::json& manifest = version.manifest;

    const std::wstring nativesDir = fs::Join(fs::Join(gameDir, L"bin"), Utf8ToWide(version.id));
    fs::EnsureDir(nativesDir);
    const std::wstring librariesDir = fs::Join(gameDir, L"libraries");
    const std::wstring assetsRoot = fs::Join(gameDir, L"assets");
    const std::wstring clientJar =
        fs::Join(fs::Join(gameDir, L"versions"), fs::Join(Utf8ToWide(version.jarId),
                                                          Utf8ToWide(version.jarId) + L".jar"));

    const std::string assetIndexId =
        manifest.contains("assetIndex") && manifest["assetIndex"].is_object()
            ? manifest["assetIndex"].value("id", std::string("legacy"))
            : manifest.value("assets", std::string("legacy"));
    const std::string assetsVersion = manifest.value("assets", assetIndexId);
    const bool legacyAssets = assetsVersion == "pre-1.6" || assetsVersion == "legacy";
    const std::wstring gameAssetsDir = legacyAssets ? fs::Join(runtimeDir, L"resources") : assetsRoot;

    // ---- 类路径：库 artifact + 客户端 jar 收尾 ----
    std::vector<std::wstring> classpath;
    {
        std::vector<std::wstring> seen;
        if (manifest.contains("libraries") && manifest["libraries"].is_array()) {
            for (const auto& library : manifest["libraries"]) {
                if (!library.is_object()) continue;
                if (library.contains("rules") && !RulesAllowJson(library["rules"])) continue;

                std::wstring path;
                if (library.contains("downloads") && library["downloads"].is_object() &&
                    library["downloads"].contains("artifact") &&
                    library["downloads"]["artifact"].is_object() &&
                    library["downloads"]["artifact"].contains("path")) {
                    const std::string relative =
                        library["downloads"]["artifact"]["path"].get<std::string>();
                    std::wstring current = librariesDir;
                    std::string part;
                    for (size_t i = 0; i <= relative.size(); ++i) {
                        if (i == relative.size() || relative[i] == '/') {
                            if (!part.empty()) {
                                current = fs::Join(current, Utf8ToWide(part));
                                part.clear();
                            }
                            continue;
                        }
                        part.push_back(relative[i]);
                    }
                    path = current;
                } else {
                    // 只有 name 的老式库：libraries/group/name/version/name-version.jar
                    const std::string name = library.value("name", std::string());
                    std::vector<std::string> parts;
                    std::string token;
                    for (char ch : name) {
                        if (ch == ':') {
                            parts.push_back(token);
                            token.clear();
                        } else {
                            token.push_back(ch);
                        }
                    }
                    parts.push_back(token);
                    if (parts.size() >= 3) {
                        std::wstring relative;
                        for (size_t i = 0; i < parts[0].size(); ++i) {
                            relative.push_back(parts[0][i] == '.' ? L'/' : parts[0][i]);
                        }
                        path = fs::Join(librariesDir, relative);
                        path = fs::Join(path, Utf8ToWide(parts[1]));
                        path = fs::Join(path, Utf8ToWide(parts[2]));
                        path = fs::Join(path, Utf8ToWide(parts[1] + "-" + parts[2] +
                                                         (parts.size() > 3 ? "-" + parts[3] : "") +
                                                         ".jar"));
                    }
                }
                if (path.empty() || !FileEx(path)) continue;
                const std::wstring key = path;
                if (std::find(seen.begin(), seen.end(), key) != seen.end()) continue;
                seen.push_back(key);
                classpath.push_back(path);
            }
        }
    }
    if (FileEx(clientJar)) classpath.push_back(clientJar);
    else built.notes.push_back(L"客户端 jar 缺失：" + clientJar);

    if (classpath.empty()) {
        built.error = L"没有任何可用的运行库（classpath 为空），请先校验并修补游戏文件";
        return built;
    }

    // ---- 占位符 ----
    const std::string uuid = account.uuid;
    const std::string token = account.accessToken.empty() ? "0" : account.accessToken;
    const std::string userType = account.type == "msa" ? "Xbox"
                                 : account.type == "yggdrasil" ? "Mojang" : "legacy";

    std::map<std::string, std::string> values;
    values["auth_player_name"] = account.name;
    values["version_name"] = version.id;
    values["game_directory"] = WideToUtf8(runtimeDir);
    values["assets_root"] = WideToUtf8(gameAssetsDir);
    values["game_assets"] = WideToUtf8(gameAssetsDir);
    values["assets_index_name"] = assetIndexId;
    values["auth_uuid"] = uuid;
    values["uuid"] = uuid;
    values["auth_access_token"] = token;
    values["access_token"] = token;
    values["auth_session"] = "token:" + token + ":" + uuid;
    values["auth_xuid"] = "0";
    values["clientid"] = "0";
    values["user_type"] = userType;
    values["user_properties"] = "{}";
    values["natives_directory"] = WideToUtf8(nativesDir);
    values["launcher_name"] = "VoxelLauncher";
    values["launcher_version"] = "1.2";
    // 少了这个占位符，--versionType 就成了悬空参数，会把后面的 --width 当成它的值，
    // 结果窗口尺寸失效（日志里能看到 --versionType --width 1280 --height 720）
    values["version_type"] = manifest.value("type", std::string("release"));
#ifdef _WIN32
    values["classpath_separator"] = ";";
#else
    values["classpath_separator"] = ":";
#endif
    values["resolution_width"] = std::to_string(settings.value("windowWidth", 1280));
    values["resolution_height"] = std::to_string(settings.value("windowHeight", 720));
    values["library_directory"] = WideToUtf8(librariesDir);
    values["primary_jar"] = WideToUtf8(clientJar);

    // ---- 参数 ----
    std::vector<std::string> jvmRaw;
    if (manifest.contains("arguments") && manifest["arguments"].is_object() &&
        manifest["arguments"].contains("jvm")) {
        jvmRaw = CollectArguments(manifest["arguments"]["jvm"], values);
    }
    std::vector<std::string> gameRaw;
    if (manifest.contains("arguments") && manifest["arguments"].is_object() &&
        manifest["arguments"].contains("game")) {
        gameRaw = CollectArguments(manifest["arguments"]["game"], values);
    }
    if (gameRaw.empty() && manifest.contains("minecraftArguments") &&
        manifest["minecraftArguments"].is_string()) {
        for (const auto& arg : SplitArgs(manifest["minecraftArguments"].get<std::string>())) {
            gameRaw.push_back(Substitute(arg, values));
        }
    }
    if (gameRaw.empty()) built.notes.push_back(L"版本 JSON 没有游戏参数");

    const std::vector<std::string> cleanJvm = SanitizeJvmArguments(jvmRaw, /*blockAgents=*/true);
    const std::string mainClass = manifest.value("mainClass", std::string("net.minecraft.client.main.Main"));
    const std::vector<std::string> cleanGame = SanitizeGameArguments(gameRaw, mainClass);

    std::vector<std::string> options = cleanJvm;
    options.push_back("-Xmx" + std::to_string(settings.value("maxMemory", 4096)) + "M");
    options.push_back("-Xms" + std::to_string(settings.value("minMemory", 1024)) + "M");

    const std::string userJvm = settings.value("jvmArgs", std::string());
    if (!userJvm.empty()) {
        const std::vector<std::string> parsed = SanitizeJvmArguments(SplitArgs(userJvm));
        options.insert(options.end(), parsed.begin(), parsed.end());
    }

    // 外置 Yggdrasil 账户必须通过 authlib-injector 启动，否则游戏会把第三方令牌直接发给
    // Mojang 官方接口并产生 401（用户日志里的 Failed to fetch user properties / Realms 401）。
    if (account.type == "yggdrasil" && !account.server.empty()) {
        std::wstring injectorError;
        const std::wstring injector = EnsureAuthlibInjector(settings, &injectorError);
        if (injector.empty()) {
            built.error = L"外置登录运行库准备失败：" + injectorError;
            return built;
        }
        options.push_back("-javaagent:" + WideToUtf8(injector) + "=" + account.server);
        options.push_back("-Dauthlibinjector.side=client");
        built.notes.push_back(L"已为 Yggdrasil 账户注入 authlib-injector");
    }

    bool hasLibraryPath = false;
    for (const auto& option : options) {
        if (option.rfind("-Djava.library.path=", 0) == 0) hasLibraryPath = true;
    }
    if (!hasLibraryPath) {
        options.insert(options.begin(), "-Djava.library.path=" + WideToUtf8(nativesDir));
        built.notes.push_back(L"已注入 -Djava.library.path=" + nativesDir);
    }

    // log4j 配置：没有它，现代版本会在控制台刷一堆 "No appenders" 警告
    if (manifest.contains("logging") && manifest["logging"].is_object() &&
        manifest["logging"].contains("client") && manifest["logging"]["client"].is_object() &&
        manifest["logging"]["client"].contains("file") &&
        manifest["logging"]["client"]["file"].is_object()) {
        const std::string id =
            manifest["logging"]["client"]["file"].value("id", std::string());
        if (!id.empty()) {
            const std::wstring config = fs::Join(fs::Join(gameDir, L"assets"),
                                                 fs::Join(L"log_configs", Utf8ToWide(id)));
            if (FileEx(config)) {
                options.push_back("-Dlog4j.configurationFile=" + WideToUtf8(config));
            }
        }
    }

    std::wstring joinedClasspath;
    for (size_t i = 0; i < classpath.size(); ++i) {
#ifdef _WIN32
        if (i) joinedClasspath += L";";
#else
        if (i) joinedClasspath += L":";
#endif
        joinedClasspath += classpath[i];
    }

    built.classpath = classpath;
    built.mainClass = Utf8ToWide(mainClass);

    std::vector<std::wstring> args;
    for (const auto& option : options) args.push_back(Utf8ToWide(option));
    args.push_back(L"-cp");
    args.push_back(joinedClasspath);
    args.push_back(built.mainClass);
    for (const auto& arg : cleanGame) args.push_back(Utf8ToWide(arg));

    // 分辨率：清单里那对 --width/--height 挂在 has_custom_resolution feature 下，
    // 现在 feature 不匹配会被丢掉，所以窗口尺寸由启动器自己给。
    {
        auto hasArg = [&args](const std::wstring& name) {
            for (const auto& arg : args) {
                if (arg == name) return true;
            }
            return false;
        };
        if (!hasArg(L"--width") && !hasArg(L"--height")) {
            args.push_back(L"--width");
            args.push_back(std::to_wstring(settings.value("windowWidth", 1280)));
            args.push_back(L"--height");
            args.push_back(std::to_wstring(settings.value("windowHeight", 720)));
        }
    }

    if (settings.value("fullscreen", false)) {
        bool already = false;
        for (const auto& arg : args) {
            if (arg == L"--fullscreen") already = true;
        }
        if (!already) args.push_back(L"--fullscreen");
    }

    built.commandLine = args;
    return built;
}

// 看起来像 JWT 的字符串（正版 / 外置登录的 accessToken 都是这个形状）：
// 三段 base64，以 ey 开头。老版本把令牌当位置参数传，靠 flag 名遮不住，只能按形状认。
bool LooksLikeToken(const std::wstring& arg) {
    if (arg.size() < 40 || arg.compare(0, 2, L"ey") != 0) return false;
    int dots = 0;
    for (const wchar_t ch : arg) {
        if (ch == L'.') ++dots;
        else if (!iswalnum(ch) && ch != L'-' && ch != L'_') return false;
    }
    return dots == 2;
}

std::wstring MaskedCommand(const std::wstring& javaPath, const std::vector<std::wstring>& args,
                           const std::string& secret = std::string()) {
    const std::wstring secretWide = Utf8ToWide(secret);
    std::wstring text = proc::Quote(javaPath);
    bool maskNext = false;
    for (const auto& arg : args) {
        if (maskNext) {
            text += L" **********";
            maskNext = false;
            continue;
        }
        // 1) 值与账户令牌完全相同 2) 形如 JWT 3) 老版本的 "token:<jwt>:<uuid>"
        if ((!secretWide.empty() && arg == secretWide) || LooksLikeToken(arg)) {
            text += L" **********";
            continue;
        }
        if (arg.rfind(L"token:", 0) == 0) {
            text += L" token:**********:<uuid>";
            continue;
        }
        text += L" " + proc::Quote(arg);
        // 令牌类参数一律遮蔽，避免正版登录接入后 clientToken 泄进日志
        if (arg == L"--accessToken" || arg == L"--clientToken") maskNext = true;
    }
    return text;
}

}  // namespace
Launcher& Launcher::Instance() {
    // 故意不析构：关闭启动器时可能有已脱离的会话线程还活着，
    // 静态析构掉互斥量和会话表会让它踩空。
    static Launcher* launcher = new Launcher();
    return *launcher;
}

nlohmann::json Launcher::SnapshotLocked() {
    nlohmann::json list = nlohmann::json::array();
    for (const auto& entry : sessions_) {
        const auto& session = entry.second;
        if (session->status == "idle") continue;
        list.push_back(nlohmann::json{{"sessionId", session->id},
                                      {"id", session->version},
                                      {"name", session->name},
                                      {"loader", session->loader},
                                      {"status", session->status},
                                      {"pid", session->pid},
                                      {"startedAt", session->startedAt}});
    }
    const std::string aggregate = list.empty() ? "idle" : "running";
    bool launching = false;
    for (const auto& item : list) {
        if (item.value("status", std::string()) == "launching") launching = true;
    }
    return nlohmann::json{{"status", launching ? "launching" : aggregate},
                          {"sessions", list},
                          {"account", accountJson_}};
}

void Launcher::EmitGame(const EmitFn& emit, const std::string& type, const nlohmann::json& data) {
    if (!emit) return;
    emit("game:event", nlohmann::json{{"type", type}, {"data", data}});
}

void Launcher::EmitState(const EmitFn& emit) {
    if (!emit) return;
    nlohmann::json state;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        state = SnapshotLocked();
    }
    EmitGame(emit, "state", state);
}

bool Launcher::Busy() {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& entry : sessions_) {
        if (entry.second->status == "launching" || entry.second->status == "cancelling") return true;
    }
    return false;
}

nlohmann::json Launcher::State() {
    std::lock_guard<std::mutex> lock(mutex_);
    return SnapshotLocked();
}

nlohmann::json Launcher::Start(const nlohmann::json& settings, const Account& account,
                               const std::wstring& gameDir, EmitFn emit) {
    if (account.name.empty()) throw std::runtime_error("请先登录账户");
    const std::string versionId = settings.value("version", std::string());
    if (versionId.empty()) throw std::runtime_error("请先选择一个 Minecraft 版本");

    // 先把已经结束的会话回收掉：它们的 worker 线程退出后没人 join 会一直占着句柄
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto it = sessions_.begin(); it != sessions_.end();) {
            if (it->second->status == "idle" && !it->second->worker.joinable()) {
                it = sessions_.erase(it);
            } else {
                ++it;
            }
        }
    }

    auto session = std::make_shared<Session>();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        // 同一个实例只允许开一个：两个进程共用一个版本目录会互相覆盖 options/存档/日志
        for (const auto& entry : sessions_) {
            if (entry.second->status == "idle") continue;
            if (entry.second->version == versionId) {
                throw std::runtime_error("实例 " + versionId + " 已经在运行中，请先关闭它再启动");
            }
        }
        session->id = nextId_++;
        session->version = versionId;
        session->loader = settings.value("loader", std::string("vanilla"));
        session->name = versionId;
        session->startedAt = std::chrono::duration_cast<std::chrono::seconds>(
                                 std::chrono::system_clock::now().time_since_epoch())
                                 .count();
        accountJson_ = account.ToJson();
        sessions_[session->id] = session;
    }
    // 打包一层 emit：启动器关闭后把 emitAlive 置 false，残留线程就不会再往界面投消息
    session->emitAlive = std::make_shared<std::atomic<bool>>(true);
    const auto alive = session->emitAlive;
    EmitFn guarded = [emit, alive](const std::string& event, const nlohmann::json& payload) {
        if (!emit || !alive->load()) return;
        emit(event, payload);
    };
    session->worker = std::thread(&Launcher::Run, this, session, settings, account, gameDir, guarded);
    return nlohmann::json{{"ok", true}, {"sessionId", session->id}, {"status", "launching"}};
}

void Launcher::Cancel() {
    std::vector<std::shared_ptr<Session>> targets;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& entry : sessions_) {
            if (entry.second->status == "launching" || entry.second->status == "cancelling") {
                targets.push_back(entry.second);
            }
        }
    }
    for (const auto& session : targets) {
        session->cancel = true;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (session->status == "launching") session->status = "cancelling";
        }
    }
}

bool Launcher::CancelSession(int sessionId) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = sessions_.find(sessionId);
    if (it == sessions_.end()) return false;
    const auto& session = it->second;
    session->cancel = true;
    if (session->status == "launching" || session->status == "running") {
        session->status = "cancelling";
    }
    // 在锁内读取并终止进程句柄：RunImpl 清理句柄与 CloseProcess 也受同一把锁保护，
    // 避免句柄被关闭/复用后再被 CancelSession 使用。
    if (session->process) {
        platform::TerminateProcessHandle(session->process);
    }
    return true;
}

void Launcher::Shutdown() {
    std::vector<std::shared_ptr<Session>> joinList;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto it = sessions_.begin(); it != sessions_.end();) {
            const auto& session = it->second;
            if (session->status == "running") {
                // 已经跑起来的游戏脱离启动器：关窗口不杀进程，线程交给系统回收。
                // 先把 emit 关掉，避免它继续往已销毁的界面推事件。
                if (session->emitAlive) session->emitAlive->store(false);
                if (session->worker.joinable()) session->worker.detach();
                it = sessions_.erase(it);
                continue;
            }
            // 还在启动/取消阶段的才需要收尾：锁内置位取消并终止尚未进入运行的进程，
            // 释放锁后再 join，避免持锁 join 导致 worker 无法进入 FinishSession 抢锁而死锁。
            session->cancel = true;
            if (session->process) platform::TerminateProcessHandle(session->process);
            if (session->worker.joinable()) joinList.push_back(session);
            ++it;
        }
    }
    for (const auto& session : joinList) {
        if (session->worker.joinable()) session->worker.join();
    }
}

void Launcher::SetRunning(const std::shared_ptr<Session>& session, uint32_t pid) {
    std::lock_guard<std::mutex> lock(mutex_);
    session->status = "running";
    session->pid = pid;
}

void Launcher::FinishSession(const std::shared_ptr<Session>& session) {
    std::lock_guard<std::mutex> lock(mutex_);
    session->status = "idle";
    session->pid = 0;
    session->process = platform::kInvalidProcess;
}

void Launcher::Run(std::shared_ptr<Session> session, nlohmann::json settings, Account account,
                   std::wstring gameDir, EmitFn emit) {
    // 启动链路里全是外部输入（配置、版本 JSON、清单、Java 探测），任何一处抛异常
    // 都不能把整个启动器带崩：捕获后统一报错，并且只结束这一个会话。
    try {
        RunImpl(session, std::move(settings), std::move(account), std::move(gameDir), emit);
    } catch (const std::exception& error) {
        FinishSession(session);
        EmitGame(emit, "error",
                 nlohmann::json{{"sessionId", session->id},
                                {"message", std::string("启动失败：") + error.what()}});
        EmitState(emit);
    } catch (...) {
        FinishSession(session);
        EmitGame(emit, "error",
                 nlohmann::json{{"sessionId", session->id}, {"message", "启动失败：未知错误"}});
        EmitState(emit);
    }
}

void Launcher::RunImpl(const std::shared_ptr<Session>& session, nlohmann::json settings,
                       Account account, std::wstring gameDir, EmitFn emit) {
    const int sid = session->id;
    auto emitSession = [&](const std::string& type, nlohmann::json data) {
        data["sessionId"] = sid;
        EmitGame(emit, type, data);
    };
    auto finishIdle = [&]() {
        FinishSession(session);
        EmitState(emit);
    };
    auto fail = [&](const std::wstring& message) {
        emitSession("error", nlohmann::json{{"message", WideToUtf8(message)}});
        finishIdle();
    };

    // 与安装/校验/删除共用实例操作锁：整个启动准备（解析清单、写本地皮肤包、校验/补全文件）
    // 与拉取进程串行执行，防止删除/覆盖正在读取的实例文件。进入运行态后立即释放，不影响游戏。
    std::unique_lock<std::recursive_mutex> instanceOpLock(InstanceOperationMutex());
    EmitState(emit);
    emitSession("phase", nlohmann::json{{"key", "prepare"},
                                        {"step", 0},
                                        {"label", "正在准备启动"},
                                        {"detail", settings.value("version", std::string())},
                                        {"done", false}});

    const std::string versionId = settings.value("version", std::string());
    std::wstring error;
    ResolvedVersion version = ResolveVersion(gameDir, settings, versionId, &error);
    if (version.manifest.is_null() || version.id.empty()) {
        fail(error.empty() ? L"版本解析失败" : error);
        return;
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        session->name = version.id;
    }
    if (session->cancel.load()) {
        emitSession("cancelled", nlohmann::json::object());
        finishIdle();
        return;
    }

    // 版本隔离时游戏目录落在 versions/<id>，库与资源仍在公共根目录。
    // 是否隔离由 PCL 风格策略 + 单版本覆盖决定，见 config.h
    const std::wstring runtimeDir = RuntimeDirFor(settings, gameDir, version.id);
    fs::EnsureDir(runtimeDir);

    // 启动前写入中文界面与跳过无障碍引导（可在设置里关闭）
    if (settings.value("gameChinese", true)) ApplyChineseDefaults(runtimeDir);

    emitSession("phase", nlohmann::json{{"key", "download"},
                                        {"step", 1},
                                        {"label", "正在检查游戏文件"},
                                        {"detail", version.id},
                                        {"done", false}});

    VersionPlan plan;
    const std::string launchTaskId = "launch:" + std::to_string(sid);
    const bool installed =
        EnsureVersion(version, settings, gameDir, &session->cancel,
                      [&](const nlohmann::json& data) {
                          nlohmann::json tagged = data;
                          tagged["taskId"] = launchTaskId;
                          tagged["sessionId"] = sid;
                          EmitGame(emit, "progress", tagged);
                      },
                      &error, &plan);
    for (const auto& note : plan.notes) {
        emitSession("log", nlohmann::json{{"level", "WARN"},
                                          {"message", WideToUtf8(note)},
                                          {"time", NowIso()}});
    }
    if (!installed) {
        if (session->cancel.load()) {
            emitSession("cancelled", nlohmann::json::object());
            finishIdle();
        } else {
            fail(error.empty() ? L"游戏文件不完整" : error);
        }
        return;
    }
    if (session->cancel.load()) {
        emitSession("cancelled", nlohmann::json::object());
        finishIdle();
        return;
    }

    emitSession("phase", nlohmann::json{{"key", "install"},
                                        {"step", 2},
                                        {"label", "正在准备运行环境"},
                                        {"detail", "匹配 Java 运行时"},
                                        {"done", false}});

    std::wstring javaError;
    JavaInfo java = SelectJava(settings, gameDir, version.javaMajor, &javaError);
    if (java.path.empty()) {
        fail(javaError.empty() ? L"未找到可用的 Java" : javaError);
        return;
    }
    emitSession("log", nlohmann::json{
                           {"level", "INFO"},
                           {"message", "使用 Java：" + WideToUtf8(java.path) +
                                           (java.version.empty() ? "" : "（" + WideToUtf8(java.version) + "）")},
                           {"time", NowIso()}});

    BuiltArguments built = BuildArguments(version, settings, account, gameDir, runtimeDir);
    for (const auto& note : built.notes) {
        emitSession("log", nlohmann::json{{"level", "WARN"},
                                          {"message", WideToUtf8(note)},
                                          {"time", NowIso()}});
    }
    if (!built.error.empty()) {
        fail(built.error);
        return;
    }

    std::wstring commandLine = proc::Quote(java.path);
    for (const auto& arg : built.commandLine) commandLine += L" " + proc::Quote(arg);

    // 命令行过长时把参数写进 @argfile（Java 9+ 支持）。
    std::wstring argFile;
    if (static_cast<long long>(commandLine.size()) > kCommandLineLimit) {
        if (java.major > 0 && java.major < 9) {
            fail(L"启动命令过长，请减少模组数量或改用 Java 9 以上版本");
            return;
        }
        argFile = fs::Join(fs::TempDir(), L"voxel-args-" +
                                              std::to_wstring(platform::CurrentProcessId()) + L"-" +
                                              std::to_wstring(sid) + L".txt");
        std::ostringstream content;
        for (const auto& arg : built.commandLine) {
#ifdef _WIN32
            std::wstring safe = arg;
            // argfile 里反斜杠是转义符，统一换成正斜杠（Java 在 Windows 上同样可用）
            std::replace(safe.begin(), safe.end(), L'\\', L'/');
            content << WideToUtf8(proc::Quote(safe)) << "\n";
#else
            std::string safe = WideToUtf8(arg);
            std::string quoted = "\"";
            for (const char ch : safe) {
                if (ch == '\\' || ch == '"') quoted.push_back('\\');
                quoted.push_back(ch);
            }
            quoted.push_back('"');
            content << quoted << "\n";
#endif
        }
        if (!fs::WriteText(argFile, content.str())) {
            fail(L"无法写入启动参数文件");
            return;
        }
        commandLine = proc::Quote(java.path) + L" @" + proc::Quote(argFile);
    }

    emitSession("log", nlohmann::json{{"level", "INFO"},
                                      {"message", WideToUtf8(MaskedCommand(java.path, built.commandLine,
                                                                           account.accessToken))},
                                      {"time", NowIso()}});

    emitSession("phase", nlohmann::json{{"key", "launch"},
                                        {"step", 3},
                                        {"label", "正在启动游戏"},
                                        {"detail", version.id},
                                        {"done", false}});

    if (session->cancel.load()) {
        emitSession("cancelled", nlohmann::json::object());
        finishIdle();
        return;
    }

    std::vector<std::wstring> spawnArgs = built.commandLine;
    if (!argFile.empty()) spawnArgs = {L"@" + argFile};

    platform::ChildProcess child;
    std::wstring spawnError;
    if (!platform::SpawnCaptured(java.path, spawnArgs, runtimeDir, &child, &spawnError)) {
        fail(spawnError.empty() ? L"无法启动 Java" : spawnError);
        return;
    }

    // 进程句柄、running 状态和 pid 在同一把锁内一次写入：CancelSession/Shutdown 不会看到
    // “进程已创建但状态还是 launching”或反过来的中间态。若准备期间已经收到取消，
    // 这里立即结束刚拉起的进程，避免关窗/取消时 join 卡在游戏运行期间。
    bool cancelledAfterSpawn = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        session->process = child.process;
        if (session->cancel.load()) {
            session->status = "cancelling";
            cancelledAfterSpawn = true;
        } else {
            session->status = "running";
            session->pid = child.pid;
        }
    }
    if (cancelledAfterSpawn) platform::TerminateProcessHandle(child.process);
    instanceOpLock.unlock();
    EmitState(emit);
    emitSession("phase", nlohmann::json{{"key", "launch"},
                                        {"step", 3},
                                        {"label", "游戏已启动"},
                                        {"detail", version.id},
                                        {"done", true}});

    std::ofstream logStream(fs::ToPath(SessionLogFile(sid)), std::ios::binary | std::ios::trunc);
    // unitbuf：日志及时落盘。默认全缓冲时游戏输出几十行才 flush 一次，
    // 一旦游戏崩溃，最后一段日志会丢在缓冲区里。
    logStream << std::unitbuf;
    auto writeLog = [&](const std::string& line, const std::string& level) {
        const std::string iso = NowIso();
        const std::string safeLine = DecodeConsoleText(line);
        emitSession("log", nlohmann::json{{"level", level}, {"message", safeLine}, {"time", iso}});
        if (logStream) logStream << "[" << iso << "] [" << level << "] " << safeLine << "\r\n";
    };

    // 逐行转发游戏控制台输出。
    //
    // 不用 buffer.erase(0, n) —— 那会把剩余内容整体前移，O(n²)；
    // 游戏一次刷几百行时开销可观。这里用 consumed 游标推进，攒够阈值再压一次。
    std::string buffer;
    size_t consumed = 0;
    char chunk[4096];
    int read = 0;
    while ((read = platform::ReadCaptured(child.output, chunk, sizeof(chunk))) > 0) {
        buffer.append(chunk, static_cast<size_t>(read));
        for (;;) {
            const size_t newline = buffer.find('\n', consumed);
            if (newline == std::string::npos) break;
            std::string line = buffer.substr(consumed, newline - consumed);
            consumed = newline + 1;
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) continue;
            writeLog(line, LevelOf(line));
        }
        // 已消费部分攒够阈值才搬一次，避免每行都 memmove
        if (consumed > 65536) {
            buffer.erase(0, consumed);
            consumed = 0;
        }
        if (buffer.size() > 262144) {  // 极端情况下不让缓冲无限增长
            writeLog(buffer.substr(consumed), "INFO");
            buffer.clear();
            consumed = 0;
        }
    }
    if (consumed < buffer.size()) {
        std::string tail = buffer.substr(consumed);
        if (!tail.empty() && tail.back() == '\r') tail.pop_back();
        if (!tail.empty()) writeLog(tail, LevelOf(tail));
    }
    int exitCode = 0;
    bool waitTimedOut = false;
    platform::WaitProcess(child.process, 5000, &exitCode, &waitTimedOut);

    {
        std::lock_guard<std::mutex> lock(mutex_);
        session->process = platform::kInvalidProcess;
    }
    platform::CloseProcess(child);
    if (!argFile.empty()) fs::DeleteTree(argFile);

    if (session->cancel.load()) {
        emitSession("cancelled", nlohmann::json::object());
        finishIdle();
        return;
    }

    // Windows 的 STILL_ACTIVE 与超时语义保持为 259，前端不用改
    const int code = waitTimedOut ? 259 : exitCode;
    if (code == 259) {
        // 等了 5 秒还没退：进程多半还挂着（用户在游戏里），如实说明而不是报崩溃
        emitSession("log", nlohmann::json{{"level", "INFO"},
                                          {"message", "游戏仍在运行，启动器不再等待其退出"},
                                          {"time", NowIso()}});
        emitSession("closed", nlohmann::json{{"code", code}});
        finishIdle();
        return;
    }
    if (code != 0) {
        emitSession("crash", nlohmann::json{{"code", code},
                                            {"message", "游戏进程异常退出（代码 " +
                                                            std::to_string(code) + "）"}});
    }
    emitSession("closed", nlohmann::json{{"code", code}});
    finishIdle();
}

}  // namespace voxel
