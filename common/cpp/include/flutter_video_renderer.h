#ifndef FLUTTER_WEBRTC_RTC_VIDEO_RENDERER_HXX
#define FLUTTER_WEBRTC_RTC_VIDEO_RENDERER_HXX

#include "flutter_common.h"
#include "flutter_webrtc_base.h"

#include "rtc_video_frame.h"
#include "rtc_video_renderer.h"
#include "trailing_throttle.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>

namespace flutter_webrtc_plugin {

using namespace libwebrtc;

class FlutterVideoRenderer
    : public RTCVideoRenderer<scoped_refptr<RTCVideoFrame>>,
      public RefCountInterface {
 public:
  FlutterVideoRenderer() = default;
  ~FlutterVideoRenderer();

  void initialize(TextureRegistrar* registrar,
                  BinaryMessenger* messenger,
                  TaskRunner* task_runner,
                  std::unique_ptr<flutter::TextureVariant> texture,
                  int64_t texture_id);

  virtual const FlutterDesktopPixelBuffer* CopyPixelBuffer(size_t width,
                                                           size_t height) const;

  virtual void OnFrame(scoped_refptr<RTCVideoFrame> frame) override;

  void SetVideoTrack(scoped_refptr<RTCVideoTrack> track);

  // Lets go of the track, the throttle and the Dart side, for a renderer that
  // the raster thread can still copy from. It takes no track afterwards.
  void Detach();

  int64_t texture_id() { return texture_id_; }

  bool CheckMediaStream(std::string mediaId);

  bool CheckVideoTrack(std::string mediaId);

  // Frames closer together than this are published to the engine once per
  // interval, the newest one last; zero publishes every frame.
  void SetMinFrameInterval(std::chrono::microseconds interval);

  std::string media_stream_id;

 private:
  struct FrameSize {
    size_t width;
    size_t height;
  };
  FrameSize last_frame_size_ = {0, 0};
  bool first_frame_rendered = false;
  TextureRegistrar* registrar_ = nullptr;
  std::unique_ptr<EventChannelProxy> event_channel_;
  int64_t texture_id_ = -1;
  scoped_refptr<RTCVideoTrack> track_ = nullptr;
  scoped_refptr<RTCVideoFrame> frame_;
  std::unique_ptr<flutter::TextureVariant> texture_;
  std::shared_ptr<FlutterDesktopPixelBuffer> pixel_buffer_;
  mutable std::shared_ptr<uint8_t[]> rgb_buffer_;
  mutable size_t rgb_capacity_ = 0;
  // Guards `frame_` and `pixel_buffer_`, and is never held across a conversion.
  mutable std::mutex mutex_;
  // Serializes conversions, which own `rgb_buffer_`.
  mutable std::mutex convert_mutex_;
  RTCVideoFrame::VideoRotation rotation_ = RTCVideoFrame::kVideoRotation_0;
  // Last member: it is destroyed first, so no publish outlives the fields above.
  std::unique_ptr<TrailingThrottle> throttle_;
};

enum class SetSrcObjectStatus { kOk, kUnknownTexture, kTrackNotFound };

class FlutterVideoRendererManager {
 public:
  FlutterVideoRendererManager(FlutterWebRTCBase* base);

  void CreateVideoRendererTexture(std::unique_ptr<MethodResultProxy> result);

  SetSrcObjectStatus VideoRendererSetSrcObject(int64_t texture_id,
                                               const std::string& stream_id,
                                               const std::string& owner_tag,
                                               const std::string& track_id);

  void ApplyPreviewRate(FlutterVideoRenderer* renderer,
                        scoped_refptr<RTCVideoTrack> track);

  // Points every renderer showing `stream_id` at `track`.
  void AttachVideoTrackToStreamRenderers(const std::string& stream_id,
                                         scoped_refptr<RTCVideoTrack> track);

  // Stops every renderer showing `track_id` of `stream_id`.
  void DetachVideoTrackFromStreamRenderers(const std::string& stream_id,
                                           const std::string& track_id);

  void VideoRendererDispose(int64_t texture_id,
                            std::unique_ptr<MethodResultProxy> result);

 private:
  FlutterWebRTCBase* base_;
  std::map<int64_t, scoped_refptr<FlutterVideoRenderer>> renderers_;
};

}  // namespace flutter_webrtc_plugin

#endif  // !FLUTTER_WEBRTC_RTC_VIDEO_RENDERER_HXX