#include "http.h"

#include "mirror.h"

#include "../core/fs.h"
#include "../core/util.h"

#include <atomic>
#include <condition_variable>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <cctype>
#include <cstdlib>
#include <mutex>
#endif

#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#pragma comment(lib, "winhttp.lib")
#else
#include <curl/curl.h>
#endif

namespace voxel::net {
namespace {

constexpr int ATTEMPTS_PER_CANDIDATE = 2;

// 分段下载：小于这个体积的文件没必要切（握手/探测开销占比太高）
constexpr uint64_t kParallelMinBytes = 1ull * 1024 * 1024;
// 单段最多重试次数；每次从已写入位置续传
constexpr int kSegmentAttempts = 3;

#ifdef _WIN32

// ---------------------------------------------------------------- Windows / WinHTTP

constexpr int CONNECT_TIMEOUT_MS = 8000;
constexpr int SEND_TIMEOUT_MS = 15000;
constexpr int RECEIVE_TIMEOUT_MS = 30000;

// 代理串只接受主机:端口，scheme 由 WinHTTP 自己决定（https 代理不支持，按 http 处理）
std::wstring NormalizeProxy(const std::string& proxyUrl) {
    std::wstring raw = Utf8ToWide(proxyUrl);
    while (!raw.empty() && iswspace(raw.front())) raw.erase(raw.begin());
    while (!raw.empty() && iswspace(raw.back())) raw.pop_back();
    if (raw.empty()) return std::wstring();

    const size_t schemeEnd = raw.find(L"://");
    if (schemeEnd != std::wstring::npos) raw = raw.substr(schemeEnd + 3);
    while (!raw.empty() && raw.back() == L'/') raw.pop_back();
    return raw;
}

// 连接复用：按 (proxy, host, port) 缓存 WinHTTP 会话与连接句柄。
// 句柄在进程生命周期内不释放（数量极少：资源站、maven、meta 各一个），
// 由进程退出统一回收。
std::mutex g_handleMutex;
std::map<std::wstring, HINTERNET> g_sessions;

constexpr size_t kPoolSize = 16;

struct ConnectPool {
    std::vector<HINTERNET> handles;
    std::vector<bool> busy;
    size_t next = 0;
};

std::map<std::wstring, ConnectPool> g_pools;

HINTERNET GetSession(const std::wstring& proxyText) {
    std::lock_guard<std::mutex> lock(g_handleMutex);
    const std::wstring key = proxyText;
    auto it = g_sessions.find(key);
    if (it != g_sessions.end()) return it->second;

    HINTERNET session = WinHttpOpen(
        L"VoxelLauncher/1.2 (Windows)",
        proxyText.empty() ? WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY : WINHTTP_ACCESS_TYPE_NAMED_PROXY,
        proxyText.empty() ? WINHTTP_NO_PROXY_NAME : proxyText.c_str(),
        WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {
        // 自动代理在某些精简系统上不可用，退回到直连
        session = WinHttpOpen(L"VoxelLauncher/1.2 (Windows)", WINHTTP_ACCESS_TYPE_NO_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (!session) return nullptr;

    WinHttpSetTimeouts(session, CONNECT_TIMEOUT_MS, CONNECT_TIMEOUT_MS, SEND_TIMEOUT_MS,
                       RECEIVE_TIMEOUT_MS);
    DWORD maxPerServer = 32;
    WinHttpSetOption(session, WINHTTP_OPTION_MAX_CONNS_PER_SERVER, &maxPerServer,
                     sizeof(maxPerServer));
    WinHttpSetOption(session, WINHTTP_OPTION_MAX_CONNS_PER_1_0_SERVER, &maxPerServer,
                     sizeof(maxPerServer));

    g_sessions[key] = session;
    return session;
}

void ReleaseConnection(HINTERNET connect) {
    if (!connect) return;
    std::lock_guard<std::mutex> lock(g_handleMutex);
    for (auto& entry : g_pools) {
        auto& pool = entry.second;
        for (size_t i = 0; i < pool.handles.size(); ++i) {
            if (pool.handles[i] == connect) {
                pool.busy[i] = false;
                return;
            }
        }
    }
}

HINTERNET GetConnection(HINTERNET session, const std::wstring& proxyText,
                        const UrlParts& parts) {
    std::lock_guard<std::mutex> lock(g_handleMutex);
    const std::wstring key =
        proxyText + L"|" + parts.host + L"|" + std::to_wstring(parts.port);
    ConnectPool& pool = g_pools[key];

    for (size_t i = 0; i < pool.handles.size(); ++i) {
        const size_t idx = (pool.next + i) % pool.handles.size();
        if (!pool.busy[idx]) {
            pool.busy[idx] = true;
            pool.next = (idx + 1) % pool.handles.size();
            return pool.handles[idx];
        }
    }

    if (pool.handles.size() < kPoolSize) {
        HINTERNET connect = WinHttpConnect(session, parts.host.c_str(),
                                           static_cast<INTERNET_PORT>(parts.port), 0);
        if (!connect) return nullptr;
        pool.handles.push_back(connect);
        pool.busy.push_back(true);
        pool.next = 0;
        return connect;
    }

    HINTERNET connect = pool.handles[pool.next];
    pool.next = (pool.next + 1) % pool.handles.size();
    return connect;
}

// RAII：无论请求成功、失败还是抛异常，都把连接还回池里。
class ConnectionLease {
public:
    ConnectionLease(HINTERNET session, const std::wstring& proxyText, const UrlParts& parts)
        : handle_(GetConnection(session, proxyText, parts)) {}
    ~ConnectionLease() { ReleaseConnection(handle_); }

    ConnectionLease(const ConnectionLease&) = delete;
    ConnectionLease& operator=(const ConnectionLease&) = delete;

    HINTERNET get() const { return handle_; }
    explicit operator bool() const { return handle_ != nullptr; }

private:
    HINTERNET handle_;
};

uint64_t TotalFromContentRange(const std::wstring& value) {
    const size_t slash = value.rfind(L'/');
    if (slash == std::wstring::npos || slash + 1 >= value.size()) return 0;
    const std::wstring digits = value.substr(slash + 1);
    if (digits == L"*") return 0;
    return static_cast<uint64_t>(_wcstoui64(digits.c_str(), nullptr, 10));
}

// 一次完整请求。body 写到 outText（内存）或 outStream（文件）。
bool RequestOnce(const std::wstring& url, const std::string& proxy, std::string* outText,
                 std::ostream* outStream, const std::function<void(uint64_t)>* onChunk,
                 const std::atomic<bool>* cancel, std::wstring* error,
                 int64_t rangeStart = -1, int64_t rangeEnd = -1,
                 uint64_t* totalOut = nullptr,
                 const std::vector<std::string>* extraHeaders = nullptr) {
    UrlParts parts;
    if (!ParseUrl(url, parts)) {
        if (error) *error = L"URL 无效：" + url;
        return false;
    }

    const std::wstring proxyText = NormalizeProxy(proxy);
    HINTERNET session = GetSession(proxyText);
    if (!session) {
        if (error) *error = L"WinHTTP 会话创建失败";
        return false;
    }

    ConnectionLease lease(session, proxyText, parts);
    HINTERNET connect = lease.get();
    if (!connect) {
        if (error) *error = L"无法连接 " + parts.host;
        return false;
    }

    HINTERNET request = WinHttpOpenRequest(
        connect, L"GET", parts.path.c_str(), nullptr, WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES, parts.secure ? WINHTTP_FLAG_SECURE : 0);
    if (!request) {
        if (error) *error = L"请求创建失败";
        return false;
    }

    // 跟随重定向（BMCLAPI 的下载节点会 302 到签名地址），但禁止 https → http 降级。
    DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    if (!WinHttpSetOption(request, WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy,
                          sizeof(redirectPolicy))) {
        if (error) *error = L"无法设置重定向策略";
        WinHttpCloseHandle(request);
        return false;
    }

    DWORD decompress = WINHTTP_DECOMPRESSION_FLAG_ALL;
    WinHttpSetOption(request, WINHTTP_OPTION_DECOMPRESSION, &decompress, sizeof(decompress));

    std::wstring headers;
    if (rangeStart >= 0) {
        headers = L"Range: bytes=" + std::to_wstring(rangeStart) + L"-";
        if (rangeEnd >= 0) headers += std::to_wstring(rangeEnd);
        headers += L"\r\n";
    }
    if (extraHeaders) {
        for (const auto& line : *extraHeaders) headers += Utf8ToWide(line) + L"\r\n";
    }

    bool ok = WinHttpSendRequest(request,
                                 headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
                                 headers.empty() ? 0 : static_cast<DWORD>(-1),
                                 WINHTTP_NO_REQUEST_DATA, 0, 0, 0) != 0 &&
              WinHttpReceiveResponse(request, nullptr) != 0;

    DWORD status = 0;
    DWORD statusSize = sizeof(status);
    if (ok) {
        ok = WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                 WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize,
                                 WINHTTP_NO_HEADER_INDEX) != 0;
    }

    if (!ok) {
        const DWORD lastError = GetLastError();
        if (error) {
            *error = lastError == ERROR_WINHTTP_TIMEOUT
                         ? L"网络超时"
                         : L"HTTP 请求失败（错误码 " + std::to_wstring(lastError) + L"）";
        }
    } else if (status < 200 || status >= 300) {
        if (error) *error = L"HTTP " + std::to_wstring(status);
        ok = false;
    } else if (rangeStart >= 0 && status != 206) {
        if (error) *error = L"服务器不支持分段下载";
        ok = false;
    } else if (status == 204) {
        ok = true;
    } else {
        if (totalOut) {
            wchar_t range[128]{};
            DWORD rangeSize = sizeof(range);
            if (WinHttpQueryHeaders(request, WINHTTP_QUERY_CUSTOM, L"Content-Range", range,
                                    &rangeSize, WINHTTP_NO_HEADER_INDEX)) {
                *totalOut = TotalFromContentRange(range);
            }
        }

        if (outText && outText->empty()) {
            wchar_t lengthText[32]{};
            DWORD lengthSize = sizeof(lengthText);
            if (WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_LENGTH,
                                    WINHTTP_HEADER_NAME_BY_INDEX, lengthText, &lengthSize,
                                    WINHTTP_NO_HEADER_INDEX)) {
                const uint64_t declared = _wcstoui64(lengthText, nullptr, 10);
                if (declared > 0 && declared < (64ull * 1024 * 1024)) {
                    outText->reserve(static_cast<size_t>(declared));
                }
            }
        }

        std::string buffer(64 * 1024, '\0');
        for (;;) {
            if (cancel && cancel->load()) {
                if (error) *error = L"已取消";
                ok = false;
                break;
            }
            DWORD available = 0;
            if (!WinHttpQueryDataAvailable(request, &available)) {
                if (error) *error = L"读取响应失败";
                ok = false;
                break;
            }
            if (available == 0) break;

            DWORD read = 0;
            DWORD want = available < buffer.size() ? available : static_cast<DWORD>(buffer.size());
            if (!WinHttpReadData(request, buffer.data(), want, &read)) {
                if (error) *error = L"读取响应失败";
                ok = false;
                break;
            }
            if (read == 0) break;

            if (outStream) {
                outStream->write(buffer.data(), static_cast<std::streamsize>(read));
                if (!*outStream) {
                    if (error) *error = L"写入本地文件失败";
                    ok = false;
                    break;
                }
            }
            if (outText) outText->append(buffer.data(), read);
            if (onChunk && *onChunk) (*onChunk)(read);
        }
    }

    WinHttpCloseHandle(request);
    return ok;
}

// 单次 POST：返回 true 表示拿到了 HTTP 响应（不判断状态码）。
bool PostOnce(const std::wstring& url, const std::string& proxy, const std::string& contentType,
              const std::string& body, std::string& out, int* status, std::wstring* error,
              const std::vector<std::string>* extraHeaders = nullptr) {
    UrlParts parts;
    if (!ParseUrl(url, parts)) {
        if (error) *error = L"URL 无效：" + url;
        return false;
    }

    const std::wstring proxyText = NormalizeProxy(proxy);
    HINTERNET session = WinHttpOpen(
        L"VoxelLauncher/1.2 (Windows)",
        proxyText.empty() ? WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY : WINHTTP_ACCESS_TYPE_NAMED_PROXY,
        proxyText.empty() ? WINHTTP_NO_PROXY_NAME : proxyText.c_str(),
        WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {
        session = WinHttpOpen(L"VoxelLauncher/1.2 (Windows)", WINHTTP_ACCESS_TYPE_NO_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (!session) {
        if (error) *error = L"无法创建网络会话";
        return false;
    }
    WinHttpSetTimeouts(session, 10000, 10000, 20000, 30000);

    HINTERNET connect = WinHttpConnect(session, parts.host.c_str(),
                                       static_cast<INTERNET_PORT>(parts.port), 0);
    if (!connect) {
        WinHttpCloseHandle(session);
        if (error) *error = L"无法连接 " + parts.host;
        return false;
    }

    HINTERNET request = WinHttpOpenRequest(
        connect, L"POST", parts.path.c_str(), nullptr, WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES, parts.secure ? WINHTTP_FLAG_SECURE : 0);
    if (!request) {
        WinHttpCloseHandle(connect);
        WinHttpCloseHandle(session);
        if (error) *error = L"请求创建失败";
        return false;
    }

    DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    WinHttpSetOption(request, WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy,
                     sizeof(redirectPolicy));

    std::wstring headers =
        L"Content-Type: " + Utf8ToWide(contentType) + L"\r\nAccept: application/json\r\n";
    if (extraHeaders) {
        for (const auto& line : *extraHeaders) headers += Utf8ToWide(line) + L"\r\n";
    }
    bool ok = WinHttpSendRequest(request, headers.c_str(), static_cast<DWORD>(-1),
                                 const_cast<char*>(body.data()), static_cast<DWORD>(body.size()),
                                 static_cast<DWORD>(body.size()), 0) != 0 &&
              WinHttpReceiveResponse(request, nullptr) != 0;

    DWORD code = 0;
    DWORD size = sizeof(code);
    if (ok) {
        WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &code, &size, WINHTTP_NO_HEADER_INDEX);
        for (;;) {
            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(request, &avail) || avail == 0) break;
            std::string chunk(avail, '\0');
            DWORD read = 0;
            if (!WinHttpReadData(request, chunk.data(), avail, &read) || read == 0) break;
            chunk.resize(read);
            out += chunk;
        }
    }

    WinHttpCloseHandle(request);
    WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);

    if (!ok) {
        if (error) *error = L"网络请求失败";
        return false;
    }
    if (status) *status = static_cast<int>(code);
    return true;
}

#else  // ---------------------------------------------------------------- POSIX / libcurl

struct WriteContext {
    std::string* text = nullptr;
    std::ostream* stream = nullptr;
    const std::function<void(uint64_t)>* onChunk = nullptr;
    const std::atomic<bool>* cancel = nullptr;
    bool rangeActive = false;
    long status = 0;  // 由响应头回调写入；重定向时以最后一次为准
    uint64_t total = 0;
    uint64_t declared = 0;
    bool reserved = false;
    bool abortedRange = false;
    bool httpError = false;
    bool captureErrors = false;  // POST 需要读取 4xx 响应体里的错误描述
};

std::string NormalizeProxy(const std::string& proxyUrl) {
    std::string raw = proxyUrl;
    while (!raw.empty() && std::isspace(static_cast<unsigned char>(raw.front()))) raw.erase(raw.begin());
    while (!raw.empty() && std::isspace(static_cast<unsigned char>(raw.back()))) raw.pop_back();
    if (raw.empty()) return std::string();
    const size_t schemeEnd = raw.find("://");
    if (schemeEnd != std::string::npos) raw = raw.substr(schemeEnd + 3);
    while (!raw.empty() && raw.back() == '/') raw.pop_back();
    return raw;
}

CURL* ThreadHandle() {
    static std::once_flag init;
    std::call_once(init, []() { curl_global_init(CURL_GLOBAL_DEFAULT); });
    struct Holder {
        CURL* handle = curl_easy_init();
        ~Holder() {
            if (handle) curl_easy_cleanup(handle);
        }
    };
    thread_local Holder holder;
    if (holder.handle) curl_easy_reset(holder.handle);
    return holder.handle;
}

size_t OnHeader(char* buffer, size_t size, size_t nitems, void* userdata) {
    auto* ctx = static_cast<WriteContext*>(userdata);
    const size_t bytes = size * nitems;
    std::string line(buffer, bytes);

    auto lower = [](std::string text) {
        for (auto& ch : text) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        return text;
    };

    if (line.rfind("HTTP/", 0) == 0) {
        // HTTP/1.1 206 Partial Content
        const size_t firstSpace = line.find(' ');
        if (firstSpace != std::string::npos) {
            ctx->status = std::strtol(line.c_str() + firstSpace + 1, nullptr, 10);
        }
    } else {
        const std::string key = lower(line);
        if (key.rfind("content-range:", 0) == 0) {
            const size_t slash = line.rfind('/');
            if (slash != std::string::npos) {
                const std::string digits = line.substr(slash + 1);
                if (!digits.empty() && digits.front() != '*') {
                    ctx->total = std::strtoull(digits.c_str(), nullptr, 10);
                }
            }
        } else if (key.rfind("content-length:", 0) == 0) {
            const size_t colon = line.find(':');
            if (colon != std::string::npos) {
                ctx->declared = std::strtoull(line.c_str() + colon + 1, nullptr, 10);
            }
        }
    }
    return bytes;
}

size_t OnWrite(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* ctx = static_cast<WriteContext*>(userdata);
    const size_t bytes = size * nmemb;
    if (ctx->cancel && ctx->cancel->load()) return 0;

    if (!ctx->captureErrors && ctx->status != 0 &&
        (ctx->status < 200 || ctx->status >= 300)) {
        // 非 2xx：GET 的响应体只是错误描述，丢弃，但不要中断请求
        ctx->httpError = true;
        return bytes;
    }
    if (ctx->rangeActive && ctx->status != 206) {
        // 服务器忽略了 Range，回了整份 200：不能把它写进某个分段
        ctx->abortedRange = true;
        return 0;
    }

    if (ctx->text && !ctx->reserved) {
        ctx->reserved = true;
        if (ctx->declared > 0 && ctx->declared < (64ull * 1024 * 1024)) {
            ctx->text->reserve(static_cast<size_t>(ctx->declared));
        }
    }

    if (ctx->stream) {
        ctx->stream->write(ptr, static_cast<std::streamsize>(bytes));
        if (!*ctx->stream) return 0;
    }
    if (ctx->text) ctx->text->append(ptr, bytes);
    if (ctx->onChunk && *ctx->onChunk) (*ctx->onChunk)(bytes);
    return bytes;
}

int OnProgress(void* userdata, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    const auto* cancel = static_cast<const std::atomic<bool>*>(userdata);
    return cancel && cancel->load() ? 1 : 0;
}

bool RequestOnce(const std::wstring& url, const std::string& proxy, std::string* outText,
                 std::ostream* outStream, const std::function<void(uint64_t)>* onChunk,
                 const std::atomic<bool>* cancel, std::wstring* error,
                 int64_t rangeStart = -1, int64_t rangeEnd = -1,
                 uint64_t* totalOut = nullptr,
                 const std::vector<std::string>* extraHeaders = nullptr) {
    UrlParts parts;
    if (!ParseUrl(url, parts)) {
        if (error) *error = L"URL 无效：" + url;
        return false;
    }

    CURL* handle = ThreadHandle();
    if (!handle) {
        if (error) *error = L"libcurl 初始化失败";
        return false;
    }

    // extraHeaders is only passed from GetTextWithHeaders; callers with default args behave as before.
    std::vector<std::string> ignoredHeaders;
    (void)ignoredHeaders;
    WriteContext ctx;
    ctx.text = outText;
    ctx.stream = outStream;
    ctx.onChunk = onChunk;
    ctx.cancel = cancel;
    ctx.rangeActive = rangeStart >= 0;

    const std::string urlText = WideToUtf8(url);
    const std::string proxyText = NormalizeProxy(proxy);
    const std::string range =
        rangeStart >= 0
            ? std::to_string(rangeStart) + "-" + (rangeEnd >= 0 ? std::to_string(rangeEnd) : "")
            : std::string();

    curl_easy_setopt(handle, CURLOPT_URL, urlText.c_str());
    curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(handle, CURLOPT_MAXREDIRS, 10L);
    curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT_MS, 8000L);
    curl_easy_setopt(handle, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(handle, CURLOPT_LOW_SPEED_TIME, 30L);
    curl_easy_setopt(handle, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(handle, CURLOPT_USERAGENT, "VoxelLauncher/1.2 (Linux)");
    // 禁止 https → http 降级；http 源仍允许升级到 https
    const long redirectProtocols = parts.secure ? CURLPROTO_HTTPS : (CURLPROTO_HTTP | CURLPROTO_HTTPS);
    curl_easy_setopt(handle, CURLOPT_REDIR_PROTOCOLS, redirectProtocols);
    curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, OnWrite);
    curl_easy_setopt(handle, CURLOPT_WRITEDATA, &ctx);
    curl_easy_setopt(handle, CURLOPT_HEADERFUNCTION, OnHeader);
    curl_easy_setopt(handle, CURLOPT_HEADERDATA, &ctx);
    curl_easy_setopt(handle, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(handle, CURLOPT_XFERINFOFUNCTION, OnProgress);
    curl_easy_setopt(handle, CURLOPT_XFERINFODATA, cancel);
    if (!range.empty()) curl_easy_setopt(handle, CURLOPT_RANGE, range.c_str());
    if (!proxyText.empty()) curl_easy_setopt(handle, CURLOPT_PROXY, proxyText.c_str());
    curl_slist* extraList = nullptr;
    if (extraHeaders) {
        for (const auto& line : *extraHeaders) extraList = curl_slist_append(extraList, line.c_str());
        curl_easy_setopt(handle, CURLOPT_HTTPHEADER, extraList);
    }

    const CURLcode result = curl_easy_perform(handle);
    if (extraList) curl_slist_free_all(extraList);
    long status = 0;
    curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &status);

    if (cancel && cancel->load()) {
        if (error) *error = L"已取消";
        return false;
    }
    if (ctx.abortedRange) {
        if (error) *error = L"服务器不支持分段下载";
        return false;
    }
    if (result != CURLE_OK) {
        if (error) {
            if (result == CURLE_OPERATION_TIMEDOUT) {
                *error = L"网络超时";
            } else {
                *error = L"HTTP 请求失败：" + Utf8ToWide(curl_easy_strerror(result));
            }
        }
        return false;
    }
    if (status < 200 || status >= 300) {
        if (error) *error = L"HTTP " + std::to_wstring(status);
        return false;
    }
    if (ctx.rangeActive && status != 206) {
        if (error) *error = L"服务器不支持分段下载";
        return false;
    }
    if (totalOut) *totalOut = ctx.total != 0 ? ctx.total : ctx.declared;
    return true;
}

bool PostOnce(const std::wstring& url, const std::string& proxy, const std::string& contentType,
              const std::string& body, std::string& out, int* status, std::wstring* error,
              const std::vector<std::string>* extraHeaders = nullptr) {
    UrlParts parts;
    if (!ParseUrl(url, parts)) {
        if (error) *error = L"URL 无效：" + url;
        return false;
    }

    CURL* handle = ThreadHandle();
    if (!handle) {
        if (error) *error = L"libcurl 初始化失败";
        return false;
    }

    WriteContext ctx;
    ctx.text = &out;
    ctx.captureErrors = true;

    const std::string urlText = WideToUtf8(url);
    const std::string proxyText = NormalizeProxy(proxy);

    curl_slist* headers = nullptr;
    headers = curl_slist_append(headers, ("Content-Type: " + contentType).c_str());
    headers = curl_slist_append(headers, "Accept: application/json");
    if (extraHeaders) {
        for (const auto& line : *extraHeaders) headers = curl_slist_append(headers, line.c_str());
    }

    curl_easy_setopt(handle, CURLOPT_URL, urlText.c_str());
    curl_easy_setopt(handle, CURLOPT_POST, 1L);
    curl_easy_setopt(handle, CURLOPT_POSTFIELDS, body.data());
    curl_easy_setopt(handle, CURLOPT_POSTFIELDSIZE, static_cast<long>(body.size()));
    curl_easy_setopt(handle, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(handle, CURLOPT_MAXREDIRS, 10L);
    curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT_MS, 10000L);
    curl_easy_setopt(handle, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(handle, CURLOPT_LOW_SPEED_TIME, 30L);
    curl_easy_setopt(handle, CURLOPT_USERAGENT, "VoxelLauncher/1.2 (Linux)");
    curl_easy_setopt(handle, CURLOPT_REDIR_PROTOCOLS, CURLPROTO_HTTPS);
    curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, OnWrite);
    curl_easy_setopt(handle, CURLOPT_WRITEDATA, &ctx);
    curl_easy_setopt(handle, CURLOPT_HEADERFUNCTION, OnHeader);
    curl_easy_setopt(handle, CURLOPT_HEADERDATA, &ctx);
    if (!proxyText.empty()) curl_easy_setopt(handle, CURLOPT_PROXY, proxyText.c_str());

    const CURLcode result = curl_easy_perform(handle);
    long code = 0;
    curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &code);
    curl_slist_free_all(headers);

    if (result != CURLE_OK) {
        if (error) {
            *error = result == CURLE_OPERATION_TIMEDOUT
                         ? L"网络超时"
                         : L"HTTP 请求失败：" + Utf8ToWide(curl_easy_strerror(result));
        }
        return false;
    }
    if (status) *status = static_cast<int>(code);
    return true;
}

#endif

// ---------------------------------------------------------------- 公共逻辑

// 把各段拼成完整文件。1MB 缓冲区顺序搬运，避免 rdbuf 的 8KB 小拷贝。
bool MergeSegments(const std::vector<std::wstring>& segPaths, const std::wstring& part) {
    std::ofstream out(fs::ToPath(part), std::ios::binary | std::ios::trunc);
    if (!out) return false;

    std::vector<char> buffer(1 << 20);
    for (const auto& segPath : segPaths) {
        std::ifstream in(fs::ToPath(segPath), std::ios::binary);
        if (!in) return false;
        for (;;) {
            in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
            const std::streamsize got = in.gcount();
            if (got <= 0) break;
            out.write(buffer.data(), got);
            if (!out) return false;
        }
    }
    return static_cast<bool>(out);
}

}  // namespace

bool PostText(const std::wstring& url, const nlohmann::json& settings,
              const std::string& contentType, const std::string& body, std::string& out,
              int* status, std::wstring* error) {
    const std::string proxy = settings.value("proxyUrl", std::string());
    return PostOnce(url, proxy, contentType, body, out, status, error);
}

bool GetText(const std::wstring& url, const nlohmann::json& settings, std::string& out,
             std::wstring* error) {
    const std::string proxy = settings.value("proxyUrl", std::string());
    const std::vector<std::wstring> candidates = Candidates(url, settings);
    std::wstring lastError;

    UrlParts origin;
    const std::wstring originHost = ParseUrl(url, origin) ? Lower(origin.host) : std::wstring();

    for (const auto& candidate : candidates) {
        const bool isMirror = candidate != url;
        // 镜像只试一次：它一旦不健康，每次重试都要等满超时，代价远高于收益
        const int attempts = isMirror ? 1 : ATTEMPTS_PER_CANDIDATE;
        for (int attempt = 0; attempt < attempts; ++attempt) {
            std::string body;
            const bool ok =
                RequestOnce(candidate, proxy, &body, nullptr, nullptr, nullptr, &lastError);
            detail::NoteSourceResult(originHost, isMirror, ok);
            if (ok) {
                out = std::move(body);
                return true;
            }
        }
    }
    if (error) *error = lastError;
    return false;
}

bool PostTextWithHeaders(const std::wstring& url, const nlohmann::json& settings,
                         const std::vector<std::pair<std::string, std::string>>& headers,
                         const std::string& contentType, const std::string& body, std::string& out,
                         int* status, std::wstring* error) {
    const std::string proxy = settings.value("proxyUrl", std::string());
    std::vector<std::string> lines;
    lines.reserve(headers.size());
    for (const auto& h : headers) lines.push_back(h.first + ": " + h.second);
    return PostOnce(url, proxy, contentType, body, out, status, error, &lines);
}

bool GetTextWithHeaders(const std::wstring& url, const nlohmann::json& settings,
                        const std::vector<std::pair<std::string, std::string>>& headers,
                        std::string& out, std::wstring* error) {
    const std::string proxy = settings.value("proxyUrl", std::string());
    std::vector<std::string> lines;
    lines.reserve(headers.size());
    for (const auto& h : headers) lines.push_back(h.first + ": " + h.second);
    out.clear();
    std::wstring lastError;
    if (RequestOnce(url, proxy, &out, nullptr, nullptr, nullptr, &lastError, -1, -1, nullptr,
                    &lines)) {
        return true;
    }
    if (error) *error = lastError;
    return false;
}

// ---------------------------------------------------------------- 并发下载协调
namespace {

// 进度哨兵：onChunk 收到这两个值表示「开始/结束等待同一目标文件」，不是新增字节数。
constexpr uint64_t kChunkWaiting = UINT64_MAX;
constexpr uint64_t kChunkWaitDone = UINT64_MAX - 1;

std::atomic<uint64_t> g_partSerial{0};

// 每次下载独占一个临时文件，绝不与其他线程/任务共用，避免互相覆盖或误删。
std::wstring UniquePartPath(const std::wstring& dest) {
    const uint64_t serial = g_partSerial.fetch_add(1) + 1;
    const size_t threadHash = std::hash<std::thread::id>{}(std::this_thread::get_id());
    return dest + L".part-" + std::to_wstring(serial) + L"-" + std::to_wstring(threadHash);
}

// 把下完的临时文件换成正式文件：被杀毒软件等短暂占用时最多重试 3 次；
// 失败时把系统原因和错误码一并返回，便于用户和日志定位。
bool CommitDownloadedFile(const std::wstring& from, const std::wstring& dest,
                          std::wstring* error) {
    constexpr int kRetries = 3;
    std::wstring reason;
    unsigned long code = 0;
    for (int attempt = 0; attempt <= kRetries; ++attempt) {
        if (attempt > 0) std::this_thread::sleep_for(std::chrono::milliseconds(80 * attempt));
#ifdef _WIN32
        if (MoveFileExW(from.c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            if (error) error->clear();
            return true;
        }
        code = static_cast<unsigned long>(GetLastError());
        switch (code) {
            case ERROR_ACCESS_DENIED: reason = L"没有权限或目标被占用"; break;
            case ERROR_SHARING_VIOLATION: reason = L"文件正被其他程序占用"; break;
            case ERROR_DISK_FULL: reason = L"磁盘空间不足"; break;
            case ERROR_PATH_NOT_FOUND:
            case ERROR_FILE_NOT_FOUND: reason = L"目标文件夹不存在"; break;
            case ERROR_ALREADY_EXISTS: reason = L"同名文件已存在且无法覆盖"; break;
            default: reason = L"系统保存失败"; break;
        }
#else
        std::error_code ec;
        std::filesystem::rename(fs::ToPath(from), fs::ToPath(dest), ec);
        if (!ec) {
            if (error) error->clear();
            return true;
        }
        code = static_cast<unsigned long>(ec.value());
        reason = L"系统保存失败";
#endif
    }
    if (error) {
        *error = L"无法保存文件 " + dest + L"（" + reason + L"，错误码 " +
                 std::to_wstring(code) + L"）";
    }
    return false;
}

struct DownloadGate {
    std::mutex mutex;
    std::condition_variable cv;
    bool done = false;
    bool started = false;
    bool success = false;
    std::chrono::steady_clock::time_point completedAt{};
    std::wstring error;
};

std::mutex g_downloadGatesMutex;
std::map<std::wstring, std::shared_ptr<DownloadGate>> g_downloadGates;

// 同一目标路径的单飞协调：第一个任务真正下载；同时来的其他任务等待并复用成功结果。
// 负责人失败/取消时，等待者中的第一个接手重新下载（每个等待者只重试一次）。
bool CoordinateDownload(
    const std::wstring& dest, std::wstring* error,
    const std::function<void(uint64_t)>& onChunk, bool reportWaiting,
    const std::atomic<bool>* cancel,
    const std::function<bool(const std::wstring&, std::wstring*)>& operation) {
    const std::wstring key = Lower(dest);
    bool retriedAfterFailure = false;
    bool announcedWaiting = false;
    auto announceDone = [&]() {
        if (announcedWaiting && reportWaiting && onChunk) onChunk(kChunkWaitDone);
        announcedWaiting = false;
    };
    for (;;) {
        if (cancel && cancel->load()) {
            announceDone();
            if (error) *error = L"已取消";
            return false;
        }
        std::shared_ptr<DownloadGate> gate;
        {
            std::lock_guard<std::mutex> lock(g_downloadGatesMutex);
            // 清掉已经完成超过 2 秒的旧记录；2 秒内刚完成的成功结果仍可被晚到一点的任务复用，
            // 避免「负责人刚下完并删记录，另一个几乎同时启动的任务又重复下载」。
            const auto now = std::chrono::steady_clock::now();
            for (auto it = g_downloadGates.begin(); it != g_downloadGates.end();) {
                const auto& g = it->second;
                if (g->done && g->success && now - g->completedAt > std::chrono::seconds(2)) it = g_downloadGates.erase(it);
                else ++it;
            }
            auto it = g_downloadGates.find(key);
            if (it == g_downloadGates.end()) {
                gate = std::make_shared<DownloadGate>();
                g_downloadGates[key] = gate;
            } else {
                gate = it->second;
            }
        }
        // 先判断这个 gate 是不是已完成（可能是刚刚失败的旧负责人）
        {
            std::unique_lock<std::mutex> lock(gate->mutex);
            if (gate->done) {
                if (gate->success) {
                    announceDone();
                    if (error) error->clear();
                    return true;
                }
                if (!retriedAfterFailure) {
                    retriedAfterFailure = true;
                    continue;
                }
                announceDone();
                if (error) *error = gate->error;
                return false;
            }
        }
        // 判断自己是否是这个 gate 的负责人：重新加全局锁确认身份，用 gate.done 标记角色不可靠，
        // 因此创建者直接持有 owner 标志。
        bool owner = false;
        {
            std::lock_guard<std::mutex> lock(g_downloadGatesMutex);
            auto it = g_downloadGates.find(key);
            owner = (it != g_downloadGates.end() && it->second == gate && !gate->started);
            if (owner) gate->started = true;
        }
        if (!owner) {
            std::unique_lock<std::mutex> lock(gate->mutex);
            if (!gate->done) {
                if (reportWaiting && onChunk && !announcedWaiting) {
                    onChunk(kChunkWaiting);
                    announcedWaiting = true;
                }
                // 等待同一文件的负责人完成时也响应本任务的取消：以前 cv.wait 无超时，
                // 取消一个排队任务要等负责人整个下载结束（甚至网络卡住时一直不返回）。
                while (!gate->done) {
                    if (gate->cv.wait_for(lock, std::chrono::milliseconds(50),
                                          [&]() { return gate->done; })) {
                        break;
                    }
                    if (cancel && cancel->load()) {
                        lock.unlock();
                        announceDone();
                        if (error) *error = L"已取消";
                        return false;
                    }
                }
            }
            continue;
        }
        // 负责人：释放全部锁后执行真正的下载
        announceDone();
        std::wstring localError;
        bool ok = false;
        try {
            ok = operation(dest, &localError);
        } catch (const std::exception&) {
            localError = L"下载过程出现未知错误";
        } catch (...) {
            localError = L"下载过程出现未知错误";
        }
        if (!ok && cancel && cancel->load()) localError = L"已取消";
        // 成功记录留在表中 2 秒供并发晚到者复用；失败/取消立即移除，让等待者接手重下。
        // 统一加锁顺序：先全局表锁，再单个 gate 锁；清理逻辑在全局锁下读完成状态，避免数据竞争。
        {
            std::lock_guard<std::mutex> globalLock(g_downloadGatesMutex);
            {
                std::lock_guard<std::mutex> gateLock(gate->mutex);
                gate->done = true;
                gate->success = ok;
                gate->error = localError;
                gate->completedAt = std::chrono::steady_clock::now();
            }
            if (!ok) {
                auto it = g_downloadGates.find(key);
                if (it != g_downloadGates.end() && it->second == gate) g_downloadGates.erase(it);
            }
        }
        gate->cv.notify_all();
        if (error) *error = localError;
        return ok;
    }
}

}  // namespace

bool GetFileOnce(const std::wstring& url, const std::wstring& dest, const std::string& proxy,
                 std::wstring* error, const std::function<void(uint64_t)>& onChunk,
                 const std::atomic<bool>* cancel) {
    fs::EnsureDir(fs::ParentDir(dest));
    const std::wstring part = UniquePartPath(dest);
    std::ofstream out(fs::ToPath(part), std::ios::binary | std::ios::trunc);
    if (!out) {
        if (error) *error = L"无法写入 " + part;
        return false;
    }
    bool ok = RequestOnce(url, proxy, nullptr, &out, &onChunk, cancel, error);
    out.close();
    if (!ok) {
        fs::DeleteTree(part);
        return false;
    }
    // 下载完整后才替换目标，半个文件不会被下次启动当成"已存在"而跳过
    if (!CommitDownloadedFile(part, dest, error)) {
        fs::DeleteTree(part);
        return false;
    }
    return true;
}

static bool GetFileDirect(const std::wstring& url, const std::wstring& dest, const nlohmann::json& settings,
                          std::wstring* error, const std::function<void(uint64_t)>& onChunk,
                          const std::atomic<bool>* cancel) {
    const std::string proxy = settings.value("proxyUrl", std::string());
    const std::vector<std::wstring> candidates = Candidates(url, settings);
    std::wstring lastError;

    UrlParts origin;
    const std::wstring originHost = ParseUrl(url, origin) ? Lower(origin.host) : std::wstring();

    for (const auto& candidate : candidates) {
        const bool isMirror = candidate != url;
        const int attempts = isMirror ? 1 : ATTEMPTS_PER_CANDIDATE;
        for (int attempt = 0; attempt < attempts; ++attempt) {
            if (cancel && cancel->load()) {
                if (error) *error = L"已取消";
                return false;
            }
            const bool ok =
                GetFileOnce(candidate, dest, proxy, &lastError, onChunk, cancel);
            detail::NoteSourceResult(originHost, isMirror, ok);
            if (ok) return true;
            if (cancel && cancel->load()) {
                if (error) *error = L"已取消";
                return false;
            }
        }
    }
    if (error) *error = lastError.empty() ? L"下载失败：" + url : lastError;
    return false;
}

static bool GetFileParallelDirect(const std::wstring& url, const std::wstring& dest,
                                  const nlohmann::json& settings, std::wstring* error,
                                  const std::function<void(uint64_t)>& onChunk,
                                  const std::atomic<bool>* cancel) {
    const std::string proxy = settings.value("proxyUrl", std::string());

    // 先用 1 字节的 Range 请求探出总长度；服务器不支持 Range 或文件太小就退回单连接。
    std::wstring target;
    uint64_t total = 0;
    for (const auto& candidate : Candidates(url, settings)) {
        std::wstring probeError;
        uint64_t size = 0;
        if (RequestOnce(candidate, proxy, nullptr, nullptr, nullptr, nullptr, &probeError, 0, 0,
                        &size) &&
            size >= kParallelMinBytes) {
            target = candidate;
            total = size;
            break;
        }
    }

    if (target.empty() || total < kParallelMinBytes) {
        return GetFileDirect(url, dest, settings, error, onChunk, cancel);
    }

    fs::EnsureDir(fs::ParentDir(dest));
    const std::wstring part = UniquePartPath(dest);

    // 按「每段目标 2MB」动态算段数；2~3MB 的模组包切成 8 段纯属亏本买卖。
    int segmentCount = 1;
    if (total >= kParallelMinBytes) {
        const uint64_t targetSegmentBytes = 2ull * 1024 * 1024;
        const uint64_t wanted = (total + targetSegmentBytes - 1) / targetSegmentBytes;
        segmentCount = static_cast<int>(wanted < 2 ? 2 : (wanted > 8 ? 8 : wanted));
    }
    const uint64_t chunk = (total + segmentCount - 1) / segmentCount;

    std::vector<std::wstring> segPaths;
    for (int index = 0; index < segmentCount; ++index) {
        segPaths.push_back(part + L".seg" + std::to_wstring(index));
        fs::DeleteTree(segPaths.back());
    }

    std::atomic<bool> failed{false};
    std::mutex errorMutex;
    std::wstring firstError;
    std::vector<std::thread> workers;
    for (int index = 0; index < segmentCount; ++index) {
        workers.emplace_back([&, index]() {
            const uint64_t from = static_cast<uint64_t>(index) * chunk;
            if (from >= total) return;
            uint64_t to = from + chunk - 1;
            if (to >= total) to = total - 1;
            const std::wstring& segPath = segPaths[index];
            uint64_t offset = from;
            std::wstring segError;
            // 断了就从已写入的位置续传，不重下整段
            for (int attempt = 0; attempt < kSegmentAttempts && offset <= to; ++attempt) {
                if ((cancel && cancel->load()) || failed.load()) return;
                std::ofstream out(fs::ToPath(segPath),
                                  std::ios::binary |
                                      (attempt == 0 ? std::ios::trunc : std::ios::app));
                if (!out) {
                    segError = L"无法写入临时文件";
                    break;
                }
                const bool ok = RequestOnce(target, proxy, nullptr, &out, &onChunk, cancel,
                                            &segError, static_cast<int64_t>(offset),
                                            static_cast<int64_t>(to), nullptr);
                out.close();
                if (ok) return;
                if (cancel && cancel->load()) return;
                offset = from + fs::FileSize(segPath);
            }
            if (offset > to) return;
            {
                std::lock_guard<std::mutex> lock(errorMutex);
                if (firstError.empty()) {
                    firstError = segError.empty() ? L"分段下载中断" : segError;
                }
            }
            failed = true;
        });
    }
    for (auto& worker : workers) worker.join();

    bool ok = !failed.load();
    if (ok) ok = MergeSegments(segPaths, part);
    for (const auto& segPath : segPaths) fs::DeleteTree(segPath);

    if (!ok) {
        fs::DeleteTree(part);
        if (error) {
            if (cancel && cancel->load()) {
                *error = L"已取消";
            } else {
                *error = firstError.empty() ? L"下载失败" : firstError;
            }
        }
        return false;
    }
    if (!CommitDownloadedFile(part, dest, error)) {
        fs::DeleteTree(part);
        return false;
    }
    return true;
}

bool GetFile(const std::wstring& url, const std::wstring& dest, const nlohmann::json& settings,
             std::wstring* error, const std::function<void(uint64_t)>& onChunk,
             const std::atomic<bool>* cancel, bool reportWaiting) {
    return CoordinateDownload(dest, error, onChunk, reportWaiting, cancel,
        [&](const std::wstring& target, std::wstring* localError) {
            return GetFileDirect(url, target, settings, localError, onChunk, cancel);
        });
}

bool GetFileParallel(const std::wstring& url, const std::wstring& dest,
                     const nlohmann::json& settings, std::wstring* error,
                     const std::function<void(uint64_t)>& onChunk,
                     const std::atomic<bool>* cancel, bool reportWaiting) {
    return CoordinateDownload(dest, error, onChunk, reportWaiting, cancel,
        [&](const std::wstring& target, std::wstring* localError) {
            return GetFileParallelDirect(url, target, settings, localError, onChunk, cancel);
        });
}

}  // namespace voxel::net
