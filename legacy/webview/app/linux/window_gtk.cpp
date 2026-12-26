#include "window_gtk.h"

#include <gtk/gtk.h>

namespace {

const char* kWindowCss =
    "window { background-color: #07110c; }\n"
    "headerbar { background: transparent; }\n";

}  // namespace

bool GtkMainWindow::Create(const char* title, int width, int height) {
    window_ = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    if (!window_) return false;

    gtk_window_set_title(GTK_WINDOW(window_), title);
    gtk_window_set_default_size(GTK_WINDOW(window_), width, height);
    gtk_window_set_decorated(GTK_WINDOW(window_), FALSE);
    gtk_window_set_resizable(GTK_WINDOW(window_), TRUE);

    GdkGeometry hints{};
    hints.min_width = 1020;
    hints.min_height = 680;
    gtk_window_set_geometry_hints(GTK_WINDOW(window_), nullptr, &hints, GDK_HINT_MIN_SIZE);

    GtkCssProvider* css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, kWindowCss, -1, nullptr);
    gtk_style_context_add_provider_for_screen(
        gdk_screen_get_default(), GTK_STYLE_PROVIDER(css),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    g_signal_connect(window_, "delete-event", G_CALLBACK(OnDelete), this);
    g_signal_connect(window_, "destroy", G_CALLBACK(OnDestroy), this);
    return true;
}

GtkMainWindow::~GtkMainWindow() {
    if (window_ && GTK_IS_WIDGET(window_)) {
        gtk_widget_destroy(window_);
        window_ = nullptr;
    }
}

void GtkMainWindow::Present() {
    if (!window_) return;
    gtk_widget_show_all(window_);
    gtk_window_present(GTK_WINDOW(window_));
}

void GtkMainWindow::Minimize() {
    if (window_) gtk_window_iconify(GTK_WINDOW(window_));
}

bool GtkMainWindow::ToggleMaximize() {
    if (!window_) return false;
    if (gtk_window_is_maximized(GTK_WINDOW(window_))) {
        gtk_window_unmaximize(GTK_WINDOW(window_));
        return false;
    }
    gtk_window_maximize(GTK_WINDOW(window_));
    return true;
}

void GtkMainWindow::Close() {
    if (window_) gtk_window_close(GTK_WINDOW(window_));
}

bool GtkMainWindow::ToggleFullscreen() {
    if (!window_) return false;
    if (fullscreen_) {
        gtk_window_unfullscreen(GTK_WINDOW(window_));
        fullscreen_ = false;
    } else {
        gtk_window_fullscreen(GTK_WINDOW(window_));
        fullscreen_ = true;
    }
    return fullscreen_;
}

void GtkMainWindow::BeginMoveDrag(int button, double xRoot, double yRoot) {
    if (!window_) return;
    gtk_window_begin_move_drag(GTK_WINDOW(window_), button, static_cast<gint>(xRoot),
                               static_cast<gint>(yRoot), gtk_get_current_event_time());
}

gboolean GtkMainWindow::OnDelete(GtkWidget* widget, GdkEvent*, gpointer userData) {
    auto* self = static_cast<GtkMainWindow*>(userData);
    if (self && self->onDelete_) self->onDelete_();
    (void)widget;
    return FALSE;  // 继续默认销毁流程
}

void GtkMainWindow::OnDestroy(GtkWidget*, gpointer userData) {
    auto* self = static_cast<GtkMainWindow*>(userData);
    if (self) self->window_ = nullptr;
}
