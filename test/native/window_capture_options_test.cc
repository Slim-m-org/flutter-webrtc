#include "check.h"
#include "window_capture_options.h"

namespace {

using flutter_webrtc_plugin::ShareCapturerOptions;

// libwebrtc's default asks the window to paint itself for every frame, which made a game draw out of turn on its own monitor.
TEST(WindowCaptureOptions_WindowOnWindowsIsReadFromTheCompositor) {
  const auto options = ShareCapturerOptions(true, true);
  CHECK(options.allow_wgc_window_capturer);
  CHECK(!options.wgc_border_required);
}

// Start fails when Windows refuses to bring the window forward.
TEST(WindowCaptureOptions_WindowOnWindowsStaysWhereItIs) {
  CHECK(!ShareCapturerOptions(true, true).focus_window);
}

TEST(WindowCaptureOptions_EverythingElseKeepsTheDefaults) {
  const auto options = ShareCapturerOptions(false, true);
  CHECK(!options.allow_wgc_window_capturer);
  CHECK(options.wgc_border_required);
  CHECK(options.focus_window);
}

TEST(WindowCaptureOptions_CursorIsTheSharersChoice) {
  CHECK(ShareCapturerOptions(true, true).show_cursor);
  CHECK(!ShareCapturerOptions(true, false).show_cursor);
  CHECK(!ShareCapturerOptions(false, false).show_cursor);
}

}  // namespace
