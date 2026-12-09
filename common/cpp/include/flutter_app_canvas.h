#ifndef FLUTTER_WEBRTC_PLUGIN_FLUTTER_APP_CANVAS_H_
#define FLUTTER_WEBRTC_PLUGIN_FLUTTER_APP_CANVAS_H_

#include <vector>

#include "flutter_frame_fit.h"

namespace flutter_webrtc_plugin {

// One window of a shared application: where its top left corner is on the
// screen, and its latest captured frame.
struct AppWindowLayer {
  int x = 0;
  int y = 0;
  I420View frame;
};

// Paints the windows of one application where they sit on the screen, on a
// canvas that is just big enough to hold them all, so a share of an application
// shows every window it has and nothing of the desktop behind them.
class AppCanvas {
 public:
  // Layers run from the one at the back to the one in front. Returns false when
  // there is nothing to paint. The canvas stays valid until the next call.
  bool Compose(const std::vector<AppWindowLayer>& layers);

  const ScaledI420& canvas() const { return canvas_; }

  // The screen position of the canvas's top left corner after `Compose`.
  int origin_x() const { return origin_x_; }
  int origin_y() const { return origin_y_; }

 private:
  ScaledI420 canvas_;
  int origin_x_ = 0;
  int origin_y_ = 0;
};

}  // namespace flutter_webrtc_plugin

#endif  // FLUTTER_WEBRTC_PLUGIN_FLUTTER_APP_CANVAS_H_
