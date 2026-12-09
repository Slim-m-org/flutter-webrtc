#ifndef FLUTTER_WEBRTC_PLUGIN_FLUTTER_APP_OUTPUT_SIZE_H_
#define FLUTTER_WEBRTC_PLUGIN_FLUTTER_APP_OUTPUT_SIZE_H_

#include <chrono>

#include "flutter_frame_fit.h"

namespace flutter_webrtc_plugin {

// How long the canvas must keep one size before the output follows it.
constexpr std::chrono::milliseconds kAppOutputSettle(1000);

// The smallest output frame. A share whose only visible window is a popup
// would otherwise hand the encoder a frame of a few pixels, and its half size
// simulcast layer falls below what hardware H.264 encoders accept.
constexpr int kAppOutputMinWidth = 320;
constexpr int kAppOutputMinHeight = 180;

// Picks the size of the frames an application share sends. The canvas changes
// size whenever a window moves, resizes, opens or closes, and every new size
// restarts the video encoder, so the output holds its size until the canvas has
// stopped changing. One instance serves one stream and one thread.
class AppOutputSize {
 public:
  using Clock = std::chrono::steady_clock;

  explicit AppOutputSize(FrameSize limit) : limit_(limit) {}

  // The size to send a canvas of `canvas` at, at time `now`. The first canvas
  // is adopted at once, a later one once it has stayed the same for the settle
  // period. Sides are even, at least the minimum, and within the limit.
  FrameSize Next(FrameSize canvas, Clock::time_point now);

  // The size last returned, or zero before the first call.
  FrameSize current() const { return current_; }

 private:
  FrameSize limit_;
  FrameSize current_;
  FrameSize pending_;
  Clock::time_point pending_since_;
};

}  // namespace flutter_webrtc_plugin

#endif  // FLUTTER_WEBRTC_PLUGIN_FLUTTER_APP_OUTPUT_SIZE_H_
