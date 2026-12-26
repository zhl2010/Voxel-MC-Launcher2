// Linux 传输层：WebKitGTK ↔ Bridge。
#pragma once

#include "../../../../app/bridge.h"

#include <webkit2/webkit2.h>
#if WEBKIT_CHECK_VERSION(2, 40, 0)
#include <jsc/jsc.h>
#endif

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
#if WEBKIT_CHECK_VERSION(2, 40, 0)
    static void OnScriptMessage(WebKitUserContentManager* manager, JSCValue* value,
                                gpointer userData);
#else
    static void OnScriptMessage(WebKitUserContentManager* manager,
                                WebKitJavascriptResult* result, gpointer userData);
#endif

    WebKitWebView* view_ = nullptr;
    Bridge* bridge_ = nullptr;
    WebKitUserContentManager* ucm_ = nullptr;
    gulong handlerId_ = 0;
};
