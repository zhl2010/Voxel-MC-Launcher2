#include "webview.h"

#include "assets.h"
#include "../../../core/fs.h"

#include <shlobj.h>
#include <shlwapi.h>
#include <commctrl.h>

#include <chrono>
#include <cwctype>
#include <string>
#include <vector>

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "comctl32.lib")

namespace {

// 开发模式下文件监视线程 → UI 线程的自定义消息
constexpr UINT kDevReloadMessage = WM_APP + 0x51;

// WebView2 的异步回调投递到创建它的线程的消息队列。
// 这里既不能干等（死锁），也不能直接跑 GetMessage（会吞掉主循环的消息），
// 所以用 MsgWaitForMultipleObjects 等事件、顺手把消息泵干净。
bool PumpUntil(HANDLE ev, DWORD timeoutMs) {
    const DWORD start = GetTickCount();
    while (GetTickCount() - start < timeoutMs) {
        DWORD r = MsgWaitForMultipleObjects(1, &ev, FALSE, 50, QS_ALLINPUT);
        if (r == WAIT_OBJECT_0) return true;
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    return false;
}

// https://voxel.local/a/b.css?x=1 → "a/b.css"；空路径视为 index.html
std::wstring AssetNameFromUri(const std::wstring& uri) {
    const size_t scheme = uri.find(L"://");
    const size_t cursor = scheme == std::wstring::npos ? 0 : scheme + 3;
    const size_t slash = uri.find(L'/', cursor);
    if (slash == std::wstring::npos) return L"index.html";

    std::wstring path = uri.substr(slash + 1);
    const size_t cut = path.find_first_of(L"?#");
    if (cut != std::wstring::npos) path.resize(cut);
    if (path.empty()) return L"index.html";
    return path;
}

// 按扩展名给 dev 模式下的磁盘文件挑 MIME。
std::wstring MimeForName(const std::wstring& name) {
    const size_t dot = name.find_last_of(L'.');
    std::wstring ext = dot == std::wstring::npos ? L"" : name.substr(dot + 1);
    for (auto& ch : ext) ch = static_cast<wchar_t>(::towlower(ch));

    if (ext == L"html" || ext == L"htm") return L"text/html; charset=utf-8";
    if (ext == L"css") return L"text/css; charset=utf-8";
    if (ext == L"js" || ext == L"mjs") return L"text/javascript; charset=utf-8";
    if (ext == L"json") return L"application/json; charset=utf-8";
    if (ext == L"svg") return L"image/svg+xml";
    if (ext == L"png") return L"image/png";
    if (ext == L"jpg" || ext == L"jpeg") return L"image/jpeg";
    if (ext == L"ico") return L"image/x-icon";
    if (ext == L"woff2") return L"font/woff2";
    if (ext == L"woff") return L"font/woff";
    if (ext == L"ttf") return L"font/ttf";
    return L"application/octet-stream";
}

}  // namespace

std::wstring WebViewHost::UserDataDir() {
    PWSTR local = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local)) || !local) {
        if (local) CoTaskMemFree(local);
        return L"webview-data";
    }
    std::wstring dir = local;
    CoTaskMemFree(local);
    dir += L"\\Voxel-Launcher2\\WebView2";
    // 逐级创建，已存在时返回失败也无所谓
    std::wstring parent = dir.substr(0, dir.find_last_of(L'\\'));
    CreateDirectoryW(parent.c_str(), nullptr);
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

bool WebViewHost::MoveAside(const std::wstring& dir) {
    if (dir.empty()) return false;
    // 目录不存在就没什么可挪的：这种情况重试也不会变好。
    if (GetFileAttributesW(dir.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    const std::wstring dest = dir + L".corrupt-" + std::to_wstring(GetTickCount64());
    return MoveFileW(dir.c_str(), dest.c_str()) != FALSE;
}

bool WebViewHost::Create(HWND parent,
                         const std::wstring& srcDir,
                         const std::wstring& virtualHost,
                         const std::wstring& startUrl,
                         bool devMode) {
    lastError_ = S_OK;
    stage_.clear();

    const std::wstring userData = UserDataDir();
    if (CreateInternal(parent, srcDir, virtualHost, startUrl, userData, devMode)) return true;

    // 只对"目录相关"的两种失败做自愈重试：
    //   0x800700AA ERROR_BUSY      —— 上一次异常退出把数据目录写坏/占住
    //   0x8000FFFF E_UNEXPECTED    —— 数据目录半初始化，浏览器进程反复起不来
    // 其他错误（比如运行时真的没装）换目录也没用，直接如实上报。
    const HRESULT firstError = lastError_;
    const bool retryable = firstError == HRESULT_FROM_WIN32(ERROR_BUSY) ||
                           firstError == E_UNEXPECTED;
    if (!retryable) return false;
    if (!MoveAside(userData)) return false;

    stage_.assign(L"重建用户数据目录后重试");
    if (CreateInternal(parent, srcDir, virtualHost, startUrl, userData, devMode)) {
        lastError_ = S_OK;
        stage_.clear();
        return true;
    }
    // 重试仍失败：保留第一次的错误码——第二次多半是派生失败，参考价值更低。
    lastError_ = firstError;
    return false;
}

bool WebViewHost::CreateInternal(HWND parent,
                                 const std::wstring& srcDir,
                                 const std::wstring& virtualHost,
                                 const std::wstring& startUrl,
                                 const std::wstring& userData,
                                 bool devMode) {
    parent_ = parent;

    RECT rc{};
    GetClientRect(parent_, &rc);

    // 承载 WebView2 的子窗口：铺满客户区，无边框
    host_ = CreateWindowExW(0, L"STATIC", L"",
                            WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                            0, 0, rc.right, rc.bottom,
                            parent_, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!host_) return false;

    HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    // ---- 1. 创建环境 ----
    HRESULT envHr = E_PENDING;
    auto envHandler = Microsoft::WRL::Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
        [&](HRESULT result, ICoreWebView2Environment* env) -> HRESULT {
            envHr = result;
            if (SUCCEEDED(result) && env) env_ = env;
            SetEvent(ev);
            return S_OK;
        });

    HRESULT start = CreateCoreWebView2EnvironmentWithOptions(
        nullptr, userData.c_str(), nullptr, envHandler.Get());
    if (FAILED(start) || !PumpUntil(ev, 15000) || FAILED(envHr) || !env_) {
        stage_.assign(L"创建 WebView2 环境");
        lastError_ = FAILED(start) ? start
                                   : (envHr != E_PENDING ? envHr
                                                         : HRESULT_FROM_WIN32(ERROR_TIMEOUT));
        CloseHandle(ev);
        DestroyWindow(host_);
        host_ = nullptr;
        return false;
    }

    // ---- 2. 创建控制器 ----
    HRESULT ctrlHr = E_PENDING;
    auto ctrlHandler = Microsoft::WRL::Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
        [&](HRESULT result, ICoreWebView2Controller* ctrl) -> HRESULT {
            ctrlHr = result;
            if (SUCCEEDED(result) && ctrl) controller_ = ctrl;
            SetEvent(ev);
            return S_OK;
        });

    HRESULT started = env_->CreateCoreWebView2Controller(host_, ctrlHandler.Get());
    if (FAILED(started) || !PumpUntil(ev, 15000) || FAILED(ctrlHr) || !controller_) {
        stage_.assign(L"创建 WebView2 控制器");
        lastError_ = FAILED(started) ? started
                                     : (ctrlHr != E_PENDING ? ctrlHr
                                                            : HRESULT_FROM_WIN32(ERROR_TIMEOUT));
        CloseHandle(ev);
        DestroyWindow(host_);
        host_ = nullptr;
        return false;
    }

    controller_->put_IsVisible(TRUE);
    controller_->put_Bounds(rc);
    controller_->get_CoreWebView2(&web_);
    if (!web_) {
        CloseHandle(ev);
        controller_->Close();
        DestroyWindow(host_);
        host_ = nullptr;
        return false;
    }

    // ---- 3. 前端资源：优先用编进 exe 的内嵌副本，从内存应答 ----
    // 这样发布产物是单个 exe，不依赖旁边的 src/ 目录；只有内嵌缺失
    // （或运行时太旧、拿不到 WebResourceRequested）时才退回目录映射。
    // 开发模式：直接从磁盘 src/ 读前端，改完保存即可生效；找不到 src/index.html
    // 时退回内嵌资源，避免 --dev 误开导致白屏。
    const bool devFromDisk =
        devMode &&
        GetFileAttributesW((srcDir + L"\\index.html").c_str()) != INVALID_FILE_ATTRIBUTES;

    std::wstring navigateTo = startUrl;
    bool servedFromHost = false;
    if (devFromDisk) {
        // 开发模式从磁盘应答：src/ 优先，assets/ 兜底。
        // 品牌图标和默认皮肤在 assets/，只映射 src/ 会 404。
        const std::wstring pattern = L"https://" + virtualHost + L"/*";
        web_->AddWebResourceRequestedFilter(pattern.c_str(),
                                            COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
        auto resourceHandler =
            Microsoft::WRL::Callback<ICoreWebView2WebResourceRequestedEventHandler>(
                [this, srcDir](ICoreWebView2* /*sender*/,
                               ICoreWebView2WebResourceRequestedEventArgs* args) -> HRESULT {
                    return ServeDevFile(args, srcDir);
                });
        if (resourceHandler &&
            SUCCEEDED(web_->add_WebResourceRequested(resourceHandler.Get(), &resourceToken_))) {
            servedFromHost = true;
        }
    } else if (HasEmbeddedAssets()) {
        const std::wstring pattern = L"https://" + virtualHost + L"/*";
        web_->AddWebResourceRequestedFilter(pattern.c_str(),
                                            COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
        auto resourceHandler =
            Microsoft::WRL::Callback<ICoreWebView2WebResourceRequestedEventHandler>(
                [this](ICoreWebView2* /*sender*/,
                       ICoreWebView2WebResourceRequestedEventArgs* args) -> HRESULT {
                    return ServeEmbedded(args);
                });
        if (resourceHandler &&
            SUCCEEDED(web_->add_WebResourceRequested(resourceHandler.Get(), &resourceToken_))) {
            servedFromHost = true;
        }
    }

    if (!servedFromHost) {
        // 兜底路径：目录映射 → 再不行退回 file:///
        Microsoft::WRL::ComPtr<ICoreWebView2_3> web3;
        if (SUCCEEDED(web_.As(&web3)) && web3) {
            web3->SetVirtualHostNameToFolderMapping(
                virtualHost.c_str(), srcDir.c_str(),
                COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW);
        } else {
            // 运行时过旧：退回 file:///，至少界面能出来
            std::wstring fb = L"file:///" + srcDir + L"/index.html";
            for (auto& ch : fb) if (ch == L'\\') ch = L'/';
            navigateTo = fb;
        }
    }

    // ---- 4. 打开非客户区支持，让 CSS 的 -webkit-app-region 生效 ----
    // 正式版关掉 devtools：前端没有调试需求，留着它等于给注入者一个免费调试器。
    // 开发模式则放开，方便看控制台和元素。
    Microsoft::WRL::ComPtr<ICoreWebView2Settings> settings;
    if (SUCCEEDED(web_->get_Settings(&settings)) && settings) {
        settings->put_AreDevToolsEnabled(devFromDisk ? TRUE : FALSE);
        Microsoft::WRL::ComPtr<ICoreWebView2Settings9> s9;
        if (SUCCEEDED(settings.As(&s9)) && s9) {
            s9->put_IsNonClientRegionSupportEnabled(TRUE);
        }
    }

    // ---- 4b. 导航与弹窗全部收紧：虚拟主机内的跳转放行，外部链接交给系统浏览器 ----
    // 没有这道闸，页面里一个 <a href> 或 window.open 就能在 WebView2 内加载任意网站，
    // 那个页面随后发不出 IPC（TrustedSource 拦住了），但渲染进程、Cookie、缓存都暴露了。
    const std::wstring trustedPrefix = L"https://" + virtualHost + L"/";
    navHandler_ = Microsoft::WRL::Callback<ICoreWebView2NavigationStartingEventHandler>(
        [trustedPrefix](ICoreWebView2* /*sender*/,
                        ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
            LPWSTR uri = nullptr;
            std::wstring url;
            if (SUCCEEDED(args->get_Uri(&uri)) && uri) {
                url = uri;
                CoTaskMemFree(uri);
            }
            if (url.rfind(trustedPrefix, 0) == 0) return S_OK;
            if (url.rfind(L"https://", 0) == 0 || url.rfind(L"http://", 0) == 0) {
                ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            }
            args->put_Cancel(TRUE);
            return S_OK;
        });
    if (navHandler_) web_->add_NavigationStarting(navHandler_.Get(), &navToken_);

    newWindowHandler_ = Microsoft::WRL::Callback<ICoreWebView2NewWindowRequestedEventHandler>(
        [](ICoreWebView2* /*sender*/, ICoreWebView2NewWindowRequestedEventArgs* args) -> HRESULT {
            LPWSTR uri = nullptr;
            if (SUCCEEDED(args->get_Uri(&uri)) && uri) {
                ShellExecuteW(nullptr, L"open", uri, nullptr, nullptr, SW_SHOWNORMAL);
                CoTaskMemFree(uri);
            }
            args->put_Handled(TRUE);
            return S_OK;
        });
    if (newWindowHandler_) web_->add_NewWindowRequested(newWindowHandler_.Get(), &newWindowToken_);

    // ---- 5. 加载页面 ----
    if (devFromDisk) {
        // 关掉 WebView2 的 HTTP 缓存：否则改完 CSS/JS 自动刷新后拿到的还是旧文件
        web_->CallDevToolsProtocolMethod(L"Network.enable", L"{}", nullptr);
        web_->CallDevToolsProtocolMethod(L"Network.setCacheDisabled",
                                         L"{\"cacheDisabled\":true}", nullptr);
    }
    web_->Navigate(navigateTo.c_str());

    // 开发模式挂上文件监听：src/ 一有保存就 Reload
    if (devFromDisk) StartDevWatcher(srcDir);

    CloseHandle(ev);
    return true;
}

void WebViewHost::Resize() {
    if (!parent_) return;
    RECT rc{};
    GetClientRect(parent_, &rc);
    if (host_) MoveWindow(host_, 0, 0, rc.right, rc.bottom, TRUE);
    if (controller_) controller_->put_Bounds(rc);
}

void WebViewHost::Navigate(const std::wstring& url) {
    if (web_) web_->Navigate(url.c_str());
}

void WebViewHost::Shutdown() {
    StopDevWatcher();
    if (web_ && resourceToken_.value != 0) {
        web_->remove_WebResourceRequested(resourceToken_);
        resourceToken_ = EventRegistrationToken{};
    }
    if (controller_) {
        controller_->Close();
        controller_.Reset();
    }
    web_.Reset();
    env_.Reset();
    if (host_) {
        DestroyWindow(host_);
        host_ = nullptr;
    }
}

LRESULT CALLBACK WebViewHost::HostSubclassProc(HWND hWnd, UINT msg, WPARAM wp, LPARAM lp,
                                               UINT_PTR /*id*/, DWORD_PTR ref) {
    auto* self = reinterpret_cast<WebViewHost*>(ref);
    if (msg == kDevReloadMessage) {
        if (self && self->web_) self->web_->Reload();
        return 0;
    }
    return DefSubclassProc(hWnd, msg, wp, lp);
}

void WebViewHost::StartDevWatcher(const std::wstring& dir) {
    if (devThread_.joinable()) return;

    devStop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    devDir_ = CreateFileW(dir.c_str(), FILE_LIST_DIRECTORY,
                          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                          OPEN_EXISTING,
                          FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
    if (!devStop_ || devDir_ == INVALID_HANDLE_VALUE) {
        if (devStop_) CloseHandle(devStop_);
        devStop_ = nullptr;
        if (devDir_ != INVALID_HANDLE_VALUE) CloseHandle(devDir_);
        devDir_ = INVALID_HANDLE_VALUE;
        return;
    }

    SetWindowSubclass(host_, &WebViewHost::HostSubclassProc, 1,
                      reinterpret_cast<DWORD_PTR>(this));

    const HWND host = host_;
    const HANDLE stop = devStop_;
    const HANDLE watch = devDir_;
    devThread_ = std::thread([host, stop, watch]() {
        std::vector<BYTE> buffer(64 * 1024);
        while (true) {
            OVERLAPPED ov{};
            ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            if (!ov.hEvent) break;
            const BOOL started =
                ReadDirectoryChangesW(watch, buffer.data(), static_cast<DWORD>(buffer.size()),
                                      TRUE,
                                      FILE_NOTIFY_CHANGE_LAST_WRITE |
                                          FILE_NOTIFY_CHANGE_SIZE |
                                          FILE_NOTIFY_CHANGE_FILE_NAME,
                                      nullptr, &ov, nullptr);
            if (!started) {
                CloseHandle(ov.hEvent);
                break;
            }
            HANDLE waits[2] = {stop, ov.hEvent};
            const DWORD w = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
            if (w != WAIT_OBJECT_0 + 1) {  // 收到退出信号或出错
                CancelIoEx(watch, &ov);
                CloseHandle(ov.hEvent);
                break;
            }
            // 防抖：编辑器一次保存往往触发多条事件，等写入落定再刷新
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
            if (IsWindow(host)) PostMessageW(host, kDevReloadMessage, 0, 0);
            CloseHandle(ov.hEvent);
        }
    });
}

void WebViewHost::StopDevWatcher() {
    if (devStop_) SetEvent(devStop_);
    if (devThread_.joinable()) devThread_.join();
    if (devDir_ != INVALID_HANDLE_VALUE) {
        CloseHandle(devDir_);
        devDir_ = INVALID_HANDLE_VALUE;
    }
    if (devStop_) {
        CloseHandle(devStop_);
        devStop_ = nullptr;
    }
    if (host_) RemoveWindowSubclass(host_, &WebViewHost::HostSubclassProc, 1);
}

HRESULT WebViewHost::ServeEmbedded(ICoreWebView2WebResourceRequestedEventArgs* args) {
    if (!args || !env_) return E_FAIL;

    Microsoft::WRL::ComPtr<ICoreWebView2WebResourceRequest> request;
    if (FAILED(args->get_Request(&request)) || !request) return E_FAIL;

    LPWSTR uri = nullptr;
    if (FAILED(request->get_Uri(&uri)) || !uri) return E_FAIL;
    const std::wstring name = AssetNameFromUri(uri);
    CoTaskMemFree(uri);

    std::vector<unsigned char> data;
    std::wstring mime;
    const bool found = EmbeddedAsset(name, data, mime);

    IStream* stream = nullptr;
    int status = 200;
    std::wstring reason = L"OK";
    std::wstring headers;
    if (found) {
        if (!data.empty()) {
            stream = SHCreateMemStream(data.data(), static_cast<UINT>(data.size()));
        }
        headers = L"Content-Type: " + mime + L"\r\nCache-Control: no-store\r\n";
    } else {
        static const char kNotFound[] = "404 not found";
        stream = SHCreateMemStream(reinterpret_cast<const BYTE*>(kNotFound),
                                   static_cast<UINT>(sizeof(kNotFound) - 1));
        status = 404;
        reason = L"Not Found";
        headers = L"Content-Type: text/plain; charset=utf-8\r\n";
    }
    if (!stream) return E_FAIL;

    Microsoft::WRL::ComPtr<ICoreWebView2WebResourceResponse> response;
    const HRESULT hr = env_->CreateWebResourceResponse(stream, status, reason.c_str(),
                                                       headers.c_str(), &response);
    stream->Release();
    if (FAILED(hr) || !response) return hr;
    return args->put_Response(response.Get());
}

HRESULT WebViewHost::ServeDevFile(ICoreWebView2WebResourceRequestedEventArgs* args,
                                  const std::wstring& srcDir) {
    if (!args || !env_) return E_FAIL;

    Microsoft::WRL::ComPtr<ICoreWebView2WebResourceRequest> request;
    if (FAILED(args->get_Request(&request)) || !request) return E_FAIL;

    LPWSTR uri = nullptr;
    if (FAILED(request->get_Uri(&uri)) || !uri) return E_FAIL;
    // 只取文件名，避免 ../ 跳出目录
    const std::wstring name = voxel::fs::BaseName(AssetNameFromUri(uri));
    CoTaskMemFree(uri);

    std::wstring path = voxel::fs::Join(srcDir, name);
    if (!voxel::fs::Exists(path)) {
        path = voxel::fs::Join(voxel::fs::Join(voxel::fs::ParentDir(srcDir), L"assets"), name);
    }

    std::vector<unsigned char> data;
    int status = 200;
    std::wstring reason = L"OK";
    std::wstring headers;
    if (voxel::fs::Exists(path)) {
        const std::string bytes = voxel::fs::ReadText(path);
        data.assign(bytes.begin(), bytes.end());
        headers = L"Content-Type: " + MimeForName(name) + L"\r\nCache-Control: no-store\r\n";
    } else {
        static const char kNotFound[] = "404 not found";
        data.assign(kNotFound, kNotFound + sizeof(kNotFound) - 1);
        status = 404;
        reason = L"Not Found";
        headers = L"Content-Type: text/plain; charset=utf-8\r\n";
    }

    IStream* stream = SHCreateMemStream(data.data(), static_cast<UINT>(data.size()));
    if (!stream) return E_FAIL;

    Microsoft::WRL::ComPtr<ICoreWebView2WebResourceResponse> response;
    const HRESULT hr = env_->CreateWebResourceResponse(stream, status, reason.c_str(),
                                                       headers.c_str(), &response);
    stream->Release();
    if (FAILED(hr) || !response) return hr;
    return args->put_Response(response.Get());
}
