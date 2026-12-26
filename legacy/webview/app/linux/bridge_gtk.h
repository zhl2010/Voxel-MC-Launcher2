// Linux 传输层：WebKitGTK ↔ Bridge。
#pragma once

#include "../../../../app/bridge.h"

#include <webkit2/webkit2.h>
#include <jsc/jsc.h>

#include <functional>
#include <string>

class GtkTransport : public Transport {
  public:
    GtkTransport(WebKitWebView* view, Bridge* bridge);
    ~GtkTransport() override;

    bool Attach();
    void Detach();

    void SendJson(const std::string& json) override;
    void PostToUi(std::function<void()> task) override;

  private:
    // 注意：WebKitGTK 2.40+ 的 script-message-received 信号第二个参数仍然是
    // WebKitJavascriptResult*（GIR 里类型名为 JavascriptResult），不是裸 JSCValue*。
    // 曾按版本号误用 JSCValue*，运行时触发 JSC_IS_VALUE 断言、页面拿不到任何命令回复。
    static void OnScriptMessage(WebKitUserContentManager* manager,
                                WebKitJavascriptResult* result, gpointer userData);

    WebKitWebView* view_ = nullptr;
    Bridge* bridge_ = nullptr;
    WebKitUserContentManager* ucm_ = nullptr;
    gulong handlerId_ = 0;
};
