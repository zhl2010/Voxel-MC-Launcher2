#include "webview_webkit.h"

#include "../assets.h"

#include "../../../../core/fs.h"
#include "../../../../core/util.h"

#include <gdk/gdk.h>
#include <gtk/gtk.h>

#include <cstring>
#include <string>
#include <vector>

namespace {

// 文档开始前注入：先排队消息，等 voxel-api.js 装载后再交给它。
const char* kBootstrapScript =
    "(function(){"
    "var queue=[];"
    "window.__voxelReceive=function(text){"
    "  if(window.__voxelDispatch){window.__voxelDispatch(text);}else{queue.push(text);}"
    "};"
    "window.__voxelFlush=function(fn){"
    "  window.__voxelDispatch=fn;"
    "  while(queue.length){fn(queue.shift());}"
    "};"
    "})();";

struct SchemeContext {
    std::string devDir;     // 开发模式：src/
    std::string assetsDir;  // 开发模式：assets/
};

void FreeSchemeContext(gpointer data) { delete static_cast<SchemeContext*>(data); }

std::string MimeOf(const std::string& name) {
    const size_t dot = name.rfind('.');
    const std::string ext = dot == std::string::npos ? std::string() : name.substr(dot + 1);
    if (ext == "html" || ext == "htm") return "text/html; charset=utf-8";
    if (ext == "css") return "text/css; charset=utf-8";
    if (ext == "js") return "application/javascript; charset=utf-8";
    if (ext == "png") return "image/png";
    if (ext == "svg") return "image/svg+xml";
    if (ext == "ico") return "image/x-icon";
    return "application/octet-stream";
}

bool SafeRelative(const std::string& name) {
    if (name.empty()) return false;
    if (name.find("..") != std::string::npos) return false;
    if (name.front() == '/') return false;
    return true;
}

bool ReadFileBytes(const std::string& path, std::string& out) {
    const std::wstring wide = voxel::Utf8ToWide(path);
    if (!voxel::fs::Exists(wide) || voxel::fs::IsDirectory(wide)) return false;
    out = voxel::fs::ReadText(wide);
    return true;
}

void OpenExternal(const std::string& uri) {
    if (uri.rfind("http://", 0) != 0 && uri.rfind("https://", 0) != 0 &&
        uri.rfind("mailto:", 0) != 0) {
        return;
    }
    g_app_info_launch_default_for_uri(uri.c_str(), nullptr, nullptr);
}

}  // namespace

bool WebKitHost::Create(GtkWindow* parent, const std::wstring& srcDir, bool devMode,
                        const std::string& startUrl) {
    devMode_ = devMode;

    auto* scheme = new SchemeContext();
    if (devMode) {
        scheme->devDir = voxel::WideToUtf8(srcDir);
        const std::wstring assets = voxel::fs::Join(voxel::fs::ParentDir(srcDir), L"assets");
        scheme->assetsDir = voxel::WideToUtf8(assets);
        StartDevWatcher(srcDir);
    }

    WebKitWebContext* context = webkit_web_context_get_default();
    webkit_web_context_register_uri_scheme(context, "voxel", &WebKitHost::OnUriScheme, scheme,
                                           FreeSchemeContext);

    WebKitSecurityManager* security = webkit_web_context_get_security_manager(context);
    webkit_security_manager_register_uri_scheme_as_secure(security, "voxel");
    webkit_security_manager_register_uri_scheme_as_cors_enabled(security, "voxel");

    ucm_ = webkit_user_content_manager_new();
    WebKitUserScript* bootstrap = webkit_user_script_new(
        kBootstrapScript, WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES,
        WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START, nullptr, nullptr);
    webkit_user_content_manager_add_script(ucm_, bootstrap);
    webkit_user_script_unref(bootstrap);

    view_ = WEBKIT_WEB_VIEW(webkit_web_view_new_with_user_content_manager(ucm_));
    if (!view_) return false;

    WebKitSettings* settings = webkit_settings_new();
    webkit_settings_set_enable_developer_extras(settings, devMode ? TRUE : FALSE);
    webkit_web_view_set_settings(view_, settings);
    g_object_unref(settings);

    g_signal_connect(view_, "decide-policy", G_CALLBACK(OnDecidePolicy), this);
    g_signal_connect(view_, "create", G_CALLBACK(OnCreate), this);

    gtk_container_add(GTK_CONTAINER(parent), GTK_WIDGET(view_));
    gtk_widget_show_all(GTK_WIDGET(parent));

    webkit_web_view_load_uri(view_, startUrl.c_str());
    return true;
}

void WebKitHost::OnUriScheme(WebKitURISchemeRequest* request, gpointer userData) {
    auto* context = static_cast<SchemeContext*>(userData);
    const gchar* rawPath = webkit_uri_scheme_request_get_path(request);
    std::string name = rawPath && *rawPath ? rawPath : "/";
    while (!name.empty() && name.front() == '/') name.erase(name.begin());
    if (name.empty()) name = "index.html";

    if (!SafeRelative(name)) {
        GError* error = g_error_new(G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, "非法资源路径");
        webkit_uri_scheme_request_finish_error(request, error);
        g_error_free(error);
        return;
    }

    std::string bytes;
    std::string mime;
    bool found = false;

    if (context->devDir.empty() || context->devDir == "-") {
        // 发布模式：只用内嵌资源
    } else {
        if (ReadFileBytes(context->devDir + "/" + name, bytes)) {
            mime = MimeOf(name);
            found = true;
        } else if (ReadFileBytes(context->assetsDir + "/" + name, bytes)) {
            mime = MimeOf(name);
            found = true;
        }
    }

    if (!found) {
        std::vector<unsigned char> data;
        std::wstring wideMime;
        if (EmbeddedAsset(voxel::Utf8ToWide(name), data, wideMime)) {
            bytes.assign(reinterpret_cast<const char*>(data.data()), data.size());
            mime = voxel::WideToUtf8(wideMime);
            found = true;
        }
    }

    if (!found) {
        GError* error = g_error_new(G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "资源不存在：%s",
                                    name.c_str());
        webkit_uri_scheme_request_finish_error(request, error);
        g_error_free(error);
        return;
    }

    // 兼容旧 GLib（g_memdup2 需要 2.68）：手动复制一份交给 GInputStream 释放
    void* copy = g_malloc(bytes.empty() ? 1 : bytes.size());
    if (!bytes.empty()) std::memcpy(copy, bytes.data(), bytes.size());
    GInputStream* stream = g_memory_input_stream_new_from_data(
        copy, static_cast<gssize>(bytes.size()), g_free);
    webkit_uri_scheme_request_finish(request, stream, static_cast<gint64>(bytes.size()),
                                     mime.c_str());
    g_object_unref(stream);
}

gboolean WebKitHost::OnDecidePolicy(WebKitWebView* view, WebKitPolicyDecision* decision,
                                    WebKitPolicyDecisionType type, gpointer userData) {
    (void)view;
    (void)userData;
    if (type == WEBKIT_POLICY_DECISION_TYPE_NAVIGATION_ACTION ||
        type == WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION) {
        WebKitNavigationAction* action = nullptr;
        if (type == WEBKIT_POLICY_DECISION_TYPE_NAVIGATION_ACTION) {
            action = webkit_navigation_policy_decision_get_navigation_action(
                WEBKIT_NAVIGATION_POLICY_DECISION(decision));
        } else {
            action = webkit_navigation_policy_decision_get_navigation_action(
                WEBKIT_NAVIGATION_POLICY_DECISION(decision));
        }
        WebKitURIRequest* request = action ? webkit_navigation_action_get_request(action) : nullptr;
        const gchar* uri = request ? webkit_uri_request_get_uri(request) : nullptr;
        const std::string target = uri ? uri : "";

        if (type == WEBKIT_POLICY_DECISION_TYPE_NAVIGATION_ACTION &&
            target.rfind("voxel://app/", 0) == 0) {
            return FALSE;  // 允许应用自身页面
        }
        OpenExternal(target);
        webkit_policy_decision_ignore(decision);
        return TRUE;
    }
    return FALSE;
}

WebKitWebView* WebKitHost::OnCreate(WebKitWebView* view, WebKitNavigationAction* action,
                                    gpointer userData) {
    (void)view;
    (void)userData;
    if (action) {
        WebKitURIRequest* request = webkit_navigation_action_get_request(action);
        const gchar* uri = request ? webkit_uri_request_get_uri(request) : nullptr;
        if (uri) OpenExternal(uri);
    }
    return nullptr;  // 不创建新窗口
}

void WebKitHost::StartDevWatcher(const std::wstring& dir) {
    GFile* file = g_file_new_for_path(voxel::WideToUtf8(dir).c_str());
    devMonitor_ = g_file_monitor_directory(file, G_FILE_MONITOR_NONE, nullptr, nullptr);
    g_object_unref(file);
    if (devMonitor_) {
        g_signal_connect(devMonitor_, "changed", G_CALLBACK(OnDevFileChanged), this);
    }
}

void WebKitHost::StopDevWatcher() {
    if (reloadSource_) {
        g_source_remove(reloadSource_);
        reloadSource_ = 0;
    }
    if (devMonitor_) {
        g_file_monitor_cancel(devMonitor_);
        g_object_unref(devMonitor_);
        devMonitor_ = nullptr;
    }
}

void WebKitHost::OnDevFileChanged(GFileMonitor* monitor, GFile* file, GFile* other,
                                  GFileMonitorEvent event, gpointer userData) {
    (void)monitor;
    (void)file;
    (void)other;
    (void)event;
    auto* self = static_cast<WebKitHost*>(userData);
    if (!self || self->reloadSource_) return;
    // 250ms 防抖：编辑器保存常触发多次事件
    self->reloadSource_ = g_timeout_add(250, &WebKitHost::ReloadNow, self);
}

gboolean WebKitHost::ReloadNow(gpointer userData) {
    auto* self = static_cast<WebKitHost*>(userData);
    self->reloadSource_ = 0;
    if (self->view_) webkit_web_view_reload(self->view_);
    return G_SOURCE_REMOVE;
}

void WebKitHost::Shutdown() {
    // 控件生命周期由 GtkWindow 持有；这里只停掉监听，避免野指针继续回调。
    StopDevWatcher();
    view_ = nullptr;
    ucm_ = nullptr;
}
