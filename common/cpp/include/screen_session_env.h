#ifndef FLUTTER_WEBRTC_SCREEN_SESSION_ENV_H_
#define FLUTTER_WEBRTC_SCREEN_SESSION_ENV_H_

#include <cstdlib>
#include <cstring>

namespace flutter_webrtc_plugin {

// libwebrtc picks the portal screen capturer only when XDG_SESSION_TYPE says
// wayland, and otherwise opens an X display; with no DISPLAY that yields no
// capturer and the process segfaults. Returns false when no screen backend
// exists, and otherwise makes sure the portal is chosen when X is absent.
inline bool PrepareScreenSession() {
  const char* display = std::getenv("DISPLAY");
  if (display && *display) {
    return true;
  }
  const char* wayland = std::getenv("WAYLAND_DISPLAY");
  if (!wayland || !*wayland) {
    return false;
  }
  setenv("XDG_SESSION_TYPE", "wayland", 1);
  return true;
}

// Whether libwebrtc captures through the xdg-desktop-portal here, by the same
// rule as its DesktopCapturer::IsRunningUnderWayland. Call it after
// PrepareScreenSession, which can change the answer.
inline bool CapturesThroughPortal() {
  const char* type = std::getenv("XDG_SESSION_TYPE");
  return type && std::strncmp(type, "wayland", 7) == 0 &&
         std::getenv("WAYLAND_DISPLAY") != nullptr;
}

// Whether windows can be listed. libwebrtc's window capturer is X11 only: with
// the portal, or without an X display, there is none, and the process aborts.
inline bool CanListWindows() {
  const char* display = std::getenv("DISPLAY");
  return display && *display && !CapturesThroughPortal();
}

}  // namespace flutter_webrtc_plugin

#endif  // FLUTTER_WEBRTC_SCREEN_SESSION_ENV_H_
