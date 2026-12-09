#include "flutter_app_output_size.h"

#include <algorithm>

namespace flutter_webrtc_plugin {

namespace {

int EvenAtLeast(int minimum, int side) {
  return (std::max)(minimum, side & ~1);
}

}  // namespace

FrameSize AppOutputSize::Next(FrameSize canvas, Clock::time_point now) {
  FrameSize target = FitWithin(canvas, limit_);
  target = {EvenAtLeast(kAppOutputMinWidth, target.width),
            EvenAtLeast(kAppOutputMinHeight, target.height)};
  if (current_.width == 0) {
    current_ = target;
    pending_ = target;
    return current_;
  }
  if (target == current_) {
    pending_ = target;
    return current_;
  }
  if (!(target == pending_)) {
    pending_ = target;
    pending_since_ = now;
    return current_;
  }
  if (now - pending_since_ >= kAppOutputSettle) {
    current_ = target;
  }
  return current_;
}

}  // namespace flutter_webrtc_plugin
