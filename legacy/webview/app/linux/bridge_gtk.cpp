#include "bridge_gtk.h"

#include <glib.h>
#include <jsc/jsc.h>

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
    if (!webkit_user_content_manager_register_script_message_handler(ucm_, "voxel")) {
        return false;
    }
    handlerId_ = g_signal_connect(ucm_, "script-message-received::voxel",
                                  G_CALLBACK(OnScriptMessage), this);
    return true;
}

#if WEBKIT_CHECK_VERSION(2, 40, 0)
void GtkTransport::OnScriptMessage(WebKitUserContentManager* manager, JSCValue* value,
                                   gpointer userData) {
    (void)manager;
    auto* self = static_cast<GtkTransport*>(userData);
    if (!self || !self->bridge_ || !value) return;
    gchar* text = jsc_value_to_string(value);
    if (text) {
        nlohmann::json message = nlohmann::json::parse(text, nullptr, false);
        if (!message.is_discarded() && message.is_object()) self->bridge_->Dispatch(message);
        g_free(text);
    }
}
#else
void GtkTransport::OnScriptMessage(WebKitUserContentManager* manager,
                                   WebKitJavascriptResult* result, gpointer userData) {
    (void)manager;
    auto* self = static_cast<GtkTransport*>(userData);
    if (!self || !self->bridge_ || !result) return;
    JSCValue* value = webkit_javascript_result_get_js_value(result);
    if (!value) return;
    gchar* text = jsc_value_to_string(value);
    if (text) {
        nlohmann::json message = nlohmann::json::parse(text, nullptr, false);
        if (!message.is_discarded() && message.is_object()) self->bridge_->Dispatch(message);
        g_free(text);
    }
}
#endif

void GtkTransport::SendJson(const std::string& json) {
    if (!view_) return;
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
