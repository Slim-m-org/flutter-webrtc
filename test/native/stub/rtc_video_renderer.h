#ifndef TEST_STUB_RTC_VIDEO_RENDERER_H_
#define TEST_STUB_RTC_VIDEO_RENDERER_H_

// The frame sink, so the native tests build without downloading libwebrtc.
namespace libwebrtc {
template <typename VideoFrameT>
class RTCVideoRenderer {
 public:
  virtual ~RTCVideoRenderer() = default;
  virtual void OnFrame(VideoFrameT frame) = 0;
};
}  // namespace libwebrtc

#endif  // TEST_STUB_RTC_VIDEO_RENDERER_H_
