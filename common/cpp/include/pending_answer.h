#ifndef FLUTTER_WEBRTC_PLUGIN_PENDING_ANSWER_H_
#define FLUTTER_WEBRTC_PLUGIN_PENDING_ANSWER_H_

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "closing_gate.h"

namespace flutter_webrtc_plugin {

/// The answer that one or more calls from the app wait for. Each call gets
/// exactly one: the first that is given, or an error when WebRTC drops the
/// work, which it does without a word when a connection closes.
/// `Result` is MethodResultProxy; a parameter so that tests need no Flutter.
template <typename Result>
class PendingAnswer {
 public:
  using Waiters = std::vector<std::shared_ptr<Result>>;

  /// Nothing is answered once `answering` is closed. Its lock is held while
  /// answering, so leave it out where an answer may wait for another thread.
  PendingAnswer(std::string call,
                Waiters waiters,
                std::shared_ptr<ClosingGate> answering = nullptr)
      : call_(std::move(call)),
        waiters_(std::move(waiters)),
        answering_(std::move(answering)) {}

  ~PendingAnswer() { Error(call_, "The connection is closed"); }

  PendingAnswer(const PendingAnswer&) = delete;
  PendingAnswer& operator=(const PendingAnswer&) = delete;

  template <typename... Value>
  void Success(const Value&... value) {
    Give([&](Result& waiter) { waiter.Success(value...); });
  }

  void Error(const std::string& code, const std::string& message) {
    Give([&](Result& waiter) { waiter.Error(code, message); });
  }

 private:
  template <typename Answer>
  void Give(const Answer& answer) {
    const Waiters waiters = std::exchange(waiters_, {});
    const auto answer_all = [&] {
      for (const auto& waiter : waiters) {
        answer(*waiter);
      }
    };
    if (answering_) {
      answering_->RunIfOpen(answer_all);
    } else {
      answer_all();
    }
  }

  const std::string call_;
  Waiters waiters_;
  const std::shared_ptr<ClosingGate> answering_;
};

}  // namespace flutter_webrtc_plugin

#endif  // FLUTTER_WEBRTC_PLUGIN_PENDING_ANSWER_H_
