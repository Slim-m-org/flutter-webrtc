#ifndef TEST_STUB_RTC_VIDEO_TRACK_H_
#define TEST_STUB_RTC_VIDEO_TRACK_H_

#include "rtc_types.h"
#include "rtc_video_frame.h"
#include "rtc_video_renderer.h"

// Just the renderers, so the native tests build without downloading libwebrtc.
namespace libwebrtc {
class RTCVideoTrack {
 public:
  virtual ~RTCVideoTrack() = default;
  virtual void AddRenderer(
      RTCVideoRenderer<scoped_refptr<RTCVideoFrame>>* renderer) = 0;
  virtual void RemoveRenderer(
      RTCVideoRenderer<scoped_refptr<RTCVideoFrame>>* renderer) = 0;
};
}  // namespace libwebrtc

#endif  // TEST_STUB_RTC_VIDEO_TRACK_H_
