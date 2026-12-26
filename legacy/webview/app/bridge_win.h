// Windows 传输层：WebView2 ↔ Bridge。
#pragma once

#include "../../../app/bridge.h"

#include <windows.h>
#include <WebView2.h>
#include <wrl.h>

#include <functional>
#include <mutex>
#include <string>
#include <vector>

class WebViewTransport : public Transport {
  public:
    WebViewTransport(ICoreWebView2* web, Bridge* bridge, const std::wstring& trustedFileDir);
    ~WebViewTransport() override;

    bool Attach();
    void Detach();

    void SendJson(const std::string& json) override;
    void PostToUi(std::function<void()> task) override;

  private:
    static LRESULT CALLBACK PumpProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
    void DrainUi();

    ICoreWebView2* web_ = nullptr;
    Bridge* bridge_ = nullptr;
    std::wstring trustedFileDir_;

    HWND pump_ = nullptr;
    WNDPROC originalProc_ = nullptr;
    std::mutex mutex_;
    std::vector<std::function<void()>> tasks_;

    Microsoft::WRL::ComPtr<ICoreWebView2WebMessageReceivedEventHandler> messageHandler_;
    EventRegistrationToken token_{};
};
