#include "dialogs_gtk.h"

#include "../../../../core/dirs.h"
#include "../../../../core/fs.h"
#include "../../../../core/util.h"

#include <gtk/gtk.h>

namespace {

std::wstring PickFile(voxel::platform::WindowHandle owner, const std::wstring& initial, int kind) {
    GtkWindow* parent = static_cast<GtkWindow*>(owner);
    const char* title = kind == 0 ? "选择文件夹"
                                  : (kind == 1 ? "选择 Java 可执行文件" : "选择 PNG 图片");
    const GtkFileChooserAction action =
        kind == 0 ? GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER : GTK_FILE_CHOOSER_ACTION_OPEN;

    GtkFileChooserNative* dialog =
        gtk_file_chooser_native_new(title, parent, action, "选择", "取消");
    GtkFileChooser* chooser = GTK_FILE_CHOOSER(dialog);

    if (kind == 1) {
        GtkFileFilter* filter = gtk_file_filter_new();
        gtk_file_filter_set_name(filter, "Java 可执行文件");
        gtk_file_filter_add_pattern(filter, "java");
        gtk_file_chooser_add_filter(chooser, filter);
    } else if (kind == 2) {
        GtkFileFilter* filter = gtk_file_filter_new();
        gtk_file_filter_set_name(filter, "PNG 图片");
        gtk_file_filter_add_pattern(filter, "*.png");
        gtk_file_chooser_add_filter(chooser, filter);
    }

    if (!initial.empty() && voxel::fs::IsDirectory(initial)) {
        const std::string text = voxel::WideToUtf8(initial);
        gtk_file_chooser_set_current_folder(chooser, text.c_str());
    }

    std::wstring result;
    if (gtk_native_dialog_run(GTK_NATIVE_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        gchar* filename = gtk_file_chooser_get_filename(chooser);
        if (filename) {
            result = voxel::Utf8ToWide(filename);
            g_free(filename);
        }
    }
    g_object_unref(dialog);
    return result;
}

}  // namespace

void RegisterGtkFilePickers() { voxel::detail::SetFilePickerHook(&PickFile); }
