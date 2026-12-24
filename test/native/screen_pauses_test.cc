#include "check.h"
#include "screen_pauses.h"

namespace {

using flutter_webrtc_plugin::ScreenPauses;

const int kCapturer = 0;

TEST(ScreenPauses_BeginningIsNoResume) {
  ScreenPauses pauses;
  pauses.Add(&kCapturer);
  CHECK(!pauses.OnStarted(&kCapturer));
  CHECK(pauses.OnPaused(&kCapturer));
  CHECK(!pauses.OnPaused(&kCapturer));
  CHECK(pauses.OnStarted(&kCapturer));
  CHECK(!pauses.OnStarted(&kCapturer));
}

TEST(ScreenPauses_PauseThatOvertakesTheBeginningLasts) {
  ScreenPauses pauses;
  pauses.Add(&kCapturer);
  CHECK(pauses.OnPaused(&kCapturer));
  CHECK(!pauses.OnStarted(&kCapturer));
  CHECK(pauses.OnStarted(&kCapturer));
}

TEST(ScreenPauses_PictureBeforeALateBeginningIsOneResume) {
  ScreenPauses pauses;
  pauses.Add(&kCapturer);
  int paused = 0;
  int resumed = 0;
  paused += pauses.OnPaused(&kCapturer);
  resumed += pauses.OnStarted(&kCapturer);  // The picture.
  resumed += pauses.OnStarted(&kCapturer);  // The beginning.
  CHECK(paused == 1);
  CHECK(resumed == 1);
}

TEST(ScreenPauses_CapturerAddedAgainBeginsAnew) {
  ScreenPauses pauses;
  pauses.Add(&kCapturer);
  CHECK(!pauses.OnStarted(&kCapturer));
  CHECK(pauses.OnPaused(&kCapturer));
  pauses.Remove(&kCapturer);
  CHECK(!pauses.OnStarted(&kCapturer));
  CHECK(!pauses.OnPaused(&kCapturer));
  pauses.Add(&kCapturer);
  CHECK(pauses.OnPaused(&kCapturer));
  CHECK(!pauses.OnStarted(&kCapturer));
  CHECK(pauses.OnStarted(&kCapturer));
}

}  // namespace
