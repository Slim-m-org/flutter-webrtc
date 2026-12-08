#ifndef FLUTTER_WEBRTC_PLUGIN_FLUTTER_FRAME_RATE_GATE_H_
#define FLUTTER_WEBRTC_PLUGIN_FLUTTER_FRAME_RATE_GATE_H_

#include <cstdint>
#include <optional>

namespace flutter_webrtc_plugin {

// The rate to start libwebrtc's desktop capturer at for a share of `fps`.
//
// The capturer schedules each capture a fixed 1000/rate ms after the last one
// started, so it delivers the rate it is asked for. It truncates that interval
// to whole milliseconds, so it can run a little fast, and a FrameRateGate takes
// the stream back down to `fps`. It treats anything from 60 up as 60.
uint32_t CapturerRate(double fps);

// Lets frames through at no more than a set rate, evenly spread, and drops the
// rest before anything is done with them.
//
// The same schedule as libwebrtc's own frame rate controller: every kept frame
// moves the next due time on by one interval, so a source that runs faster
// than the rate comes out at the rate on average however its frames happen to
// land. One instance serves one stream and one thread.
class FrameRateGate {
 public:
  // A `max_fps` of zero or less lets every frame through.
  explicit FrameRateGate(double max_fps);

  // Whether the frame that arrived at `now_us` goes on.
  bool Admit(int64_t now_us);

 private:
  int64_t interval_us_;
  std::optional<int64_t> next_due_us_;
};

}  // namespace flutter_webrtc_plugin

#endif  // FLUTTER_WEBRTC_PLUGIN_FLUTTER_FRAME_RATE_GATE_H_
