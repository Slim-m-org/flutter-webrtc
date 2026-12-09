#include <cstdint>
#include <vector>

#include "check.h"
#include "application_windows.h"
#include "flutter_app_canvas.h"

namespace {

using flutter_webrtc_plugin::AppCanvas;
using flutter_webrtc_plugin::AppWindowLayer;

// A solid I420 frame whose planes the layer views.
struct Solid {
  Solid(int w, int h, uint8_t y, uint8_t u, uint8_t v)
      : y(static_cast<size_t>(w) * h, y),
        u(static_cast<size_t>((w + 1) / 2) * ((h + 1) / 2), u),
        v(static_cast<size_t>((w + 1) / 2) * ((h + 1) / 2), v),
        w(w),
        h(h) {}

  AppWindowLayer At(int x, int y_pos) const {
    AppWindowLayer layer;
    layer.x = x;
    layer.y = y_pos;
    layer.frame = {w, h, y.data(), w, u.data(), (w + 1) / 2, v.data(),
                   (w + 1) / 2};
    return layer;
  }

  std::vector<uint8_t> y, u, v;
  int w, h;
};

uint8_t LumaAt(const AppCanvas& c, int screen_x, int screen_y) {
  const auto& cv = c.canvas();
  return cv.y[static_cast<size_t>(screen_y - c.origin_y()) * cv.width +
              (screen_x - c.origin_x())];
}

}  // namespace

TEST(AppCanvas_NoLayersIsNothingToPaint) {
  AppCanvas canvas;
  CHECK(!canvas.Compose({}));
  AppWindowLayer empty;
  CHECK(!canvas.Compose({empty}));
}

TEST(AppCanvas_TheCanvasHoldsEveryWindowAndNothingElse) {
  Solid a(100, 60, 200, 100, 100);
  Solid b(40, 40, 50, 100, 100);
  AppCanvas canvas;
  CHECK(canvas.Compose({a.At(300, 200), b.At(500, 260)}));
  CHECK(canvas.origin_x() == 300 && canvas.origin_y() == 200);
  CHECK(canvas.canvas().width == 240 && canvas.canvas().height == 100);
}

TEST(AppCanvas_TheGapBetweenWindowsIsBlackAndTheFrontWindowWins) {
  Solid back(100, 100, 200, 90, 90);
  Solid front(50, 50, 60, 140, 140);
  AppCanvas canvas;
  CHECK(canvas.Compose({back.At(0, 0), front.At(40, 40), back.At(300, 300)}));
  CHECK(LumaAt(canvas, 10, 10) == 200);
  CHECK(LumaAt(canvas, 50, 50) == 60);
  CHECK(LumaAt(canvas, 200, 200) == 16);
  CHECK(LumaAt(canvas, 350, 350) == 200);
}

TEST(AppCanvas_AWindowOnAnOddPixelLandsOnAnEvenOneAndKeepsItsChroma) {
  Solid w(10, 10, 100, 90, 160);
  AppCanvas canvas;
  CHECK(canvas.Compose({w.At(101, 51)}));
  CHECK(canvas.origin_x() == 100 && canvas.origin_y() == 50);
  const auto& cv = canvas.canvas();
  CHECK(cv.width % 2 == 0 && cv.height % 2 == 0);
  CHECK(cv.u[0] == 90 && cv.v[0] == 160);
}

TEST(AppCanvas_AWindowLeftOfTheScreenStillCountsFromWhereItIs) {
  Solid w(100, 100, 120, 128, 128);
  AppCanvas canvas;
  CHECK(canvas.Compose({w.At(-60, -20)}));
  CHECK(canvas.origin_x() == -60 && canvas.origin_y() == -20);
  CHECK(LumaAt(canvas, -60, -20) == 120);
  CHECK(LumaAt(canvas, 39, 79) == 120);
}

// A window parked at the far corner of the desktop must not make a canvas of gigabytes.
TEST(AppCanvas_AWindowParkedFarOffTheDesktopIsLeftOut) {
  Solid parked(100, 100, 30, 128, 128);
  Solid front(200, 100, 200, 128, 128);
  AppCanvas canvas;
  CHECK(canvas.Compose({parked.At(-32000, -32000), front.At(0, 0)}));
  CHECK(canvas.origin_x() == 0 && canvas.origin_y() == 0);
  CHECK(canvas.canvas().width == 200 && canvas.canvas().height == 100);
}

TEST(AppCanvas_TheFrontWindowIsKeptWhenOnlyOneOfTwoFits) {
  Solid back(100, 100, 30, 128, 128);
  Solid front(100, 100, 200, 128, 128);
  AppCanvas canvas;
  CHECK(canvas.Compose({back.At(0, 0), front.At(20000, 0)}));
  CHECK(canvas.origin_x() == 20000);
  CHECK(canvas.canvas().width == 100);
}

TEST(AppCanvas_AWindowTooBigAloneLeavesNothingToPaint) {
  Solid huge(20000, 4, 100, 128, 128);
  AppCanvas canvas;
  CHECK(!canvas.Compose({huge.At(0, 0)}));
}

TEST(AppSourceId_OnlyAnAppPrefixedNumberNamesAnApplication) {
  using flutter_webrtc_plugin::ApplicationPidFromSourceId;
  CHECK(ApplicationPidFromSourceId("app:4242") == 4242);
  CHECK(ApplicationPidFromSourceId("app:") == 0);
  CHECK(ApplicationPidFromSourceId("app:12x") == 0);
  CHECK(ApplicationPidFromSourceId("4242") == 0);
  CHECK(ApplicationPidFromSourceId("0") == 0);
  CHECK(ApplicationPidFromSourceId("") == 0);
}
