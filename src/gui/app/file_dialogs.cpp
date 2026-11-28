// SPDX-License-Identifier: MIT
#include "gui/app/file_dialogs.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shobjidl.h>
#include <shlobj.h>

#include "gui/app/window.hpp"

namespace sim::gui {

std::optional<std::string> pick_path(HWND__* owner, PickKind kind, const std::string& title_utf8,
                                     const std::string& filter_label_utf8, const std::filesystem::path& initial_folder,
                                     const std::string& initial_name) {
  IFileDialog* dlg = nullptr;
  const CLSID clsid = kind == PickKind::SAVE_FILE ? CLSID_FileSaveDialog : CLSID_FileOpenDialog;
  if (FAILED(CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return std::nullopt;
  const std::wstring title = wide_from_utf8(title_utf8);
  const std::wstring label = wide_from_utf8(filter_label_utf8);
  dlg->SetTitle(title.c_str());
  if (kind == PickKind::SAVE_FILE && !initial_name.empty()) dlg->SetFileName(wide_from_utf8(initial_name).c_str());
  if (!initial_folder.empty()) {
    std::error_code ec;
    const auto absolute = std::filesystem::absolute(initial_folder, ec);
    IShellItem* folder = nullptr;
    if (!ec && SUCCEEDED(SHCreateItemFromParsingName(absolute.c_str(), nullptr, IID_PPV_ARGS(&folder)))) {
      dlg->SetFolder(folder);
      folder->Release();
    }
  }
  if (kind == PickKind::SAVE_FILE && initial_folder.empty()) {
    IShellItem* documents = nullptr;
    if (SUCCEEDED(SHGetKnownFolderItem(FOLDERID_Documents, KF_FLAG_DEFAULT, nullptr, IID_PPV_ARGS(&documents)))) {
      dlg->SetFolder(documents);
      documents->Release();
    }
  }
  DWORD options = 0;
  dlg->GetOptions(&options);
  if (kind == PickKind::FOLDER) {
    dlg->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
  } else {
    dlg->SetOptions(options | FOS_FORCEFILESYSTEM);
    const COMDLG_FILTERSPEC spec[1] = {{label.c_str(), L"*.toml"}};
    dlg->SetFileTypes(1, spec);
    dlg->SetDefaultExtension(L"toml");
  }
  std::optional<std::string> out;
  if (SUCCEEDED(dlg->Show(owner))) {
    IShellItem* item = nullptr;
    if (SUCCEEDED(dlg->GetResult(&item))) {
      PWSTR path = nullptr;
      if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        out = utf8_from_wide(path);
        CoTaskMemFree(path);
      }
      item->Release();
    }
  }
  dlg->Release();
  return out;
}

}  // namespace sim::gui
