#ifndef FLUTTER_WEBRTC_PLUGIN_APPLICATION_WINDOWS_H_
#define FLUTTER_WEBRTC_PLUGIN_APPLICATION_WINDOWS_H_

#include <string>
#include <vector>

namespace flutter_webrtc_plugin {

// The prefix of a source id that names every window of one application.
inline constexpr const char* kApplicationSourcePrefix = "app:";

// The process id behind an `app:<pid>` source id, or 0 when `source_id` is not one.
unsigned ApplicationPidFromSourceId(const std::string& source_id);

// An application that has a window to share. `name` already says how many windows it has.
struct ApplicationInfo {
  unsigned pid = 0;
  std::string name;
};

// One window of an application, in screen pixels. `id` is the source id libwebrtc's window list uses for it.
struct ApplicationWindow {
  std::string id;
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;
  bool minimized = false;
};

#ifdef _WIN32
// The applications with a titled top-level window, this process's own left out.
std::vector<ApplicationInfo> ListApplications();

// The visible windows of `pid`, the one in front first.
std::vector<ApplicationWindow> WindowsOfApplication(unsigned pid);
#endif

}  // namespace flutter_webrtc_plugin

#endif  // FLUTTER_WEBRTC_PLUGIN_APPLICATION_WINDOWS_H_
