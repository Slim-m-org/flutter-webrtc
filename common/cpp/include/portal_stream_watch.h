#ifndef FLUTTER_WEBRTC_PORTAL_STREAM_WATCH_H_
#define FLUTTER_WEBRTC_PORTAL_STREAM_WATCH_H_

#include <optional>

namespace flutter_webrtc_plugin {

// Where the monitor the user picked in the xdg-desktop-portal chooser sits,
// in the compositor's logical coordinates.
struct PortalStreamGeometry {
  int x;
  int y;
  int width;
  int height;
};

// How far the chooser of the share asked for last has come.
enum class PortalChoice { kNotAsked, kWaiting, kMonitor, kWindow };

// libwebrtc talks to the ScreenCast portal itself, asks it for monitors only
// and keeps nothing of the answer but the PipeWire node. This sits on the
// session bus between the two.
//
// On the way out it widens the request to windows, where the portal's
// AvailableSourceTypes has them, and takes the restore token and the persist
// mode out: every share the user asks for is a choice of its own, so a token
// must never answer the chooser with what an earlier share showed.
//
// On the way in it keeps what was picked: a monitor or a window, and a
// monitor's position and size. The portal gives a window no position.
//
// Arm() installs it before libwebrtc opens a session. Expect() starts a new
// answer for the capturer about to be started. Only the Linux build (which
// defines FLUTTER_WEBRTC_PORTAL_GUARD) does anything.
#ifdef FLUTTER_WEBRTC_PORTAL_GUARD
class PortalStreamWatch {
 public:
  static void Arm();
  static void Expect();
  static PortalChoice Choice();
  static std::optional<PortalStreamGeometry> Last();
};
#else
class PortalStreamWatch {
 public:
  static void Arm() {}
  static void Expect() {}
  static PortalChoice Choice() { return PortalChoice::kNotAsked; }
  static std::optional<PortalStreamGeometry> Last() { return std::nullopt; }
};
#endif

}  // namespace flutter_webrtc_plugin

#endif  // FLUTTER_WEBRTC_PORTAL_STREAM_WATCH_H_
