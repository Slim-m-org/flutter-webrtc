#ifndef FLUTTER_WEBRTC_WINDOW_CAPTURE_OPTIONS_H_
#define FLUTTER_WEBRTC_WINDOW_CAPTURE_OPTIONS_H_

#include "rtc_desktop_device.h"

namespace flutter_webrtc_plugin {

// How a screen or window is captured for a share. `windows_window` is true for a window on Windows.
inline libwebrtc::RTCDesktopCapturerOptions ShareCapturerOptions(
    bool windows_window,
    bool show_cursor) {
  libwebrtc::RTCDesktopCapturerOptions options;
  options.show_cursor = show_cursor;
  if (windows_window) {
    // The default capturer calls PrintWindow for every frame, which makes a game draw out of turn on its own monitor.
    options.allow_wgc_window_capturer = true;
    options.wgc_border_required = false;
    // Start fails when Windows refuses the foreground change, and this capturer reads covered windows.
    options.focus_window = false;
  }
  return options;
}

}  // namespace flutter_webrtc_plugin

#endif  // FLUTTER_WEBRTC_WINDOW_CAPTURE_OPTIONS_H_
