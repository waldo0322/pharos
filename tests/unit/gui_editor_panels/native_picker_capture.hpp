// SPDX-License-Identifier: MIT
#pragma once

#include <thread>
#include "gui/app/file_dialogs.hpp"
#include "gui/app/png_writer.hpp"

// Opt-in evidence of the Windows picker. The worker creates its own desktop and never
// switches the input desktop. Only a dialog belonging to that worker can be captured or closed.
namespace setup_picker_capture {
struct Capture {
  std::string output, error;
  HWND owner = nullptr;
  int width = 1280, height = 760;
  unsigned ticks = 0;
  bool sized = false, finished = false;
};
inline thread_local Capture* current = nullptr;

inline BOOL CALLBACK find_dialog(HWND window, LPARAM arg) {
  wchar_t cls[64]{};
  GetClassNameW(window,cls,64);
  if (std::wstring_view(cls) == L"#32770" &&
      GetWindow(window,GW_OWNER) == current->owner) {
    *reinterpret_cast<HWND*>(arg) = window;
    return FALSE;
  }
  return TRUE;
}

inline void CALLBACK capture_tick(HWND, UINT, UINT_PTR timer, DWORD) {
  auto& state = *current;
  HWND dialog = nullptr;
  EnumThreadWindows(GetCurrentThreadId(),find_dialog,reinterpret_cast<LPARAM>(&dialog));
  if (!dialog) {
    if (++state.ticks > 150) {
      state.error = "The picker did not appear on the test desktop.";
      KillTimer(nullptr,timer);
      PostQuitMessage(1);
    }
    return;
  }
  if (!state.sized) {
    SetWindowPos(dialog,nullptr,0,0,state.width,state.height,SWP_NOZORDER | SWP_NOACTIVATE);
    state.sized = true;
    state.ticks = 0;
    return;
  }
  if (++state.ticks < 10) return;
  KillTimer(nullptr,timer);
  BITMAPINFO info{};
  info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = state.width;
  info.bmiHeader.biHeight = -state.height;
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  void* pixels = nullptr;
  HDC dc = CreateCompatibleDC(nullptr);
  HBITMAP bitmap = CreateDIBSection(dc,&info,DIB_RGB_COLORS,&pixels,nullptr,0);
  HGDIOBJ previous = bitmap ? SelectObject(dc,bitmap) : nullptr;
  if (bitmap && PrintWindow(dialog,dc,2)) {
    GdiFlush();
    const auto* first = static_cast<const std::uint8_t*>(pixels);
    std::vector<std::uint8_t> bgra(first,first + 4ull*state.width*state.height);
    for (std::size_t i = 3; i < bgra.size(); i += 4) bgra[i] = 255;
    state.error = sim::gui::write_png_bgra(state.output,bgra,state.width,state.height);
  } else state.error = "Windows did not render the picker.";
  if (previous) SelectObject(dc,previous);
  if (bitmap) DeleteObject(bitmap);
  DeleteDC(dc);
  state.finished = true;
  PostMessageW(dialog,WM_COMMAND,IDCANCEL,0);
}

inline std::string capture(const std::filesystem::path& dir, sim::gui::ShellCore& core, const char* name,
                           sim::gui::ShellPicker purpose, const std::string& scenario_id = {}) {
  Capture state;
  state.output = edtest::utf8(dir / (std::string(name)+".png"));
  std::thread worker([&] {
    auto old = GetThreadDesktop(GetCurrentThreadId());
    const auto desktop_name = L"PHAROS-picker-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetCurrentThreadId());
    HDESK desktop = CreateDesktopW(desktop_name.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
    if (!desktop || !SetThreadDesktop(desktop)) {
      if (desktop) CloseDesktop(desktop);
      state.error = "Cannot open an isolated desktop for the native picker.";
      return;
    }
    const HRESULT initialized = CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    state.owner = CreateWindowExW(0,L"STATIC",L"Setup capture owner",WS_OVERLAPPED,0,0,1,1,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    current = &state;
    const auto timer = SetTimer(nullptr,0,100,capture_tick);
    if (state.owner && timer && SUCCEEDED(initialized))
      sim::gui::pick_shell_path(state.owner, core, purpose, {}, scenario_id);
    if (!state.finished && state.error.empty()) state.error = "The native picker closed without a capture.";
    if (timer) KillTimer(nullptr,timer);
    current = nullptr;
    if (state.owner) DestroyWindow(state.owner);
    if (SUCCEEDED(initialized)) CoUninitialize();
    SetThreadDesktop(old);
    CloseDesktop(desktop);
  });
  worker.join();
  return state.error;
}
} // namespace setup_picker_capture
