#include "bridge_gtk.h"

#include <glib.h>
#include <jsc/jsc.h>

#include <cstdio>
#include <utility>

namespace {

gboolean RunTask(gpointer data) {
    auto* task = static_cast<std::function<void()>*>(data);
    try {
        (*task)();
    } catch (...) {
    }
    delete task;
    return G_SOURCE_REMOVE;
}

}  // namespace

GtkTransport::GtkTransport(WebKitWebView* view, Bridge* bridge)
    : view_(view), bridge_(bridge) {
    if (view_) ucm_ = webkit_web_view_get_user_content_manager(view_);
}

GtkTransport::~GtkTransport() { Detach(); }

bool GtkTransport::Attach() {
    if (!view_ || !ucm_ || !bridge_) return false;
    // 文档建议先连接信号再注册处理器，避免注册与首条消息之间的竞态
    handlerId_ = g_signal_connect(ucm_, "script-message-received::voxel",
                                  G_CALLBACK(OnScriptMessage), this);
    if (!webkit_user_content_manager_register_script_message_handler(ucm_, "voxel")) {
        g_signal_handler_disconnect(ucm_, handlerId_);
        handlerId_ = 0;
        return false;
    }
    return true;
}

void GtkTransport::OnScriptMessage(WebKitUserContentManager* manager,
                                   WebKitJavascriptResult* result, gpointer userData) {
    (void)manager;
    auto* self = static_cast<GtkTransport*>(userData);
    if (!self || !self->bridge_ || !result) return;
    JSCValue* value = webkit_javascript_result_get_js_value(result);
    if (!value) return;
    // page 调用 postMessage({ id, cmd, args }) 传来的是 JS 对象：to_string 只会得到
    // "[object Object]"，必须用 jsc_value_to_json 序列化；字符串消息才直接取文本。
    gchar* text = jsc_value_is_string(value) ? jsc_value_to_string(value)
                                             : jsc_value_to_json(value, 0);
    if (text) {
        if (g_getenv("VOXEL_GTK_TRACE")) {
            std::fprintf(stderr, "[voxel-gtk] page->host %.*s\n", 180, text);
            std::fflush(stderr);
        }
        nlohmann::json message = nlohmann::json::parse(text, nullptr, false);
        if (!message.is_discarded() && message.is_object()) self->bridge_->Dispatch(message);
        g_free(text);
    }
}

void GtkTransport::SendJson(const std::string& json) {
    if (!view_) return;
    if (g_getenv("VOXEL_GTK_TRACE")) {
        std::fprintf(stderr, "[voxel-gtk] host->page %.*s\n", 120, json.c_str());
        std::fflush(stderr);
    }
    const std::string script = "window.__voxelReceive(" + json + ");";
#if WEBKIT_CHECK_VERSION(2, 40, 0)
    webkit_web_view_evaluate_javascript(view_, script.c_str(), -1, nullptr, nullptr, nullptr,
                                        nullptr, nullptr);
#else
    webkit_web_view_run_javascript(view_, script.c_str(), nullptr, nullptr, nullptr);
#endif
}

void GtkTransport::PostToUi(std::function<void()> task) {
    g_idle_add(RunTask, new std::function<void()>(std::move(task)));
}

void GtkTransport::Detach() {
    if (!ucm_) return;
    if (handlerId_) {
        g_signal_handler_disconnect(ucm_, handlerId_);
        handlerId_ = 0;
    }
    webkit_user_content_manager_unregister_script_message_handler(ucm_, "voxel");
    ucm_ = nullptr;
    view_ = nullptr;
}
