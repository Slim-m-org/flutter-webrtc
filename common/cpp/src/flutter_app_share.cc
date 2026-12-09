#include "flutter_app_share.h"

#include <algorithm>
#include <iterator>

#include "flutter_frame_rate_gate.h"
#include "rtc_mediaconstraints.h"
#include "rtc_peerconnection_factory.h"
#include "rtc_video_frame.h"
#include "rtc_video_source.h"
#include "rtc_video_track.h"

namespace flutter_webrtc_plugin {

using libwebrtc::RTCMediaConstraints;

namespace {

constexpr auto kPollInterval = std::chrono::milliseconds(100);
constexpr auto kLostAfter = std::chrono::seconds(3);
// Opening a window rebuilds the whole window list, so one that cannot be
// captured, such as an untitled popup, is not tried again on every poll.
constexpr auto kRetryOpenAfter = std::chrono::seconds(2);
// A minimised or hidden window can report a placeholder frame of a pixel.
constexpr int kMinFrameSide = 16;
// A window missing from this many polls in a row is closed, so a cloaked one
// is not closed and reopened.
constexpr int kClosedAfterMisses = 2;
// A late compose is not followed at once by the next one: two frames in one
// millisecond carry the same timestamp and the encoder drops the second.
constexpr auto kMinComposeGap = std::chrono::milliseconds(2);

}  // namespace

// One window: its capturer, the track that reads it, and its latest frame.
struct AppShare::Feed : public RTCVideoRenderer<scoped_refptr<RTCVideoFrame>> {
  void OnFrame(scoped_refptr<RTCVideoFrame> frame) override {
    if (!frame.get() || frame->width() < kMinFrameSide ||
        frame->height() < kMinFrameSide) {
      return;
    }
    std::lock_guard<std::mutex> lock(frame_mutex);
    latest = frame;
  }

  scoped_refptr<RTCDesktopCapturer> capturer;
  scoped_refptr<RTCVideoSource> source;
  scoped_refptr<RTCVideoTrack> track;
  std::mutex frame_mutex;
  scoped_refptr<RTCVideoFrame> latest;
  int x = 0;
  int y = 0;
  bool minimized = false;
};

AppShare::AppShare(AppShareHost host, FrameSize size_limit, double fps)
    : host_(std::move(host)),
      fitter_(size_limit),
      output_size_(size_limit),
      fps_(fps) {}

AppShare::~AppShare() {
  Stop();
}

scoped_refptr<RTCVideoTrack> AppShare::Start(
    scoped_refptr<RTCPeerConnectionFactory> factory,
    const std::string& track_id) {
  factory_ = factory;
  output_source_ = factory->CreateCustomVideoSource(
      "screen_capture_output", RTCMediaConstraints::Create());
  scoped_refptr<RTCVideoTrack> output =
      factory->CreateVideoTrack(output_source_, track_id.c_str());
  poll_thread_ = std::thread([this] { PollLoop(); });
  compose_thread_ = std::thread([this] { ComposeLoop(); });
  return output;
}

void AppShare::Stop() {
  if (stopping_.exchange(true)) {
    return;
  }
  if (poll_thread_.joinable()) {
    poll_thread_.join();
  }
  if (compose_thread_.joinable()) {
    compose_thread_.join();
  }
  std::map<std::string, std::shared_ptr<Feed>> feeds;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    feeds.swap(feeds_);
  }
  for (auto& [id, feed] : feeds) {
    // Returns once the capture thread has left OnFrame.
    feed->track->RemoveRenderer(feed.get());
    feed->track = nullptr;
    feed->source = nullptr;
    host_.close_window(std::move(feed->capturer));
  }
  output_source_ = nullptr;
  factory_ = nullptr;
}

void AppShare::PollLoop() {
  auto empty_since = std::chrono::steady_clock::time_point{};
  bool reported = false;
  while (!stopping_) {
    // An exception that leaves a thread body ends the whole process.
    try {
      const std::vector<ApplicationWindow> windows = host_.list_windows();
      if (windows.empty()) {
        const auto now = std::chrono::steady_clock::now();
        if (empty_since == std::chrono::steady_clock::time_point{}) {
          empty_since = now;
        }
        if (!reported && now - empty_since >= kLostAfter) {
          reported = true;
          host_.on_lost();
        }
      } else {
        empty_since = {};
        Reconcile(windows);
      }
    } catch (...) {
    }
    for (auto waited = std::chrono::milliseconds(0);
         waited < kPollInterval && !stopping_;
         waited += std::chrono::milliseconds(10)) {
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
  }
}

void AppShare::Reconcile(const std::vector<ApplicationWindow>& windows) {
  std::map<std::string, std::shared_ptr<Feed>> gone;
  std::vector<ApplicationWindow> opening;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    gone = feeds_;
    back_to_front_.clear();
    for (auto it = windows.rbegin(); it != windows.rend(); ++it) {
      gone.erase(it->id);
      back_to_front_.push_back(it->id);
      auto feed = feeds_.find(it->id);
      if (feed == feeds_.end()) {
        opening.push_back(*it);
      } else {
        feed->second->x = it->x;
        feed->second->y = it->y;
        feed->second->minimized = it->minimized;
      }
    }
    for (auto it = gone.begin(); it != gone.end();) {
      if (++missed_polls_[it->first] < kClosedAfterMisses) {
        it = gone.erase(it);
        continue;
      }
      missed_polls_.erase(it->first);
      feeds_.erase(it->first);
      ++it;
    }
    for (const ApplicationWindow& window : windows) {
      missed_polls_.erase(window.id);
    }
  }
  for (auto& [id, feed] : gone) {
    feed->track->RemoveRenderer(feed.get());
    host_.close_window(std::move(feed->capturer));
  }
  for (auto it = unopened_.begin(); it != unopened_.end();) {
    const bool listed =
        std::any_of(windows.begin(), windows.end(),
                    [&it](const ApplicationWindow& w) { return w.id == it->first; });
    it = listed ? std::next(it) : unopened_.erase(it);
  }
  const auto now = std::chrono::steady_clock::now();
  for (const ApplicationWindow& window : opening) {
    if (window.minimized || stopping_) {
      continue;
    }
    const auto failed = unopened_.find(window.id);
    if (failed != unopened_.end() && now - failed->second < kRetryOpenAfter) {
      continue;
    }
    scoped_refptr<RTCDesktopCapturer> capturer = host_.open_window(window.id);
    if (!capturer.get()) {
      unopened_[window.id] = now;
      continue;
    }
    unopened_.erase(window.id);
    auto feed = std::make_shared<Feed>();
    feed->capturer = capturer;
    feed->x = window.x;
    feed->y = window.y;
    feed->source = factory_->CreateDesktopSource(
        capturer, ("app_window_" + window.id).c_str(),
        RTCMediaConstraints::Create());
    if (feed->source.get()) {
      feed->track = factory_->CreateVideoTrack(
          feed->source, ("app-window-" + window.id).c_str());
    }
    if (!feed->track.get()) {
      unopened_[window.id] = now;
      host_.close_window(std::move(feed->capturer));
      continue;
    }
    feed->track->AddRenderer(feed.get());
    capturer->Start(CapturerRate(fps_));
    std::lock_guard<std::mutex> lock(mutex_);
    feeds_[window.id] = feed;
  }
}

void AppShare::ComposeLoop() {
  const auto interval = std::chrono::microseconds(
      static_cast<int64_t>(1e6 / (std::max)(fps_, 1.0)));
  auto next = std::chrono::steady_clock::now();
  while (!stopping_) {
    // An exception that leaves a thread body ends the whole process.
    try {
      Compose();
    } catch (...) {
    }
    next += interval;
    const auto now = std::chrono::steady_clock::now();
    if (next < now + kMinComposeGap) {
      next = now + kMinComposeGap;
    }
    std::this_thread::sleep_until(next);
  }
}

void AppShare::Compose() {
  std::vector<scoped_refptr<RTCVideoFrame>> frames;
  std::vector<AppWindowLayer> layers;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const std::string& id : back_to_front_) {
      const auto it = feeds_.find(id);
      if (it == feeds_.end() || it->second->minimized) {
        continue;
      }
      scoped_refptr<RTCVideoFrame> frame;
      {
        std::lock_guard<std::mutex> frame_lock(it->second->frame_mutex);
        frame = it->second->latest;
      }
      if (!frame.get()) {
        continue;
      }
      AppWindowLayer layer;
      layer.x = it->second->x;
      layer.y = it->second->y;
      layer.frame = {frame->width(),   frame->height(), frame->DataY(),
                     frame->StrideY(), frame->DataU(),  frame->StrideU(),
                     frame->DataV(),   frame->StrideV()};
      frames.push_back(frame);
      layers.push_back(layer);
    }
  }
  if (!canvas_.Compose(layers) || !output_source_.get()) {
    return;
  }
  const ScaledI420& canvas = canvas_.canvas();
  const I420View view{canvas.width,         canvas.height, canvas.y.data(),
                      canvas.stride_y(),    canvas.u.data(), canvas.stride_uv(),
                      canvas.v.data(),      canvas.stride_uv()};
  const FrameSize size = output_size_.Next({canvas.width, canvas.height},
                                           std::chrono::steady_clock::now());
  const ScaledI420* scaled = fitter_.FitInto(view, size);
  const ScaledI420& out = scaled ? *scaled : canvas;
  output_source_->OnCapturedFrame(RTCVideoFrame::Create(
      out.width, out.height, out.y.data(), out.stride_y(), out.u.data(),
      out.stride_uv(), out.v.data(), out.stride_uv()));
}

}  // namespace flutter_webrtc_plugin
