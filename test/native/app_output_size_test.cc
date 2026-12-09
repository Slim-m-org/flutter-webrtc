#include "check.h"
#include "flutter_app_output_size.h"

namespace {

using flutter_webrtc_plugin::AppOutputSize;
using flutter_webrtc_plugin::FrameSize;
using flutter_webrtc_plugin::kAppOutputMinHeight;
using flutter_webrtc_plugin::kAppOutputMinWidth;
using flutter_webrtc_plugin::kAppOutputSettle;
using Clock = AppOutputSize::Clock;

Clock::time_point At(int ms) {
  return Clock::time_point{} + std::chrono::milliseconds(ms);
}

TEST(AppOutputSize_TheFirstSizeIsAdoptedAtOnce) {
  AppOutputSize size({0, 0});
  CHECK(size.Next({800, 600}, At(0)) == (FrameSize{800, 600}));
}

TEST(AppOutputSize_AChangeIsHeldUntilTheCanvasHasSettled) {
  AppOutputSize size({0, 0});
  size.Next({800, 600}, At(0));
  CHECK(size.Next({1000, 700}, At(100)) == (FrameSize{800, 600}));
  CHECK(size.Next({1000, 700}, At(900)) == (FrameSize{800, 600}));
  CHECK(size.Next({1000, 700}, At(100 + 999)) == (FrameSize{800, 600}));
  CHECK(size.Next({1000, 700}, At(100 + 1000)) == (FrameSize{1000, 700}));
}

TEST(AppOutputSize_ADragLongerThanTheSettlePeriodNeverAdoptsASize) {
  AppOutputSize size({0, 0});
  size.Next({800, 600}, At(0));
  for (int ms = 100; ms <= 10000; ms += 33) {
    const FrameSize held = size.Next({800 + ms / 10 * 2, 600}, At(ms));
    CHECK(held == (FrameSize{800, 600}));
  }
}

TEST(AppOutputSize_SettlingAdoptsExactlyOnce) {
  AppOutputSize size({0, 0});
  size.Next({800, 600}, At(0));
  int changes = 0;
  FrameSize last{800, 600};
  for (int ms = 100; ms < 6000; ms += 33) {
    const int width = ms < 2000 ? 800 + ms / 10 * 2 : 1200;
    const FrameSize out = size.Next({width, 600}, At(ms));
    if (!(out == last)) {
      ++changes;
      last = out;
    }
  }
  CHECK(changes == 1);
  CHECK(last == (FrameSize{1200, 600}));
}

TEST(AppOutputSize_ACanvasThatReturnsToTheOutputSizeCancelsTheChange) {
  AppOutputSize size({0, 0});
  size.Next({800, 600}, At(0));
  size.Next({900, 600}, At(100));
  size.Next({800, 600}, At(600));
  CHECK(size.Next({900, 600}, At(1100)) == (FrameSize{800, 600}));
  CHECK(size.Next({900, 600}, At(2100)) == (FrameSize{900, 600}));
}

TEST(AppOutputSize_SidesAreEvenAndNeverBelowTheMinimum) {
  AppOutputSize size({0, 0});
  CHECK(size.Next({801, 601}, At(0)) == (FrameSize{800, 600}));
  AppOutputSize tiny({0, 0});
  CHECK(tiny.Next({2, 4}, At(0)) ==
        (FrameSize{kAppOutputMinWidth, kAppOutputMinHeight}));
  AppOutputSize popup({0, 0});
  CHECK(popup.Next({121, 31}, At(0)) ==
        (FrameSize{kAppOutputMinWidth, kAppOutputMinHeight}));
  AppOutputSize narrow({0, 0});
  CHECK(narrow.Next({200, 901}, At(0)) ==
        (FrameSize{kAppOutputMinWidth, 900}));
}

TEST(AppOutputSize_TheLimitStillApplies) {
  AppOutputSize size({1920, 1080});
  CHECK(size.Next({3840, 2160}, At(0)) == (FrameSize{1920, 1080}));
  // A canvas the limit shrinks to the same size is no change.
  CHECK(size.Next({3842, 2161}, At(100)) == (FrameSize{1920, 1080}));
  CHECK(size.Next({3842, 2161}, At(5000)) == (FrameSize{1920, 1080}));
  CHECK(size.Next({7680, 2160}, At(5100)) == (FrameSize{1920, 1080}));
  CHECK(size.Next({7680, 2160}, At(5100 + kAppOutputSettle.count())) ==
        (FrameSize{1920, 540}));
}

}  // namespace
