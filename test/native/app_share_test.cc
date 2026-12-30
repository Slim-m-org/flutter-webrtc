#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <thread>
#include <vector>

#include "check.h"
#include "flutter_app_share.h"
#include "flutter_share_frame_limit.h"
#include "rtc_mediaconstraints.h"

namespace libwebrtc {

scoped_refptr<RTCMediaConstraints> RTCMediaConstraints::Create() {
  return std::make_shared<RTCMediaConstraints>();
}

// A frame that has a size and flat planes, which is all the share reads.
class SizedFrame : public RTCVideoFrame {
 public:
  SizedFrame(int w, int h)
      : w_(w), h_(h), y_(static_cast<size_t>(w) * h, 100),
        c_(static_cast<size_t>((w + 1) / 2) * ((h + 1) / 2), 128) {}
  int width() const override { return w_; }
  int height() const override { return h_; }
  const uint8_t* DataY() const override { return y_.data(); }
  const uint8_t* DataU() const override { return c_.data(); }
  const uint8_t* DataV() const override { return c_.data(); }
  int StrideY() const override { return w_; }
  int StrideU() const override { return (w_ + 1) / 2; }
  int StrideV() const override { return (w_ + 1) / 2; }

 private:
  int w_, h_;
  std::vector<uint8_t> y_, c_;
};

scoped_refptr<RTCVideoFrame> RTCVideoFrame::Create(int w, int h, const uint8_t*,
                                                   int, const uint8_t*, int,
                                                   const uint8_t*, int) {
  return std::make_shared<SizedFrame>(w, h);
}

}  // namespace libwebrtc

namespace {

using flutter_webrtc_plugin::AppShare;
using flutter_webrtc_plugin::AppShareHost;
using flutter_webrtc_plugin::ApplicationWindow;
using flutter_webrtc_plugin::FrameSize;
using libwebrtc::RTCDesktopCapturer;
using libwebrtc::RTCMediaConstraints;
using libwebrtc::RTCPeerConnectionFactory;
using libwebrtc::RTCVideoFrame;
using libwebrtc::SizedFrame;
using libwebrtc::RTCVideoRenderer;
using libwebrtc::RTCVideoSource;
using libwebrtc::RTCVideoTrack;
using libwebrtc::scoped_refptr;

class FakeCapturer : public RTCDesktopCapturer {
 public:
  CaptureState Start(uint32_t) override { return CS_RUNNING; }
  void Stop() override {}
};

using Renderer = RTCVideoRenderer<scoped_refptr<RTCVideoFrame>>;

// Records the size of every frame the share sends.
class FakeSource : public RTCVideoSource {
 public:
  void OnCapturedFrame(scoped_refptr<RTCVideoFrame> frame) override {
    std::lock_guard<std::mutex> lock(mutex);
    sizes.push_back(FrameSize{frame->width(), frame->height()});
  }

  std::vector<FrameSize> Sizes() {
    std::lock_guard<std::mutex> lock(mutex);
    return sizes;
  }

  std::mutex mutex;
  std::vector<FrameSize> sizes;
};

// Keeps the renderer, so a case can hand the share a window's frame.
class FakeTrack : public RTCVideoTrack {
 public:
  void AddRenderer(Renderer* r) override {
    std::lock_guard<std::mutex> lock(mutex);
    renderer = r;
  }
  void RemoveRenderer(Renderer*) override {
    std::lock_guard<std::mutex> lock(mutex);
    renderer = nullptr;
  }
  void Feed(int w, int h) {
    std::lock_guard<std::mutex> lock(mutex);
    if (renderer) renderer->OnFrame(std::make_shared<SizedFrame>(w, h));
  }

  std::mutex mutex;
  Renderer* renderer = nullptr;
};

class FakeFactory : public RTCPeerConnectionFactory {
 public:
  scoped_refptr<RTCVideoSource> CreateCustomVideoSource(
      libwebrtc::string,
      scoped_refptr<RTCMediaConstraints>) override {
    output = std::make_shared<FakeSource>();
    return output;
  }
  scoped_refptr<RTCVideoSource> CreateDesktopSource(
      scoped_refptr<RTCDesktopCapturer>,
      const libwebrtc::string,
      scoped_refptr<RTCMediaConstraints>) override {
    return std::make_shared<FakeSource>();
  }
  scoped_refptr<RTCVideoTrack> CreateVideoTrack(
      scoped_refptr<RTCVideoSource> source,
      const libwebrtc::string) override {
    if (source == output) return std::make_shared<FakeTrack>();
    auto track = std::make_shared<FakeTrack>();
    std::lock_guard<std::mutex> lock(mutex);
    window_tracks.push_back(track);
    return track;
  }

  // The track of the n-th window source created, once it exists.
  std::shared_ptr<FakeTrack> WindowTrack(size_t n) {
    std::lock_guard<std::mutex> lock(mutex);
    return n < window_tracks.size() ? window_tracks[n] : nullptr;
  }

  std::shared_ptr<FakeSource> output;
  std::mutex mutex;
  std::vector<std::shared_ptr<FakeTrack>> window_tracks;
};

ApplicationWindow Window(const std::string& id, int x = 0, int y = 0) {
  ApplicationWindow window;
  window.id = id;
  window.x = x;
  window.y = y;
  window.width = 200;
  window.height = 100;
  return window;
}

AppShareHost HostListing(std::function<std::vector<ApplicationWindow>()> list,
                         std::atomic<int>* opens, std::atomic<int>* closes) {
  AppShareHost host;
  host.list_windows = std::move(list);
  host.open_window = [opens](const std::string&) {
    ++*opens;
    return scoped_refptr<RTCDesktopCapturer>(std::make_shared<FakeCapturer>());
  };
  host.close_window = [closes](scoped_refptr<RTCDesktopCapturer>) {
    ++*closes;
  };
  host.on_lost = [] {};
  return host;
}

void Sleep(int ms) {
  std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

// Waits for the share to have opened `n` windows, then feeds each 200x100.
void FeedAll(FakeFactory& factory, size_t n, int w = 200, int h = 100) {
  for (int tries = 0; tries < 100; ++tries) {
    bool all = true;
    for (size_t i = 0; i < n; ++i) all = all && factory.WindowTrack(i);
    if (all) break;
    Sleep(20);
  }
  for (size_t i = 0; i < n; ++i) {
    if (auto t = factory.WindowTrack(i)) t->Feed(w, h);
  }
}

// An application with one window that opens and one that never does, as an
// untitled popup that the window capturer does not list.
struct PopupHost {
  std::atomic<int> popup_opens{0};
  std::atomic<int> closes{0};

  AppShareHost Make() {
    AppShareHost host;
    host.list_windows = [] {
      return std::vector<ApplicationWindow>{Window("main"), Window("popup")};
    };
    host.open_window = [this](const std::string& id) {
      if (id == "popup") {
        ++popup_opens;
        return scoped_refptr<RTCDesktopCapturer>();
      }
      return scoped_refptr<RTCDesktopCapturer>(
          std::make_shared<FakeCapturer>());
    };
    host.close_window = [this](scoped_refptr<RTCDesktopCapturer>) {
      ++closes;
    };
    host.on_lost = [] {};
    return host;
  }
};

// Opening a window rebuilds the whole window list. Tried on every 100 ms poll,
// that rebuild ran nearly all the time, and it waits on the platform thread.
TEST(AppShare_DoesNotTryAWindowThatWouldNotOpenOnEveryPoll) {
  PopupHost host;
  AppShare share(host.Make(), FrameSize{}, 30);
  share.Start(std::make_shared<FakeFactory>(), "track");
  std::this_thread::sleep_for(std::chrono::milliseconds(1200));
  share.Stop();
  CHECK(host.popup_opens == 1);
  CHECK(host.closes == 1);
}

TEST(AppShare_TriesAWindowThatWouldNotOpenAgainLater) {
  PopupHost host;
  AppShare share(host.Make(), FrameSize{}, 30);
  share.Start(std::make_shared<FakeFactory>(), "track");
  std::this_thread::sleep_for(std::chrono::milliseconds(2600));
  share.Stop();
  CHECK(host.popup_opens == 2);
}

// An exception that leaves the poll thread would end the whole process.
TEST(AppShare_KeepsPollingAfterTheWindowListThrows) {
  std::atomic<int> lists{0};
  std::atomic<int> opens{0};
  AppShareHost host;
  host.list_windows = [&lists] {
    if (lists++ < 2) {
      throw std::bad_alloc();
    }
    return std::vector<ApplicationWindow>{Window("main")};
  };
  host.open_window = [&opens](const std::string&) {
    ++opens;
    return scoped_refptr<RTCDesktopCapturer>(std::make_shared<FakeCapturer>());
  };
  host.close_window = [](scoped_refptr<RTCDesktopCapturer>) {};
  host.on_lost = [] {};
  AppShare share(std::move(host), FrameSize{}, 30);
  share.Start(std::make_shared<FakeFactory>(), "track");
  std::this_thread::sleep_for(std::chrono::milliseconds(600));
  share.Stop();
  CHECK(opens == 1);
}

// A window dragged across the desktop stretches the canvas on every poll, and
// every new output size restarts the encoder, which viewers see as a blink.
TEST(AppShare_KeepsTheOutputSizeWhileAWindowIsDragged) {
  std::atomic<int> lists{0}, opens{0}, closes{0};
  AppShare share(
      HostListing(
          [&lists] {
            const int tick = lists++;
            return std::vector<ApplicationWindow>{
                Window("main", 0, 0), Window("moving", 300 + tick * 40, 0)};
          },
          &opens, &closes),
      FrameSize{}, 30);
  auto factory = std::make_shared<FakeFactory>();
  share.Start(factory, "track");
  FeedAll(*factory, 2);
  Sleep(1600);
  share.Stop();
  const std::vector<FrameSize> sizes = factory->output->Sizes();
  CHECK(sizes.size() > 10);
  for (const FrameSize& size : sizes) {
    CHECK(size == sizes.front());
  }
}

TEST(AppShare_FollowsTheNewSizeOnceTheWindowsStopMoving) {
  std::atomic<int> lists{0}, opens{0}, closes{0};
  AppShare share(
      HostListing(
          [&lists] {
            const int tick = lists++;
            const int x = 300 + (std::min)(tick, 5) * 40;
            return std::vector<ApplicationWindow>{Window("main", 0, 0),
                                                  Window("moving", x, 0)};
          },
          &opens, &closes),
      FrameSize{}, 30);
  auto factory = std::make_shared<FakeFactory>();
  share.Start(factory, "track");
  FeedAll(*factory, 2);
  Sleep(2600);
  share.Stop();
  std::vector<FrameSize> distinct;
  for (const FrameSize& size : factory->output->Sizes()) {
    if (distinct.empty() || !(distinct.back() == size)) {
      distinct.push_back(size);
    }
  }
  CHECK(distinct.size() == 2);
  if (distinct.size() == 2) CHECK(distinct.back().width == 700);
}

// A minimised window can report a one pixel frame.
TEST(AppShare_IgnoresAFrameTooSmallToBeAWindow) {
  std::atomic<int> opens{0}, closes{0};
  auto list = [] { return std::vector<ApplicationWindow>{Window("main")}; };
  AppShare share(HostListing(list, &opens, &closes), FrameSize{}, 30);
  auto factory = std::make_shared<FakeFactory>();
  share.Start(factory, "track");
  FeedAll(*factory, 1, 1, 1);
  Sleep(300);
  CHECK(factory->output->Sizes().empty());
  FeedAll(*factory, 1);
  Sleep(200);
  FeedAll(*factory, 1, 1, 1);
  Sleep(300);
  share.Stop();
  const std::vector<FrameSize> sizes = factory->output->Sizes();
  CHECK(!sizes.empty());
  // The 200x100 window, drawn into the smallest output the share sends.
  for (const FrameSize& size : sizes) {
    CHECK(size == (FrameSize{flutter_webrtc_plugin::kAppOutputMinWidth,
                             flutter_webrtc_plugin::kAppOutputMinHeight}));
  }
}

TEST(AppShare_DoesNotCloseAWindowThatIsMissingFromOnePoll) {
  std::atomic<int> lists{0}, opens{0}, closes{0};
  AppShare share(HostListing(
                     [&lists] {
                       const int poll = lists++;
                       if (poll == 1) {
                         return std::vector<ApplicationWindow>{Window("other")};
                       }
                       return std::vector<ApplicationWindow>{Window("main"),
                                                             Window("other")};
                     },
                     &opens, &closes),
                 FrameSize{}, 30);
  share.Start(std::make_shared<FakeFactory>(), "track");
  Sleep(700);
  const int closed = closes;
  share.Stop();
  CHECK(lists > 4);
  CHECK(closed == 0);
  CHECK(opens == 2);
}

TEST(AppShare_ClosesAWindowThatStaysMissing) {
  std::atomic<int> lists{0}, opens{0}, closes{0};
  AppShare share(HostListing(
                     [&lists] {
                       if (lists++ == 0) {
                         return std::vector<ApplicationWindow>{
                             Window("main"), Window("other")};
                       }
                       return std::vector<ApplicationWindow>{Window("other")};
                     },
                     &opens, &closes),
                 FrameSize{}, 30);
  share.Start(std::make_shared<FakeFactory>(), "track");
  Sleep(700);
  const int closed = closes;
  share.Stop();
  CHECK(closed == 1);
}

TEST(ShareLimit_AFrameTooThinToEncodeNeverReachesTheTrack) {
  auto factory = std::make_shared<FakeFactory>();
  auto capture = std::make_shared<FakeTrack>();
  flutter_webrtc_plugin::ShareFrameLimiter limiter({1920, 1080}, 0);
  limiter.Start(factory, capture, "share");
  capture->Feed(1272, 715);
  capture->Feed(1, 1);
  capture->Feed(1, 600);
  capture->Feed(2, 1);
  capture->Feed(800, 3);
  // Fitted into 1920x1080 these come to 1920x2 and 1920x10.
  capture->Feed(3840, 5);
  capture->Feed(3840, 20);
  capture->Feed(640, 360);
  const std::vector<FrameSize> sent = factory->output->Sizes();
  CHECK((sent == std::vector<FrameSize>{{1272, 715}, {640, 360}}));
  limiter.Stop();
}

}  // namespace
