#include <atomic>
#include <chrono>
#include <memory>
#include <new>
#include <string>
#include <thread>
#include <vector>

#include "check.h"
#include "flutter_app_share.h"
#include "rtc_mediaconstraints.h"

namespace libwebrtc {

scoped_refptr<RTCMediaConstraints> RTCMediaConstraints::Create() {
  return std::make_shared<RTCMediaConstraints>();
}

// No case composes a frame, so none is ever made.
scoped_refptr<RTCVideoFrame> RTCVideoFrame::Create(int, int, const uint8_t*,
                                                   int, const uint8_t*, int,
                                                   const uint8_t*, int) {
  return nullptr;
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
using libwebrtc::RTCVideoRenderer;
using libwebrtc::RTCVideoSource;
using libwebrtc::RTCVideoTrack;
using libwebrtc::scoped_refptr;

class FakeCapturer : public RTCDesktopCapturer {
 public:
  CaptureState Start(uint32_t) override { return CS_RUNNING; }
  void Stop() override {}
};

class FakeSource : public RTCVideoSource {
 public:
  void OnCapturedFrame(scoped_refptr<RTCVideoFrame>) override {}
};

class FakeTrack : public RTCVideoTrack {
 public:
  void AddRenderer(
      RTCVideoRenderer<scoped_refptr<RTCVideoFrame>>*) override {}
  void RemoveRenderer(
      RTCVideoRenderer<scoped_refptr<RTCVideoFrame>>*) override {}
};

class FakeFactory : public RTCPeerConnectionFactory {
 public:
  scoped_refptr<RTCVideoSource> CreateCustomVideoSource(
      libwebrtc::string,
      scoped_refptr<RTCMediaConstraints>) override {
    return std::make_shared<FakeSource>();
  }
  scoped_refptr<RTCVideoSource> CreateDesktopSource(
      scoped_refptr<RTCDesktopCapturer>,
      const libwebrtc::string,
      scoped_refptr<RTCMediaConstraints>) override {
    return std::make_shared<FakeSource>();
  }
  scoped_refptr<RTCVideoTrack> CreateVideoTrack(
      scoped_refptr<RTCVideoSource>,
      const libwebrtc::string) override {
    return std::make_shared<FakeTrack>();
  }
};

ApplicationWindow Window(const std::string& id) {
  ApplicationWindow window;
  window.id = id;
  window.width = 200;
  window.height = 100;
  return window;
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

}  // namespace
