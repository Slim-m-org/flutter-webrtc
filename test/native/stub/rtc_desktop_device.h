#ifndef TEST_STUB_RTC_DESKTOP_DEVICE_H_
#define TEST_STUB_RTC_DESKTOP_DEVICE_H_

// Just the options, with libwebrtc's defaults, so the native tests build without downloading it.
namespace libwebrtc {
struct RTCDesktopCapturerOptions {
  bool show_cursor = true;
  bool focus_window = true;
  bool allow_wgc_window_capturer = false;
  bool wgc_border_required = true;
};
}  // namespace libwebrtc

#endif  // TEST_STUB_RTC_DESKTOP_DEVICE_H_
