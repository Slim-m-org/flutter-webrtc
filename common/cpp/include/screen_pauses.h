#ifndef FLUTTER_WEBRTC_PLUGIN_SCREEN_PAUSES_H_
#define FLUTTER_WEBRTC_PLUGIN_SCREEN_PAUSES_H_

#include <map>
#include <mutex>

namespace flutter_webrtc_plugin {

// Tells which start and pause calls of libwebrtc's screen capturers are news.
//
// A capturer calls "started" once when it begins and again when its picture is
// back. The first frame is captured on another thread, so its "paused" can come
// before the beginning, which must not be taken for the picture.
//
// Capturers are only keys here and never dereferenced.
class ScreenPauses {
 public:
  // Before the capturer starts. Calls about an unknown one are never news.
  void Add(const void* capturer) {
    std::lock_guard<std::mutex> lock(mutex_);
    states_[capturer] = State();
  }

  void Remove(const void* capturer) {
    std::lock_guard<std::mutex> lock(mutex_);
    states_.erase(capturer);
  }

  // Whether the picture is gone since this call.
  bool OnPaused(const void* capturer) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto found = states_.find(capturer);
    if (found == states_.end() || found->second.paused) {
      return false;
    }
    found->second.paused = true;
    return true;
  }

  // Whether the picture is back since this call.
  bool OnStarted(const void* capturer) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto found = states_.find(capturer);
    if (found == states_.end()) {
      return false;
    }
    State& state = found->second;
    if (!state.begun) {
      state.begun = true;
      return false;
    }
    const bool was_paused = state.paused;
    state.paused = false;
    return was_paused;
  }

 private:
  struct State {
    bool begun = false;
    bool paused = false;
  };

  std::mutex mutex_;
  std::map<const void*, State> states_;
};

}  // namespace flutter_webrtc_plugin

#endif  // FLUTTER_WEBRTC_PLUGIN_SCREEN_PAUSES_H_
