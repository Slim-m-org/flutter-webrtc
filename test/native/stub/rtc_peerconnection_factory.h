#ifndef TEST_STUB_RTC_PEERCONNECTION_FACTORY_H_
#define TEST_STUB_RTC_PEERCONNECTION_FACTORY_H_

#include "rtc_desktop_capturer.h"
#include "rtc_mediaconstraints.h"
#include "rtc_types.h"
#include "rtc_video_source.h"
#include "rtc_video_track.h"

// Just the video sources and tracks, so the native tests build without
// downloading libwebrtc.
namespace libwebrtc {
class RTCPeerConnectionFactory {
 public:
  virtual ~RTCPeerConnectionFactory() = default;
  virtual scoped_refptr<RTCVideoSource> CreateCustomVideoSource(
      string video_source_label,
      scoped_refptr<RTCMediaConstraints> constraints) = 0;
  virtual scoped_refptr<RTCVideoSource> CreateDesktopSource(
      scoped_refptr<RTCDesktopCapturer> capturer,
      const string video_source_label,
      scoped_refptr<RTCMediaConstraints> constraints) = 0;
  virtual scoped_refptr<RTCVideoTrack> CreateVideoTrack(
      scoped_refptr<RTCVideoSource> source,
      const string track_id) = 0;
};
}  // namespace libwebrtc

#endif  // TEST_STUB_RTC_PEERCONNECTION_FACTORY_H_
