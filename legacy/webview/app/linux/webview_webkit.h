// WebKitGTK 宿主：voxel://app 资源、导航拦截、开发模式热重载。
#pragma once

#include <webkit2/webkit2.h>

#include <string>

class WebKitHost {
  public:
    bool Create(GtkWindow* parent, const std::wstring& srcDir, bool devMode,
                const std::string& startUrl);
    void Shutdown();

    WebKitWebView* View() const { return view_; }
    WebKitUserContentManager* ContentManager() const { return ucm_; }

  private:
    static void OnUriScheme(WebKitURISchemeRequest* request, gpointer userData);
    static gboolean OnDecidePolicy(WebKitWebView* view, WebKitPolicyDecision* decision,
                                   WebKitPolicyDecisionType type, gpointer userData);
    static WebKitWebView* OnCreate(WebKitWebView* view, WebKitNavigationAction* action,
                                   gpointer userData);
    static void OnDevFileChanged(GFileMonitor* monitor, GFile* file, GFile* other,
                                 GFileMonitorEvent event, gpointer userData);
    static gboolean ReloadNow(gpointer userData);

    void StartDevWatcher(const std::wstring& dir);
    void StopDevWatcher();

    WebKitWebView* view_ = nullptr;
    WebKitUserContentManager* ucm_ = nullptr;
    GFileMonitor* devMonitor_ = nullptr;
    guint reloadSource_ = 0;
    bool devMode_ = false;
};
