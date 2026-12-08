#include "flutter_app_canvas.h"

#include <algorithm>
#include <cstring>

namespace flutter_webrtc_plugin {

namespace {

// Black in the limited range libwebrtc's I420 uses.
constexpr uint8_t kBlackY = 16;
constexpr uint8_t kNeutralChroma = 128;

// Chroma is half the size, so a layer starts on an even sample.
int Even(int value) { return value & ~1; }

int FloorToEven(int value) { return value - (value & 1); }

void Blit(const uint8_t* src,
          int src_stride,
          int src_w,
          int src_h,
          int dst_x,
          int dst_y,
          uint8_t* dst,
          int dst_stride,
          int dst_w,
          int dst_h) {
  const int from_x = (std::max)(0, -dst_x);
  const int from_y = (std::max)(0, -dst_y);
  const int to_x = (std::min)(src_w, dst_w - dst_x);
  const int to_y = (std::min)(src_h, dst_h - dst_y);
  if (to_x <= from_x) {
    return;
  }
  for (int row = from_y; row < to_y; ++row) {
    std::memcpy(dst + static_cast<size_t>(dst_y + row) * dst_stride + dst_x +
                    from_x,
                src + static_cast<size_t>(row) * src_stride + from_x,
                static_cast<size_t>(to_x - from_x));
  }
}

}  // namespace

bool AppCanvas::Compose(const std::vector<AppWindowLayer>& layers) {
  bool any = false;
  int left = 0, top = 0, right = 0, bottom = 0;
  for (const AppWindowLayer& layer : layers) {
    if (layer.frame.width <= 0 || layer.frame.height <= 0 || !layer.frame.y) {
      continue;
    }
    const int x = Even(layer.x);
    const int y = Even(layer.y);
    left = any ? (std::min)(left, x) : x;
    top = any ? (std::min)(top, y) : y;
    right = any ? (std::max)(right, x + layer.frame.width) : x + layer.frame.width;
    bottom =
        any ? (std::max)(bottom, y + layer.frame.height) : y + layer.frame.height;
    any = true;
  }
  if (!any) {
    return false;
  }
  origin_x_ = left;
  origin_y_ = top;
  const int width = FloorToEven(right - left + 1);
  const int height = FloorToEven(bottom - top + 1);
  canvas_.width = width;
  canvas_.height = height;
  const size_t chroma = static_cast<size_t>(canvas_.stride_uv()) * (height / 2);
  canvas_.y.assign(static_cast<size_t>(width) * height, kBlackY);
  canvas_.u.assign(chroma, kNeutralChroma);
  canvas_.v.assign(chroma, kNeutralChroma);
  for (const AppWindowLayer& layer : layers) {
    const I420View& f = layer.frame;
    if (f.width <= 0 || f.height <= 0 || !f.y) {
      continue;
    }
    const int x = Even(layer.x) - left;
    const int y = Even(layer.y) - top;
    Blit(f.y, f.stride_y, f.width, f.height, x, y, canvas_.y.data(),
         canvas_.stride_y(), width, height);
    Blit(f.u, f.stride_u, (f.width + 1) / 2, (f.height + 1) / 2, x / 2, y / 2,
         canvas_.u.data(), canvas_.stride_uv(), canvas_.stride_uv(),
         height / 2);
    Blit(f.v, f.stride_v, (f.width + 1) / 2, (f.height + 1) / 2, x / 2, y / 2,
         canvas_.v.data(), canvas_.stride_uv(), canvas_.stride_uv(),
         height / 2);
  }
  return true;
}

}  // namespace flutter_webrtc_plugin
