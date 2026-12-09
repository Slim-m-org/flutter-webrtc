#ifndef TEST_STUB_RTC_DESKTOP_CAPTURER_H_
#define TEST_STUB_RTC_DESKTOP_CAPTURER_H_

#include <cstdint>

#include "rtc_types.h"

// Just Start and Stop, so the native tests build without downloading libwebrtc.
namespace libwebrtc {
class RTCDesktopCapturer {
 public:
  enum CaptureState { CS_RUNNING, CS_STOPPED, CS_FAILED };
  virtual ~RTCDesktopCapturer() = default;
  virtual CaptureState Start(uint32_t fps) = 0;
  virtual void Stop() = 0;
};
}  // namespace libwebrtc

#endif  // TEST_STUB_RTC_DESKTOP_CAPTURER_H_
