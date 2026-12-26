// Voxel MC Launcher 2 —— Linux（GTK3 + WebKitGTK）宿主入口。
//
// 与 Windows 入口的差异仅限"窗口/WebView 壳"：命令表、core/net/launch 完全共用
// app/commands.cpp。无边框窗口通过 gtk_window_set_decorated(FALSE) 实现。

#include <gtk/gtk.h>

#include <algorithm>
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
    GtkMainWindow window;
    WebKitHost webview;
    std::shared_ptr<Bridge> bridge;
    std::unique_ptr<GtkTransport> transport;
    std::unique_ptr<LinuxHost> host;
    std::unique_ptr<voxel::app::Commands> commands;
    bool created = false;
    bool devMode = false;
    std::wstring srcDir;
};

void OnActivate(GtkApplication* app, gpointer userData) {
    auto* state = static_cast<AppState*>(userData);

    if (state->created) {
        state->window.Present();
        return;
    }
    state->created = true;

    if (!state->window.Create(kAppTitle, 1240, 800)) {
        g_application_quit(G_APPLICATION(app));
        return;
    }

    state->window.SetDeleteHandler([state]() {
        // 先停掉游戏与后台任务，再拆传输层，避免工作线程回调已销毁的 WebView
        voxel::Launcher::Instance().Shutdown();
        if (state->bridge) state->bridge->Detach();
        if (state->transport) state->transport->Detach();
        state->webview.Shutdown();
    });

    if (!state->webview.Create(state->window.Handle(), state->srcDir, state->devMode,
                               "voxel://app/index.html")) {
        g_application_quit(G_APPLICATION(app));
        return;
    }

    state->bridge = std::make_shared<Bridge>();
    state->transport = std::make_unique<GtkTransport>(state->webview.View(), state->bridge.get());
    state->transport->Attach();
    state->bridge->Attach(state->transport.get());

    state->host = std::make_unique<LinuxHost>(state->window, state->webview);
    state->commands = std::make_unique<voxel::app::Commands>(state->bridge, *state->host);
    state->commands->Register();
    state->host->ApplyZoom(state->commands->Settings().value("uiScale", 100));

    state->window.Present();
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

    RegisterGtkFilePickers();

    GtkApplication* app =
        gtk_application_new("io.voxel.launcher", G_APPLICATION_FLAGS_NONE);
    g_signal_connect(app, "activate", G_CALLBACK(OnActivate), &state);

    // GtkApplication 不认识 --dev，先把它从参数里摘掉
    std::vector<char*> args;
    args.push_back(argv[0]);
    for (int i = 1; i < argc; ++i) {
        if (g_strcmp0(argv[i], "--dev") != 0) args.push_back(argv[i]);
    }
    const int status = g_application_run(G_APPLICATION(app), static_cast<int>(args.size()),
                                         args.data());
    g_object_unref(app);

    voxel::Launcher::Instance().Shutdown();
    if (state.bridge) state.bridge->Detach();
    state.transport.reset();
    state.commands.reset();
    state.host.reset();
    state.bridge.reset();
    return status;
}
