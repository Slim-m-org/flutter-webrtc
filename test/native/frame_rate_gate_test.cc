#include <cstdint>
#include <vector>

#include "check.h"
#include "flutter_frame_rate_gate.h"

namespace {

using flutter_webrtc_plugin::FrameRateGate;
using flutter_webrtc_plugin::CapturerRate;

// Frames kept out of `seconds` of arrivals spaced by `periods_us` in turn.
int KeptOver(FrameRateGate& gate,
             double seconds,
             const std::vector<int64_t>& periods_us) {
  int kept = 0;
  int64_t now = 1000000;
  const int64_t end = now + static_cast<int64_t>(seconds * 1e6);
  for (size_t i = 0; now < end; ++i) {
    kept += gate.Admit(now) ? 1 : 0;
    now += periods_us[i % periods_us.size()];
  }
  return kept;
}

}  // namespace

TEST(RateGate_TheCapturerIsAskedForTheRateUpTo60) {
  CHECK(CapturerRate(15) == 15);
  CHECK(CapturerRate(30) == 30);
  CHECK(CapturerRate(60) == 60);
  CHECK(CapturerRate(144) == 60);
  CHECK(CapturerRate(24.5) == 25);
  CHECK(CapturerRate(0.2) == 1);
  CHECK(CapturerRate(0) == 60);
  CHECK(CapturerRate(-5) == 60);
}

// A capturer asked for 60 truncates its 16.7 ms interval to 16 ms.
TEST(RateGate_AFasterCaptureComesOutAtTheRate) {
  for (int64_t work_us : {0, 3000, 9000, 14000}) {
    FrameRateGate gate(30);
    const int kept = KeptOver(gate, 10, {16000 + work_us});
    CHECK(kept >= 299 && kept <= 301);
  }
}

// The capturer asked for 30 or 60 waits 33 or 16 ms, a little under the share's interval.
TEST(RateGate_ACapturerAskedForTheRateComesOutAtTheRate) {
  FrameRateGate at30(30);
  const int kept30 = KeptOver(at30, 10, {33000});
  CHECK(kept30 >= 299 && kept30 <= 301);
  FrameRateGate at60(60);
  const int kept60 = KeptOver(at60, 10, {16000});
  CHECK(kept60 >= 599 && kept60 <= 601);
}

TEST(RateGate_JitteryArrivalsStillAverageTheRate) {
  FrameRateGate gate(30);
  const int kept = KeptOver(gate, 10, {17000, 26000, 19000, 31000, 16500});
  CHECK(kept >= 299 && kept <= 301);
}

TEST(RateGate_ASlowerCaptureKeepsEveryFrame) {
  FrameRateGate gate(60);
  const int kept = KeptOver(gate, 10, {30000});
  CHECK(kept == 334);
}

TEST(RateGate_KeptFramesAreEvenlySpread) {
  FrameRateGate gate(30);
  int64_t last = -1;
  int64_t shortest = INT64_MAX;
  for (int64_t now = 0; now < 2000000; now += 20000) {
    if (gate.Admit(now)) {
      if (last >= 0 && now - last < shortest) {
        shortest = now - last;
      }
      last = now;
    }
  }
  CHECK(shortest >= 20000);
  CHECK(shortest <= 40000);
}

TEST(RateGate_AGapRestartsTheScheduleInsteadOfBursting) {
  FrameRateGate gate(30);
  KeptOver(gate, 1, {16000});
  int64_t now = 60000000;
  int burst = 0;
  for (int i = 0; i < 4; ++i, now += 16000) {
    burst += gate.Admit(now) ? 1 : 0;
  }
  CHECK(burst == 2);
}

TEST(RateGate_NoRateLetsEveryFrameThrough) {
  FrameRateGate gate(0);
  CHECK(KeptOver(gate, 1, {1000}) == 1000);
}
