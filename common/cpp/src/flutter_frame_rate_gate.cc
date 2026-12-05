#include "flutter_frame_rate_gate.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace flutter_webrtc_plugin {

namespace {

// libwebrtc's desktop capturer treats every rate from 60 up as 60.
constexpr double kCapturerMaxRate = 60.0;

}  // namespace

uint32_t PacedCaptureRate(double fps) {
  if (!(fps > 0.0)) {
    return static_cast<uint32_t>(kCapturerMaxRate);
  }
  return static_cast<uint32_t>(
      std::clamp(std::ceil(fps * 2.0), 1.0, kCapturerMaxRate));
}

FrameRateGate::FrameRateGate(double max_fps)
    : interval_us_(max_fps > 0.0 ? static_cast<int64_t>(1e6 / max_fps) : 0) {}

bool FrameRateGate::Admit(int64_t now_us) {
  if (interval_us_ <= 0) {
    return true;
  }
  if (next_due_us_) {
    const int64_t until_due = *next_due_us_ - now_us;
    if (std::abs(until_due) < 2 * interval_us_) {
      if (until_due > 0) {
        return false;
      }
      *next_due_us_ += interval_us_;
      return true;
    }
  }
  // The first frame, or one after a gap or a clock jump, restarts the schedule
  // half an interval out, which is the slack that absorbs arrival jitter.
  next_due_us_ = now_us + interval_us_ / 2;
  return true;
}

}  // namespace flutter_webrtc_plugin
