// Voxel MC Launcher 2 —— Linux / GTK3 + WebKit2GTK 桌面宿主入口。
//
// 与 Windows 原生版的差异仅在窗口/WebView 壳：命令表、core/net/launch 完全共用
// app/commands.cpp。界面使用仓库内嵌的 HTML/CSS/JS，不依赖系统 WebView2。
//
// 说明：这里直接用 gtk_init + gtk_main 驱动 GtkWindow，而不是 GtkApplication。
// GtkApplication 会尝试注册 D-Bus 会话服务；在某些精简桌面、容器或 Xvfb 环境中
// 注册过程可能阻塞 activate，导致进程存活但窗口永远不显示。直接 GTK 主循环没有
// 这个依赖，在真实桌面与无头测试环境行为一致。

#include <gtk/gtk.h>

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "app/bridge.h"
#include "app/commands.h"
#include "app/linux/bridge_gtk.h"
#include "app/linux/dialogs_gtk.h"
#include "app/linux/webview_webkit.h"
#include "app/linux/window_gtk.h"
#include "core/config.h"
#include "core/fs.h"
#include "core/util.h"
#include "launch/launch.h"
#include "platform/os.h"

namespace {

constexpr const char* kAppTitle = "Voxel Launcher";

#define VOXEL_GTK_TRACE(...)                                      \
    do {                                                          \
        if (g_getenv("VOXEL_GTK_TRACE")) {                        \
            std::fprintf(stderr, "[voxel-gtk] " __VA_ARGS__);     \
            std::fputc('\n', stderr);                             \
            std::fflush(stderr);                                  \
        }                                                         \
    } while (0)

std::wstring ResolveSrcDir() {
    const std::wstring dir = voxel::fs::ParentDir(voxel::platform::ExePath());
    const std::wstring candidates[] = {
        voxel::fs::Join(dir, L"src"),
        voxel::fs::Join(voxel::fs::ParentDir(dir), L"src"),
        voxel::fs::Join(voxel::fs::ParentDir(voxel::fs::ParentDir(dir)), L"src"),
    };
    for (const auto& candidate : candidates) {
        if (voxel::fs::IsDirectory(candidate)) return candidate;
    }
    return candidates[0];
}

void OpenUri(const std::string& uri) {
    GError* error = nullptr;
    if (!g_app_info_launch_default_for_uri(uri.c_str(), nullptr, &error)) {
        if (error) g_error_free(error);
        gchar* argv[] = {const_cast<gchar*>("xdg-open"), const_cast<gchar*>(uri.c_str()), nullptr};
        g_spawn_async(nullptr, argv, nullptr, G_SPAWN_SEARCH_PATH, nullptr, nullptr, nullptr,
                      nullptr);
    }
}

class LinuxHost : public voxel::app::Host {
  public:
    LinuxHost(GtkMainWindow& window, WebKitHost& webview)
        : window_(window), webview_(webview) {}

    voxel::platform::WindowHandle Window() override { return window_.Handle(); }
    const char* Platform() const override { return "linux"; }
    const char* Arch() const override {
#if defined(__aarch64__)
        return "arm64";
#elif defined(__arm__)
        return "arm";
#elif defined(__x86_64__)
        return "x64";
#elif defined(__i386__)
        return "x86";
#else
        return "unknown";
#endif
    }

    void ApplyZoom(int percent) override {
        if (!webview_.View()) return;
        const int clamped = percent < 50 ? 50 : (percent > 200 ? 200 : percent);
        webkit_web_view_set_zoom_level(webview_.View(), static_cast<double>(clamped) / 100.0);
    }

    void Minimize() override { window_.Minimize(); }
    bool ToggleMaximize() override { return window_.ToggleMaximize(); }
    void Close() override { window_.Close(); }
    bool ToggleFullscreen() override { return window_.ToggleFullscreen(); }
    void BeginDrag(int button, double xRoot, double yRoot) override {
        window_.BeginMoveDrag(button, xRoot, yRoot);
    }

    void OpenUrl(const std::wstring& url) override { OpenUri(voxel::WideToUtf8(url)); }

    void OpenDirectory(const std::wstring& path) override {
        gchar* uri = g_filename_to_uri(voxel::WideToUtf8(path).c_str(), nullptr, nullptr);
        if (uri) {
            OpenUri(uri);
            g_free(uri);
        }
    }

  private:
    GtkMainWindow& window_;
    WebKitHost& webview_;
};

struct AppState {
    GtkWidget* window = nullptr;  // == GtkMainWindow::Handle()，用于接 destroy → gtk_main_quit
    GtkMainWindow windowOwner;
    WebKitHost webview;
    std::shared_ptr<Bridge> bridge;
    std::unique_ptr<GtkTransport> transport;
    std::unique_ptr<LinuxHost> host;
    std::unique_ptr<voxel::app::Commands> commands;
    bool devMode = false;
    std::wstring srcDir;
};

void OnWindowDestroy(GtkWidget* widget, gpointer) {
    (void)widget;
    gtk_main_quit();
}

// 从工作线程出现的回调不再碰已销毁的 WebView：先停游戏，再摘桥/传输层
void StopBridges(AppState& state) {
    voxel::Launcher::Instance().Shutdown();
    if (state.bridge) state.bridge->Detach();
    if (state.transport) state.transport->Detach();
    state.webview.Shutdown();
}

bool StartApp(AppState& state) {
    VOXEL_GTK_TRACE("creating GTK window");
    if (!state.windowOwner.Create(kAppTitle, 1240, 800)) return false;
    state.window = GTK_WIDGET(state.windowOwner.Handle());
    g_signal_connect(state.window, "destroy", G_CALLBACK(OnWindowDestroy), nullptr);
    state.windowOwner.SetDeleteHandler([&state]() { StopBridges(state); });

    VOXEL_GTK_TRACE("window created, creating WebKit view");
    if (!state.webview.Create(state.windowOwner.Handle(), state.srcDir, state.devMode,
                               "voxel://app/index.html")) {
        return false;
    }
    VOXEL_GTK_TRACE("WebKit view created, attaching bridge");

    state.bridge = std::make_shared<Bridge>();
    state.transport = std::make_unique<GtkTransport>(state.webview.View(), state.bridge.get());
    state.transport->Attach();
    state.bridge->Attach(state.transport.get());

    state.host = std::make_unique<LinuxHost>(state.windowOwner, state.webview);
    state.commands = std::make_unique<voxel::app::Commands>(state.bridge, *state.host);
    state.commands->Register();
    state.host->ApplyZoom(state.commands->Settings().value("uiScale", 100));

    state.windowOwner.Present();
    VOXEL_GTK_TRACE("window presented");
    return true;
}

void Teardown(AppState& state) {
    voxel::Launcher::Instance().Shutdown();
    if (state.bridge) state.bridge->Detach();
    state.transport.reset();
    state.commands.reset();
    state.host.reset();
    state.bridge.reset();
    state.webview.Shutdown();
}

}  // namespace

int main(int argc, char** argv) {
    AppState state;
    {
        const char* env = g_getenv("VOXEL_DEV");
        if (env && g_strcmp0(env, "1") == 0) state.devMode = true;
        for (int i = 1; i < argc; ++i) {
            if (g_strcmp0(argv[i], "--dev") == 0) state.devMode = true;
        }
    }
    state.srcDir = ResolveSrcDir();

    // 先把宿主自己的 --dev 摘掉再交给 GTK 解析（--display 等标准参数仍有效）
    std::vector<char*> args;
    args.push_back(argv[0]);
    for (int i = 1; i < argc; ++i) {
        if (g_strcmp0(argv[i], "--dev") != 0) args.push_back(argv[i]);
    }
    int gtkArgc = static_cast<int>(args.size());
    char** gtkArgv = args.data();
    gtk_init(&gtkArgc, &gtkArgv);
    VOXEL_GTK_TRACE("gtk_init done, registering dialogs");
    RegisterGtkFilePickers();

    const bool ok = StartApp(state);
    if (ok) {
        VOXEL_GTK_TRACE("entering gtk_main");
        gtk_main();
        VOXEL_GTK_TRACE("gtk_main returned");
    }
    Teardown(state);
    return ok ? 0 : 1;
}
