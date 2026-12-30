#include "flutter_share_frame_limit.h"

#include <chrono>

#include "rtc_mediaconstraints.h"

namespace flutter_webrtc_plugin {

scoped_refptr<RTCVideoTrack> ShareFrameLimiter::Start(
    scoped_refptr<RTCPeerConnectionFactory> factory,
    scoped_refptr<RTCVideoTrack> capture_track,
    const std::string& track_id) {
  capture_track_ = capture_track;
  output_source_ = factory->CreateCustomVideoSource(
      "screen_capture_output", libwebrtc::RTCMediaConstraints::Create());
  scoped_refptr<RTCVideoTrack> output =
      factory->CreateVideoTrack(output_source_, track_id.c_str());
  capture_track_->AddRenderer(this);
  return output;
}

void ShareFrameLimiter::Stop() {
  if (capture_track_.get()) {
    // Returns once the capture thread has left OnFrame.
    capture_track_->RemoveRenderer(this);
  }
  on_hidden_ = nullptr;
  capture_track_ = nullptr;
  output_source_ = nullptr;
}

void ShareFrameLimiter::OnFrame(scoped_refptr<RTCVideoFrame> frame) {
  // The source is asked first, since fitting a side of 0 would divide by it.
  bool hidden = IsTooSmallToSend(frame->width(), frame->height());
  if (!hidden) {
    const FrameSize sent = fitter_.SizeFor({frame->width(), frame->height()});
    hidden = IsTooSmallToSend(sent.width, sent.height);
  }
  if (on_hidden_ && hidden != hidden_) {
    hidden_ = hidden;
    on_hidden_(hidden);
  }
  if (hidden) {
    return;
  }
  const auto now = std::chrono::steady_clock::now().time_since_epoch();
  if (!gate_.Admit(
          std::chrono::duration_cast<std::chrono::microseconds>(now).count())) {
    return;
  }
  const I420View in{frame->width(),   frame->height(), frame->DataY(),
                    frame->StrideY(), frame->DataU(),  frame->StrideU(),
                    frame->DataV(),   frame->StrideV()};
  const ScaledI420* scaled = fitter_.Fit(in);
  if (!scaled) {
    output_source_->OnCapturedFrame(frame);
    return;
  }
  output_source_->OnCapturedFrame(RTCVideoFrame::Create(
      scaled->width, scaled->height, scaled->y.data(), scaled->stride_y(),
      scaled->u.data(), scaled->stride_uv(), scaled->v.data(),
      scaled->stride_uv()));
}

}  // namespace flutter_webrtc_plugin
