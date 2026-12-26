#include "bridge_win.h"

#include "../../../core/util.h"

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "user32.lib")

namespace {

constexpr UINT kPumpMessage = WM_APP + 41;

// 只接受虚拟主机映射出来的页面（生产）或应用自带前端目录下的 file://（运行时
// 过旧时的兜底）。没有这道校验时，页面里任何一次跳转到外部网站，对方就能调用
// 本地命令表（改游戏目录、打开任意路径、启动游戏）。
bool TrustedSource(const std::wstring& source, const std::wstring& fileDir) {
    if (source.empty()) return true;  // 个别运行时取不到来源，放行以免误伤
    // 必须匹配到 host 后的 '/'：前缀不带斜杠的话 voxel.local.evil.com 也能命中
    if (source.rfind(L"https://voxel.local/", 0) == 0) return true;
    if (!fileDir.empty() && source.rfind(L"file:///", 0) == 0) {
        std::wstring prefix = L"file:///" + fileDir;
        for (auto& ch : prefix) {
            if (ch == L'\\') ch = L'/';
        }
        if (prefix.back() != L'/') prefix.push_back(L'/');
        if (source.rfind(prefix, 0) == 0) return true;
    }
    return false;
}

}  // namespace

WebViewTransport::WebViewTransport(ICoreWebView2* web, Bridge* bridge,
                                   const std::wstring& trustedFileDir)
    : web_(web), bridge_(bridge), trustedFileDir_(trustedFileDir) {}

WebViewTransport::~WebViewTransport() { Detach(); }

bool WebViewTransport::Attach() {
    if (!web_ || !bridge_) return false;

    pump_ = CreateWindowExW(0, L"STATIC", L"VoxelBridgePump", 0, 0, 0, 0, 0, HWND_MESSAGE,
                            nullptr, nullptr, nullptr);
    if (pump_) {
        SetWindowLongPtrW(pump_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        originalProc_ = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrW(pump_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&PumpProc)));
    }

    messageHandler_ = Microsoft::WRL::Callback<ICoreWebView2WebMessageReceivedEventHandler>(
        [this](ICoreWebView2* /*sender*/, ICoreWebView2WebMessageReceivedEventArgs* args)
            -> HRESULT {
            LPWSTR source = nullptr;
            const bool trusted = SUCCEEDED(args->get_Source(&source)) &&
                                 TrustedSource(source ? source : L"", trustedFileDir_);
            if (source) CoTaskMemFree(source);
            if (!trusted) return S_OK;

            LPWSTR raw = nullptr;
            if (SUCCEEDED(args->get_WebMessageAsJson(&raw)) && raw) {
                const std::string text = voxel::WideToUtf8(raw);
                CoTaskMemFree(raw);
                nlohmann::json message = nlohmann::json::parse(text, nullptr, false);
                if (!message.is_discarded() && message.is_object()) {
                    bridge_->Dispatch(message);
                }
            }
            return S_OK;
        });

    if (!messageHandler_) return false;
    return SUCCEEDED(web_->add_WebMessageReceived(messageHandler_.Get(), &token_));
}

void WebViewTransport::SendJson(const std::string& json) {
    if (!web_) return;
    const std::wstring text = voxel::Utf8ToWide(json);
    web_->PostWebMessageAsJson(text.c_str());
}

void WebViewTransport::PostToUi(std::function<void()> task) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        tasks_.push_back(std::move(task));
    }
    if (pump_) PostMessageW(pump_, kPumpMessage, 0, 0);
}

void WebViewTransport::DrainUi() {
    std::vector<std::function<void()>> tasks;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        tasks.swap(tasks_);
    }
    for (auto& task : tasks) {
        try {
            task();
        } catch (...) {
        }
    }
}

LRESULT CALLBACK WebViewTransport::PumpProc(HWND hwnd, UINT message, WPARAM wparam,
                                            LPARAM lparam) {
    WebViewTransport* self =
        reinterpret_cast<WebViewTransport*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == kPumpMessage) {
        if (self) self->DrainUi();
        return 0;
    }
    if (self && self->originalProc_) {
        return CallWindowProcW(self->originalProc_, hwnd, message, wparam, lparam);
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

void WebViewTransport::Detach() {
    if (web_ && token_.value != 0) {
        web_->remove_WebMessageReceived(token_);
        token_ = EventRegistrationToken{};
    }
    messageHandler_.Reset();

    if (pump_) {
        SetWindowLongPtrW(pump_, GWLP_USERDATA, 0);
        DestroyWindow(pump_);
        pump_ = nullptr;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    tasks_.clear();
}
