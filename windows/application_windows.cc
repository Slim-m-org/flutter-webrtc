#ifdef _WIN32

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>

#include <algorithm>
#include <map>

#include "application_windows.h"

namespace flutter_webrtc_plugin {

namespace {

constexpr int kSmallestWindow = 16;

std::string ToUtf8(const std::wstring& wide) {
  if (wide.empty()) {
    return {};
  }
  const int size = WideCharToMultiByte(CP_UTF8, 0, wide.data(),
                                       static_cast<int>(wide.size()), nullptr,
                                       0, nullptr, nullptr);
  std::string out(static_cast<size_t>(size), '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                      out.data(), size, nullptr, nullptr);
  return out;
}

bool IsCloaked(HWND hwnd) {
  DWORD cloaked = 0;
  return SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked,
                                         sizeof(cloaked))) &&
         cloaked != 0;
}

// What the screen shows of `hwnd`, shadow left out.
bool VisibleBounds(HWND hwnd, RECT* rect) {
  if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, rect,
                                      sizeof(*rect)))) {
    return true;
  }
  return GetWindowRect(hwnd, rect) != 0;
}

bool IsShareableWindow(HWND hwnd) {
  if (!IsWindowVisible(hwnd) || IsCloaked(hwnd)) {
    return false;
  }
  const LONG_PTR ex_style = GetWindowLongPtr(hwnd, GWL_EXSTYLE);
  return (ex_style & WS_EX_TRANSPARENT) == 0;
}

std::wstring WindowTitle(HWND hwnd) {
  const int length = GetWindowTextLengthW(hwnd);
  if (length <= 0) {
    return {};
  }
  std::wstring title(static_cast<size_t>(length) + 1, L'\0');
  const int copied = GetWindowTextW(hwnd, title.data(), length + 1);
  title.resize(static_cast<size_t>(std::max(copied, 0)));
  return title;
}

std::wstring ClassName(HWND hwnd) {
  wchar_t name[128] = {};
  GetClassNameW(hwnd, name, 128);
  return name;
}

bool IsShellWindow(HWND hwnd) {
  const std::wstring name = ClassName(hwnd);
  return name == L"Progman" || name == L"WorkerW" || name == L"Shell_TrayWnd" ||
         name == L"Shell_SecondaryTrayWnd";
}

std::wstring ExecutablePath(DWORD pid) {
  HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!process) {
    return {};
  }
  wchar_t path[MAX_PATH * 2] = {};
  DWORD size = MAX_PATH * 2;
  const bool ok = QueryFullProcessImageNameW(process, 0, path, &size) != 0;
  CloseHandle(process);
  return ok ? std::wstring(path, size) : std::wstring();
}

std::wstring BaseName(const std::wstring& path) {
  const size_t slash = path.find_last_of(L"\\/");
  std::wstring name = slash == std::wstring::npos ? path : path.substr(slash + 1);
  const size_t dot = name.find_last_of(L'.');
  return dot == std::wstring::npos ? name : name.substr(0, dot);
}

struct Found {
  std::wstring name;
  int windows = 0;
};

BOOL CALLBACK CollectApplications(HWND hwnd, LPARAM param) {
  auto* found = reinterpret_cast<std::map<DWORD, Found>*>(param);
  // Another process's title is read without messaging it, our own is skipped first.
  DWORD pid = 0;
  GetWindowThreadProcessId(hwnd, &pid);
  if (pid == 0 || pid == GetCurrentProcessId() || !IsShareableWindow(hwnd) ||
      IsIconic(hwnd) || IsShellWindow(hwnd) ||
      GetWindow(hwnd, GW_OWNER) != nullptr ||
      (GetWindowLongPtr(hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) != 0 ||
      WindowTitle(hwnd).empty()) {
    return TRUE;
  }
  RECT rect{};
  if (!VisibleBounds(hwnd, &rect) ||
      rect.right - rect.left < kSmallestWindow ||
      rect.bottom - rect.top < kSmallestWindow) {
    return TRUE;
  }
  Found& entry = (*found)[pid];
  ++entry.windows;
  if (entry.name.empty()) {
    entry.name = BaseName(ExecutablePath(pid));
  }
  return TRUE;
}

struct Collector {
  DWORD pid;
  std::vector<ApplicationWindow>* out;
};

BOOL CALLBACK CollectWindows(HWND hwnd, LPARAM param) {
  auto* collector = reinterpret_cast<Collector*>(param);
  DWORD pid = 0;
  GetWindowThreadProcessId(hwnd, &pid);
  if (pid != collector->pid || !IsShareableWindow(hwnd) ||
      IsShellWindow(hwnd)) {
    return TRUE;
  }
  RECT rect{};
  if (!VisibleBounds(hwnd, &rect)) {
    return TRUE;
  }
  ApplicationWindow window;
  window.id = std::to_string(reinterpret_cast<uintptr_t>(hwnd));
  window.minimized = IsIconic(hwnd) != 0;
  window.x = rect.left;
  window.y = rect.top;
  window.width = rect.right - rect.left;
  window.height = rect.bottom - rect.top;
  if (window.minimized) {
    collector->out->push_back(window);
    return TRUE;
  }
  // A window on no monitor shows nothing, and would stretch the canvas to reach it.
  if (window.width >= kSmallestWindow && window.height >= kSmallestWindow &&
      MonitorFromRect(&rect, MONITOR_DEFAULTTONULL) != nullptr) {
    collector->out->push_back(window);
  }
  return TRUE;
}

}  // namespace

std::vector<ApplicationInfo> ListApplications() {
  std::map<DWORD, Found> found;
  EnumWindows(CollectApplications, reinterpret_cast<LPARAM>(&found));
  std::vector<ApplicationInfo> apps;
  for (const auto& [pid, entry] : found) {
    ApplicationInfo info;
    info.pid = pid;
    std::string name = ToUtf8(entry.name.empty() ? L"Application" : entry.name);
    if (entry.windows > 1) {
      name += " (" + std::to_string(entry.windows) + " windows)";
    }
    info.name = name;
    apps.push_back(info);
  }
  return apps;
}

std::vector<ApplicationWindow> WindowsOfApplication(unsigned pid) {
  std::vector<ApplicationWindow> windows;
  Collector collector{pid, &windows};
  EnumWindows(CollectWindows, reinterpret_cast<LPARAM>(&collector));
  return windows;
}

}  // namespace flutter_webrtc_plugin

#endif  // _WIN32
