// license:GPLv3+
#include "Platform.h"
#include "GameRecord.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>

namespace ScoreTracker::Viewer::Platform {
std::optional<std::string> ChooseFolder(void* window, const std::string& title, const std::string& start) {
   IFileOpenDialog* dialog = nullptr;
   if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) return std::nullopt;
   std::optional<std::string> result;
   DWORD flags = 0;
   dialog->GetOptions(&flags);
   dialog->SetOptions(flags | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
   dialog->SetTitle(Utf8Path(title).wstring().c_str());
   IShellItem* folder = nullptr;
   if (!start.empty() && SUCCEEDED(SHCreateItemFromParsingName(Utf8Path(start).wstring().c_str(), nullptr, IID_PPV_ARGS(&folder)))) {
      dialog->SetFolder(folder);
      folder->Release();
   }
   if (SUCCEEDED(dialog->Show(static_cast<HWND>(window)))) {
      IShellItem* item = nullptr;
      if (SUCCEEDED(dialog->GetResult(&item))) {
         PWSTR path = nullptr;
         if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
            result = PathUtf8(fs::path(path));
            CoTaskMemFree(path);
         }
         item->Release();
      }
   }
   dialog->Release();
   return result;
}

void Reveal(const fs::path& path) {
   PIDLIST_ABSOLUTE item = ILCreateFromPathW(path.wstring().c_str());
   if (!item) return;
   SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
   ILFree(item);
}

void OpenUrl(const std::string& url) {
   ShellExecuteW(nullptr, L"open", Utf8Path(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void Maximize(void* window) { ShowWindow(static_cast<HWND>(window), SW_MAXIMIZE); }

void BringToFront(void* window) {
   const auto handle = static_cast<HWND>(window);
   if (IsIconic(handle)) ShowWindow(handle, SW_RESTORE);
   ShowWindow(handle, SW_SHOW);
   SetForegroundWindow(handle);
}
}
