#ifndef FLUTTER_WEBRTC_PLUGIN_CLOSING_GATE_H_
#define FLUTTER_WEBRTC_PLUGIN_CLOSING_GATE_H_

#include <atomic>
#include <mutex>

namespace flutter_webrtc_plugin {

/// Keeps something that is closed on one thread open while another uses it.
/// A peer connection has no connection behind it any more once it is closed,
/// and most of its calls end the app then.
class ClosingGate {
 public:
  /// Runs `use` and returns true, or returns false when closed.
  template <typename Use>
  bool RunIfOpen(const Use& use) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (closed_) {
      return false;
    }
    use();
    return true;
  }

  /// For the thread that closes: no other can close it between this and a use.
  bool IsClosed() const { return closed_; }

  /// Runs `closing` after the use under way; none starts from here on.
  template <typename Closing>
  void CloseWith(const Closing& closing) {
    // Before the lock, so that queued uses cannot keep getting in first.
    closed_ = true;
    std::lock_guard<std::mutex> lock(mutex_);
    closing();
  }

 private:
  std::mutex mutex_;
  std::atomic<bool> closed_{false};
};

}  // namespace flutter_webrtc_plugin

#endif  // FLUTTER_WEBRTC_PLUGIN_CLOSING_GATE_H_
