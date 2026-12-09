#ifndef TEST_STUB_RTC_VIDEO_SOURCE_H_
#define TEST_STUB_RTC_VIDEO_SOURCE_H_

#include "rtc_types.h"
#include "rtc_video_frame.h"

// Just OnCapturedFrame, so the native tests build without downloading
// libwebrtc.
namespace libwebrtc {
class RTCVideoSource {
 public:
  virtual ~RTCVideoSource() = default;
  virtual void OnCapturedFrame(scoped_refptr<RTCVideoFrame> frame) = 0;
};
}  // namespace libwebrtc

#endif  // TEST_STUB_RTC_VIDEO_SOURCE_H_
