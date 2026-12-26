// GTK 主窗口：无边框、最小尺寸、窗口控制。
#pragma once

#include <gtk/gtk.h>

#include <functional>
#include <utility>

class GtkMainWindow {
  public:
    bool Create(const char* title, int width, int height);
    ~GtkMainWindow();

    GtkWindow* Handle() const { return window_ ? GTK_WINDOW(window_) : nullptr; }
    void Present();

    void Minimize();
    bool ToggleMaximize();
    void Close();
    bool ToggleFullscreen();
    void BeginMoveDrag(int button, double xRoot, double yRoot);

    void SetDeleteHandler(std::function<void()> handler) { onDelete_ = std::move(handler); }

  private:
    static gboolean OnDelete(GtkWidget* widget, GdkEvent* event, gpointer userData);
    static void OnDestroy(GtkWidget* widget, gpointer userData);

    GtkWidget* window_ = nullptr;
    bool fullscreen_ = false;
    std::function<void()> onDelete_;
};
