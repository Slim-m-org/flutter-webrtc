#ifndef FLUTTER_WEBRTC_PLUGIN_FLUTTER_APP_SHARE_H_
#define FLUTTER_WEBRTC_PLUGIN_FLUTTER_APP_SHARE_H_

#include <atomic>
#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "application_windows.h"
#include "flutter_app_canvas.h"
#include "flutter_app_output_size.h"
#include "flutter_frame_fit.h"
#include "rtc_desktop_capturer.h"
#include "rtc_peerconnection_factory.h"
#include "rtc_video_frame.h"
#include "rtc_video_renderer.h"
#include "rtc_video_source.h"
#include "rtc_video_track.h"

namespace flutter_webrtc_plugin {

using libwebrtc::RTCDesktopCapturer;
using libwebrtc::RTCPeerConnectionFactory;
using libwebrtc::RTCVideoFrame;
using libwebrtc::RTCVideoRenderer;
using libwebrtc::RTCVideoSource;
using libwebrtc::RTCVideoTrack;
using libwebrtc::scoped_refptr;

// What an AppShare needs from the plugin around it.
struct AppShareHost {
  // The windows of the application now, the one in front first.
  std::function<std::vector<ApplicationWindow>()> list_windows;

  // A capturer for the window `id`, already registered so its teardown follows
  // the rules of every other capturer, or null when the window is gone.
  std::function<scoped_refptr<RTCDesktopCapturer>(const std::string& id)>
      open_window;

  // Stops `capturer` and hands its last reference to the thread that may drop it.
  std::function<void(scoped_refptr<RTCDesktopCapturer> capturer)> close_window;

  // The application has no window left.
  std::function<void()> on_lost;
};

// A share of one application: every window it has, painted where it sits on
// the screen, on a canvas that follows the windows as they move, open and close.
class AppShare {
 public:
  AppShare(AppShareHost host, FrameSize size_limit, double fps);
  ~AppShare();

  // Returns the track to publish, with `track_id`. `Stop` ends the share.
  scoped_refptr<RTCVideoTrack> Start(
      scoped_refptr<RTCPeerConnectionFactory> factory,
      const std::string& track_id);

  // After this returns no frame is in flight and every window capturer is closed.
  // It joins the poll thread, which may be listing windows, and listing this
  // process's windows waits on the platform thread: never call it there.
  void Stop();

 private:
  struct Feed;

  void PollLoop();
  void ComposeLoop();
  void Reconcile(const std::vector<ApplicationWindow>& windows);
  void Compose();

  AppShareHost host_;
  FrameFitter fitter_;
  // Compose thread only, as is canvas_.
  AppOutputSize output_size_;
  const double fps_;
  scoped_refptr<RTCPeerConnectionFactory> factory_;
  scoped_refptr<RTCVideoSource> output_source_;

  std::mutex mutex_;
  std::map<std::string, std::shared_ptr<Feed>> feeds_;
  // Window ids from the one at the back to the one in front.
  std::vector<std::string> back_to_front_;

  // The windows that could not be opened, with when that was. Poll thread only.
  std::map<std::string, std::chrono::steady_clock::time_point> unopened_;

  // For each listed-then-missing window, how many polls in a row it was absent.
  // Poll thread only.
  std::map<std::string, int> missed_polls_;

  AppCanvas canvas_;
  std::atomic<bool> stopping_{false};
  std::thread poll_thread_;
  std::thread compose_thread_;
};

}  // namespace flutter_webrtc_plugin

#endif  // FLUTTER_WEBRTC_PLUGIN_FLUTTER_APP_SHARE_H_
