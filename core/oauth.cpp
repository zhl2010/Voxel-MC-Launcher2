#include "oauth.h"

#include "auth.h"
#include "crypto.h"
#include "fs.h"
#include "util.h"

#include "../net/http.h"

#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <thread>

namespace voxel::auth {
namespace {

// 微软官方的 Xbox Live 公共客户端 ID（Minecraft 启动器生态通用）
// 公共客户端 ID（FCL 所使用的 Microsoft 公共应用，已注册 localhost:29111–29115 回调 URI）。
// 旧 00000000402b5328 与 Prism 的 c36a9fb6... 均无法通过当前启动器的回调/设备码校验。
constexpr char kClientId[] = "d903cc0e-c3b4-4a3c-b347-06c2e6269be0";
constexpr char kScope[] = "XboxLive.signin offline_access";

constexpr wchar_t kDeviceCodeUrl[] =
    L"https://login.microsoftonline.com/consumers/oauth2/v2.0/devicecode";
constexpr wchar_t kTokenUrl[] =
    L"https://login.microsoftonline.com/consumers/oauth2/v2.0/token";
constexpr wchar_t kXblUrl[] = L"https://user.auth.xboxlive.com/user/authenticate";
constexpr wchar_t kXstsUrl[] = L"https://xsts.auth.xboxlive.com/xsts/authorize";
constexpr wchar_t kMcLoginUrl[] =
    L"https://api.minecraftservices.com/authentication/login_with_xbox";
constexpr wchar_t kMcProfileUrl[] = L"https://api.minecraftservices.com/minecraft/profile";

std::string UrlEncode(const std::string& text) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char ch : text) {
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
            ch == '-' || ch == '_' || ch == '.' || ch == '~') {
            out.push_back(static_cast<char>(ch));
        } else {
            out.push_back('%');
            out.push_back(hex[ch >> 4]);
            out.push_back(hex[ch & 0x0F]);
        }
    }
    return out;
}

// 两个登录端点都通过 net::PostText 走统一传输层（Windows WinHTTP / Linux libcurl）。
bool PostJson(const nlohmann::json& settings, const std::wstring& url, const nlohmann::json& body,
              nlohmann::json& out, std::string* error) {
    std::string text;
    int status = 0;
    std::wstring netError;
    if (!net::PostText(url, settings, "application/json", body.dump(), text, &status, &netError)) {
        if (error) *error = netError.empty() ? "网络请求失败" : WideToUtf8(netError);
        return false;
    }

    if (status < 200 || status >= 300) {
        // 尽量把服务端的错误描述带出来，比只报状态码有用得多
        const nlohmann::json doc = nlohmann::json::parse(text, nullptr, false);
        const std::string detail =
            doc.is_object()
                ? doc.value("error_description", doc.value("errorMessage", doc.value("error", "")))
                : "";
        if (error) {
            *error = "登录失败（HTTP " + std::to_string(status) + "）" +
                     (detail.empty() ? "" : "：" + detail);
        }
        return false;
    }

    out = nlohmann::json::parse(text, nullptr, false);
    if (out.is_discarded()) {
        if (error) *error = "登录响应格式异常";
        return false;
    }
    return true;
}

bool PostForm(const nlohmann::json& settings, const std::wstring& url, const std::string& form,
              nlohmann::json& out, std::string* error) {
    // OAuth 的 token 端点只接受 form-urlencoded
    std::string text;
    int status = 0;
    std::wstring netError;
    if (!net::PostText(url, settings, "application/x-www-form-urlencoded", form, text, &status,
                       &netError)) {
        if (error) *error = netError.empty() ? "网络请求失败" : WideToUtf8(netError);
        return false;
    }

    out = nlohmann::json::parse(text, nullptr, false);
    if (status < 200 || status >= 300) {
        if (error) {
            const std::string d = out.is_object()
                                      ? out.value("error_description", out.value("error", ""))
                                      : "";
            *error = "令牌获取失败（HTTP " + std::to_string(status) + "）" +
                     (d.empty() ? "" : "：" + d);
        }
        return false;
    }
    return out.is_object();
}

// 微软访问令牌 → Xbox Live → XSTS → Minecraft 访问令牌。
// 首次登录和自动续期走同一条链，抽出来避免两份逻辑各改一半。
bool ExchangeMinecraftToken(const nlohmann::json& settings, const std::string& msAccess,
                            const std::function<void(const std::string&)>& onStatus,
                            std::string* mcToken, long long* expiresIn, std::string* error) {
    if (mcToken) mcToken->clear();
    if (expiresIn) *expiresIn = 0;

    if (onStatus) onStatus("正在验证 Xbox Live…");
    nlohmann::json xblDoc;
    nlohmann::json xblBody = {
        {"Properties", {{"AuthMethod", "RPS"}, {"SiteName", "user.auth.xboxlive.com"},
                        {"RpsTicket", "d=" + msAccess}}},
        {"RelyingParty", "http://auth.xboxlive.com"},
        {"TokenType", "JWT"}};
    std::string err;
    if (!PostJson(settings, kXblUrl, xblBody, xblDoc, &err)) {
        if (error) *error = "Xbox Live 验证失败：" + err;
        return false;
    }
    const std::string xblToken = xblDoc.value("Token", std::string());
    std::string uhs;
    if (xblDoc.contains("DisplayClaims") && xblDoc["DisplayClaims"].contains("xui") &&
        xblDoc["DisplayClaims"]["xui"].is_array() && !xblDoc["DisplayClaims"]["xui"].empty()) {
        uhs = xblDoc["DisplayClaims"]["xui"][0].value("uhs", std::string());
    }
    if (xblToken.empty() || uhs.empty()) {
        if (error) *error = "Xbox Live 响应缺少令牌";
        return false;
    }

    if (onStatus) onStatus("正在换取 XSTS 令牌…");
    nlohmann::json xstsDoc;
    nlohmann::json xstsBody = {
        {"Properties", {{"SandboxId", "RETAIL"}, {"UserTokens", nlohmann::json::array({xblToken})}}},
        {"RelyingParty", "rp://api.minecraftservices.com/"},
        {"TokenType", "JWT"}};
    if (!PostJson(settings, kXstsUrl, xstsBody, xstsDoc, &err)) {
        if (error) *error = "XSTS 验证失败：" + err;
        return false;
    }
    const std::string xstsToken = xstsDoc.value("Token", std::string());
    if (xstsToken.empty()) {
        if (error) *error = "XSTS 响应缺少令牌";
        return false;
    }

    if (onStatus) onStatus("正在登录 Minecraft…");
    nlohmann::json mcDoc;
    const std::string identity = "XBL3.0 x=" + uhs + ";" + xstsToken;
    if (!PostJson(settings, kMcLoginUrl, {{"identityToken", identity}}, mcDoc, &err)) {
        if (error) *error = "Minecraft 登录失败：" + err;
        return false;
    }
    const std::string token = mcDoc.value("access_token", std::string());
    if (token.empty()) {
        if (error) *error = "未取到 Minecraft 访问令牌";
        return false;
    }
    if (mcToken) *mcToken = token;
    // 微软给的通常是 86400 秒，缺省按 12 小时保守处理
    if (expiresIn) *expiresIn = mcDoc.value("expires_in", 43200LL);
    return true;
}

}  // namespace

DeviceCode StartMicrosoftDeviceCode(const nlohmann::json& settings, const std::string& email) {
    DeviceCode code;
    // 只去掉首尾空白；邮箱只作为微软官方登录页的 login_hint，不保存到设置或账户文件。
    auto isSpace = [](char ch) { return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n'; };
    size_t begin = 0, end = email.size();
    while (begin < end && isSpace(email[begin])) ++begin;
    while (end > begin && isSpace(email[end - 1])) --end;
    std::string hint = email.substr(begin, end - begin);
    if (!hint.empty()) {
        const size_t at = hint.find('@');
        const size_t dot = hint.rfind('.');
        bool clean = true;
        for (char ch : hint) {
            if (isSpace(ch) || static_cast<unsigned char>(ch) < 0x20) clean = false;
        }
        const bool valid = clean && hint.size() <= 254 && at != std::string::npos && at > 0 &&
                           dot != std::string::npos && dot > at + 1 && dot + 1 < hint.size();
        if (!valid) {
            code.error = "邮箱格式不正确，请检查后重试（也可以留空用其他方式登录）";
            return code;
        }
    }
    std::string form = "client_id=" + std::string(kClientId) + "&scope=" + UrlEncode(kScope);
    if (!hint.empty()) form += "&login_hint=" + UrlEncode(hint);
    nlohmann::json resp;
    std::string error;
    if (!PostForm(settings, kDeviceCodeUrl, form, resp, &error)) {
        code.error = error;
        return code;
    }

    code.deviceCode = resp.value("device_code", std::string());
    code.userCode = resp.value("user_code", std::string());
    code.verifyUrl = resp.value("verification_uri", std::string());
    code.message = resp.value("message", std::string());
    code.expiresIn = resp.value("expires_in", 900);
    code.interval = resp.value("interval", 5);
    code.ok = !code.deviceCode.empty() && !code.userCode.empty() && !code.verifyUrl.empty();
    if (!code.ok) code.error = "设备码响应缺少必要字段";
    return code;
}

std::string MicrosoftAuthorizationUrl(const std::string& redirectUri, const std::string& emailHint,
                                      const std::string& state) {
    std::string url = std::string("https://login.microsoftonline.com/consumers/oauth2/v2.0/authorize?client_id=") +
                      kClientId + "&response_type=code&redirect_uri=" + UrlEncode(redirectUri) +
                      "&scope=" + UrlEncode(kScope) + "&prompt=select_account&state=" + UrlEncode(state);
    // 邮箱只作为 login_hint 交给微软官方页面预填，绝不作为凭据。
    auto isSpace = [](char ch) { return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n'; };
    size_t b = 0, e = emailHint.size();
    while (b < e && isSpace(emailHint[b])) ++b;
    while (e > b && isSpace(emailHint[e - 1])) --e;
    const std::string hint = emailHint.substr(b, e - b);
    if (!hint.empty()) url += "&login_hint=" + UrlEncode(hint);
    return url;
}

Account CompleteMicrosoftAuthorizationCodeLogin(
    const nlohmann::json& settings, const std::string& code, const std::string& redirectUri,
    const std::function<void(const std::string&)>& onStatus, std::string* error) {
    if (code.empty()) {
        if (error) *error = "微软授权回调缺少 code";
        return Account{};
    }
    if (onStatus) onStatus("正在用授权码换取 Microsoft 令牌…");
    const std::string form = "grant_type=authorization_code&client_id=" + std::string(kClientId) +
                             "&code=" + UrlEncode(code) + "&redirect_uri=" + UrlEncode(redirectUri) +
                             "&scope=" + UrlEncode(kScope);
    nlohmann::json tokenDoc;
    std::string tokenError;
    // 该公共客户端的浏览器授权码兑换使用 Live token 端点（设备码流程仍走 consumers v2 token）。
    if (!PostForm(settings, L"https://login.live.com/oauth20_token.srf", form, tokenDoc, &tokenError)) {
        if (error) *error = tokenError.empty() ? "Microsoft 授权码兑换失败" : tokenError;
        return Account{};
    }
    const std::string msAccess = tokenDoc.value("access_token", std::string());
    if (msAccess.empty()) {
        if (error) *error = "未取到 Microsoft 访问令牌";
        return Account{};
    }
    const std::string refreshToken = tokenDoc.value("refresh_token", std::string());
    std::string mcToken;
    long long mcExpiresIn = 0;
    if (!ExchangeMinecraftToken(settings, msAccess, onStatus, &mcToken, &mcExpiresIn, error)) {
        return Account{};
    }
    if (onStatus) onStatus("正在读取玩家档案…");
    std::string profileBody;
    std::wstring profileError;
    if (!net::GetTextWithHeaders(kMcProfileUrl, settings,
                                 {{"Authorization", "Bearer " + mcToken},
                                  {"Accept", "application/json"}},
                                 profileBody, &profileError)) {
        if (error) *error = "读取玩家档案失败：" + WideToUtf8(profileError);
        return Account{};
    }
    nlohmann::json profile = nlohmann::json::parse(profileBody, nullptr, false);
    if (profile.is_discarded() || !profile.is_object()) {
        if (error) *error = "玩家档案格式异常";
        return Account{};
    }
    Account account;
    account.name = profile.value("name", std::string());
    const std::string rawId = profile.value("id", std::string());
    account.uuid = rawId.size() == 32
                       ? rawId.substr(0, 8) + "-" + rawId.substr(8, 4) + "-" + rawId.substr(12, 4) +
                             "-" + rawId.substr(16, 4) + "-" + rawId.substr(20, 12)
                       : rawId;
    account.accessToken = mcToken;
    account.type = "msa";
    account.refreshToken = refreshToken;
    account.expiresAt = NowSeconds() + (mcExpiresIn > 0 ? mcExpiresIn : 43200LL);
    account.userProperties = nlohmann::json::object();
    if (account.name.empty() || account.uuid.empty()) {
        if (error) *error = "该账号没有 Minecraft 正版档案（需先在 minecraft.net 购买）";
        return Account{};
    }
    if (!SaveAccount(account)) {
        if (error) *error = "账号信息保存失败";
        return Account{};
    }
    return account;
}

Account CompleteMicrosoftLogin(const nlohmann::json& settings, const DeviceCode& code,
                               const std::function<void(const std::string&)>& onStatus,
                               std::string* error) {
    if (!code.ok) {
        if (error) *error = code.error.empty() ? "设备码无效" : code.error;
        return Account{};
    }

    // 1) 轮询 token 端点
    const std::string form = "grant_type=urn:ietf:params:oauth:grant-type:device_code&client_id=" +
                             std::string(kClientId) + "&device_code=" + UrlEncode(code.deviceCode);
    nlohmann::json tokenDoc;
    bool got = false;
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(std::max(60, code.expiresIn));
    while (std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::seconds(std::max(1, code.interval)));
        std::string pollError;
        if (PostForm(settings, kTokenUrl, form, tokenDoc, &pollError)) {
            got = true;
            break;
        }
        // authorization_pending 是正常状态，继续等
        if (pollError.find("authorization_pending") == std::string::npos &&
            pollError.find("slow_down") == std::string::npos) {
            if (error) *error = pollError;
            return Account{};
        }
        if (onStatus) onStatus("等待授权中…");
    }
    if (!got) {
        if (error) *error = "授权超时，请重新尝试";
        return Account{};
    }

    const std::string msAccess = tokenDoc.value("access_token", std::string());
    if (msAccess.empty()) {
        if (error) *error = "未取到 Microsoft 访问令牌";
        return Account{};
    }
    // 这两个是下次自动续期的本钱：offline_access 换来的刷新凭据，每次续期都会换新的
    const std::string refreshToken = tokenDoc.value("refresh_token", std::string());

    std::string mcToken;
    long long mcExpiresIn = 0;
    if (!ExchangeMinecraftToken(settings, msAccess, onStatus, &mcToken, &mcExpiresIn, error)) {
        return Account{};
    }

    // 5) 玩家档案（拿到真正的 UUID 与名字）
    if (onStatus) onStatus("正在读取玩家档案…");
    nlohmann::json profile;
    std::string profileErr;
    {
        // GET 请求走现有的 GetText
        std::string body;
        std::wstring getErr;
        if (!net::GetTextWithHeaders(kMcProfileUrl, settings,
                                     {{"Authorization", "Bearer " + mcToken},
                                      {"Accept", "application/json"}},
                                     body, &getErr)) {
            if (error) *error = "读取玩家档案失败：" + WideToUtf8(getErr);
            return Account{};
        }
        profile = nlohmann::json::parse(body, nullptr, false);
        if (profile.is_discarded() || !profile.is_object()) {
            if (error) *error = "玩家档案格式异常";
            return Account{};
        }
    }

    Account account;
    account.name = profile.value("name", std::string());
    const std::string rawId = profile.value("id", std::string());
    // Minecraft 的 id 是无连字符的 32 位十六进制，转成标准 UUID 形式
    if (rawId.size() == 32) {
        account.uuid = rawId.substr(0, 8) + "-" + rawId.substr(8, 4) + "-" + rawId.substr(12, 4) +
                       "-" + rawId.substr(16, 4) + "-" + rawId.substr(20, 12);
    } else {
        account.uuid = rawId;
    }
    account.accessToken = mcToken;
    account.type = "msa";
    account.refreshToken = refreshToken;
    account.expiresAt = NowSeconds() + (mcExpiresIn > 0 ? mcExpiresIn : 43200LL);
    account.userProperties = nlohmann::json::object();

    if (account.name.empty() || account.uuid.empty()) {
        if (error) *error = "该账号没有 Minecraft 正版档案（需先在 minecraft.net 购买）";
        return Account{};
    }
    if (!SaveAccount(account)) {
        if (error) *error = "账号信息保存失败";
        return Account{};
    }
    return account;
}

Account YggdrasilLogin(const nlohmann::json& settings, const std::string& serverUrl,
                       const std::string& username, const std::string& password,
                       std::string* error) {
    if (username.empty() || password.empty()) {
        if (error) *error = "请填写账号和密码";
        return Account{};
    }

    // 规范化服务器地址：允许用户只填域名，自动补协议与路径
    std::string base = serverUrl;
    while (!base.empty() && base.back() == '/') base.pop_back();
    if (base.empty()) base = "https://littleskin.cn/api/yggdrasil";
    if (base.find("://") == std::string::npos) base = "https://" + base;
    if (base.find("/authserver") == std::string::npos) {
        // 大多数站点根路径就是 yggdrasil，authserver 在其下
        if (base.find("/api/yggdrasil") == std::string::npos) base += "/api/yggdrasil";
    }

    // 密码在请求体里是明文：非 HTTPS 且非本机的认证服务器直接拒绝，
    // 不给"密码在链路上裸奔"的机会（到这一步说明用户显式填了 http://）。
    if (base.rfind("http://", 0) == 0) {
        size_t end = base.find('/', 7);
        if (end == std::string::npos) end = base.size();
        const std::string host = base.substr(7, end - 7);
        const bool local = host.rfind("localhost", 0) == 0 || host.rfind("127.", 0) == 0 ||
                           host == "[::1]";
        if (!local) {
            if (error) {
                *error = "该认证服务器使用 HTTP，密码会明文传输，已拒绝登录。"
                         "请改用 https:// 的服务器地址";
            }
            return Account{};
        }
    }

    const nlohmann::json body = {{"agent", {{"name", "Minecraft"}, {"version", 1}}},
                                 {"username", username},
                                 {"password", password},
                                 {"requestUser", false}};
    const std::wstring url = Utf8ToWide(base + "/authserver/authenticate");

    nlohmann::json doc;
    std::string err;
    if (!PostJson(settings, url, body, doc, &err)) {
        if (error) *error = "外置登录失败：" + err;
        return Account{};
    }

    const std::string token = doc.value("accessToken", std::string());
    if (token.empty()) {
        if (error) *error = "服务器未返回 accessToken";
        return Account{};
    }

    Account account;
    account.accessToken = token;
    account.type = "yggdrasil";
    account.server = base;
    account.userProperties = nlohmann::json::object();
    if (doc.contains("selectedProfile") && doc["selectedProfile"].is_object()) {
        const auto& profile = doc["selectedProfile"];
        account.name = profile.value("name", std::string());
        const std::string rawId = profile.value("id", std::string());
        if (rawId.size() == 32) {
            account.uuid = rawId.substr(0, 8) + "-" + rawId.substr(8, 4) + "-" +
                           rawId.substr(12, 4) + "-" + rawId.substr(16, 4) + "-" +
                           rawId.substr(20, 12);
        } else {
            account.uuid = rawId;
        }
    }
    // 有些站点需要再调 refresh 才有 selectedProfile
    if (account.name.empty()) {
        account.name = username;
        account.uuid = crypto::OfflineUuid(username);
    }

    if (!SaveAccount(account)) {
        if (error) *error = "账号信息保存失败";
        return Account{};
    }
    return account;
}

bool RefreshMicrosoftAccount(const nlohmann::json& settings, Account& account,
                             std::string* error) {
    if (account.type != "msa") {
        if (error) *error = "只有微软账户需要续期";
        return false;
    }
    if (account.refreshToken.empty()) {
        if (error) {
            *error = "这个账户没有保存续期凭据（由旧版启动器登录），请重新登录一次 Microsoft 账户";
        }
        return false;
    }

    // 1) 用刷新凭据换新的微软访问令牌
    const std::string form = "grant_type=refresh_token&client_id=" + std::string(kClientId) +
                             "&refresh_token=" + UrlEncode(account.refreshToken) +
                             "&scope=" + UrlEncode(kScope);
    nlohmann::json tokenDoc;
    if (!PostForm(settings, kTokenUrl, form, tokenDoc, error)) {
        if (error && error->find("invalid_grant") != std::string::npos) {
            *error = "续期凭据已失效，请重新登录 Microsoft 账户";
        }
        return false;
    }

    const std::string msAccess = tokenDoc.value("access_token", std::string());
    if (msAccess.empty()) {
        if (error) *error = "续期没有拿到新的访问令牌";
        return false;
    }
    // 微软每次续期都会换发新的刷新凭据，旧的随即作废，必须存新的
    const std::string rotated = tokenDoc.value("refresh_token", std::string());

    // 2) 重新走一遍 Xbox Live → XSTS → Minecraft
    std::string mcToken;
    long long expiresIn = 0;
    if (!ExchangeMinecraftToken(settings, msAccess, nullptr, &mcToken, &expiresIn, error)) {
        return false;
    }

    account.accessToken = mcToken;
    account.expiresAt = NowSeconds() + (expiresIn > 0 ? expiresIn : 43200LL);
    if (!rotated.empty()) account.refreshToken = rotated;
    if (!SaveAccount(account)) {
        if (error) *error = "续期后的账号信息保存失败";
        return false;
    }
    return true;
}

}  // namespace voxel::auth
