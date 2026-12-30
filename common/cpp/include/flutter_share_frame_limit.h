#ifndef FLUTTER_WEBRTC_PLUGIN_FLUTTER_SHARE_FRAME_LIMIT_H_
#define FLUTTER_WEBRTC_PLUGIN_FLUTTER_SHARE_FRAME_LIMIT_H_

#include <functional>
#include <string>
#include <utility>

#include "flutter_frame_fit.h"
#include "flutter_frame_rate_gate.h"
#include "rtc_peerconnection_factory.h"
#include "rtc_video_frame.h"
#include "rtc_video_renderer.h"
#include "rtc_video_source.h"
#include "rtc_video_track.h"

namespace flutter_webrtc_plugin {

using libwebrtc::RTCPeerConnectionFactory;
using libwebrtc::RTCVideoFrame;
using libwebrtc::RTCVideoRenderer;
using libwebrtc::RTCVideoSource;
using libwebrtc::RTCVideoTrack;
using libwebrtc::scoped_refptr;

// Puts a size and a frame rate limit between a screen capturer and the track
// that is published.
//
// libwebrtc's desktop capturer always delivers the screen at its own size and
// has no hook to ask for less, so the frames are scaled here and handed to a
// custom source that the published track reads from. The encoder's own
// adaptation still works on top of it, because that source routes frames
// through libwebrtc's video adapter like a camera does.
//
// The capturer truncates its interval to whole milliseconds and so runs a
// little above the share's rate (see CapturerRate), so the frames above that
// rate are dropped first, before they are scaled or copied.
//
// A frame too small to send, as it came or once fitted (see kMinFrameSide), is
// held back, so viewers keep the last picture. `on_hidden` is told when they begin and when the
// picture is back.
class ShareFrameLimiter
    : public RTCVideoRenderer<scoped_refptr<RTCVideoFrame>> {
 public:
  // A zero side of `size` is unbounded; a `max_fps` of zero or less lets every
  // frame through.
  ShareFrameLimiter(FrameSize size,
                    double max_fps,
                    std::function<void(bool hidden)> on_hidden = nullptr)
      : fitter_(size), gate_(max_fps), on_hidden_(std::move(on_hidden)) {}

  // Reads `capture_track` and returns the track to publish in its place, with
  // `track_id`. Call `Stop` when that track is disposed.
  scoped_refptr<RTCVideoTrack> Start(
      scoped_refptr<RTCPeerConnectionFactory> factory,
      scoped_refptr<RTCVideoTrack> capture_track,
      const std::string& track_id);

  // After this returns no frame is in flight and the capture track, with the
  // capturer behind it, is released.
  void Stop();

  void OnFrame(scoped_refptr<RTCVideoFrame> frame) override;

 private:
  FrameFitter fitter_;
  FrameRateGate gate_;
  std::function<void(bool hidden)> on_hidden_;
  bool hidden_ = false;
  scoped_refptr<RTCVideoTrack> capture_track_;
  scoped_refptr<RTCVideoSource> output_source_;
};

}  // namespace flutter_webrtc_plugin

#endif  // FLUTTER_WEBRTC_PLUGIN_FLUTTER_SHARE_FRAME_LIMIT_H_
