// license:GPLv3+
#include "Platform.h"
#include "GameRecord.h"
#include "Host.h"
#include <gtk/gtk.h>

namespace ScoreTracker::Viewer::Platform {
fs::path DataDirectory() {
   const auto xdg = Environment("XDG_DATA_HOME");
   return (xdg.empty() ? HomeDirectory() / ".local/share" : Utf8Path(xdg)) / "ScoreTracker";
}

std::optional<std::string> ChooseFolder(void* window, const std::string& title, const std::string& start) {
   GtkFileChooserNative* dialog = gtk_file_chooser_native_new(title.c_str(), GTK_WINDOW(window),
      GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER, "_Choose", "_Cancel");
   if (!start.empty()) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(dialog), start.c_str());
   std::optional<std::string> result;
   if (gtk_native_dialog_run(GTK_NATIVE_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
      if (char* path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dialog))) {
         result = path;
         g_free(path);
      }
   }
   g_object_unref(dialog);
   return result;
}

void Reveal(const fs::path& path) {
   gchar* uri = g_filename_to_uri(path.parent_path().c_str(), nullptr, nullptr);
   if (!uri) return;
   g_app_info_launch_default_for_uri(uri, nullptr, nullptr);
   g_free(uri);
}

void Maximize(void* window) { gtk_window_maximize(GTK_WINDOW(window)); }

void BringToFront(void* window) { gtk_window_present(GTK_WINDOW(window)); }
}
