#include <atomic>
#include <chrono>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "check.h"
#include "closing_gate.h"
#include "pending_answer.h"
#include "serial_executor.h"

namespace {

using flutter_webrtc_plugin::ClosingGate;
using flutter_webrtc_plugin::PendingAnswer;
using flutter_webrtc_plugin::SerialExecutor;
using namespace std::chrono_literals;

// Passes on every answer it is given, as the result of a call on Windows does.
struct Call {
  void Success() {
    if (meanwhile) meanwhile();
    answers.push_back("done");
  }
  void Success(const std::string& value) { answers.push_back(value); }
  void Error(const std::string& code, const std::string& message) {
    answers.push_back(code + ": " + message);
  }
  std::vector<std::string> answers;
  std::function<void()> meanwhile;
};

using Answer = PendingAnswer<Call>;
using Answers = std::vector<std::string>;

TEST(PendingAnswer_ASuccessIsTheOnlyAnswer) {
  auto first = std::make_shared<Call>();
  auto second = std::make_shared<Call>();
  {
    Answer answer("GetStats", {first, second}, std::make_shared<ClosingGate>());
    answer.Success(std::string("reading"));
  }
  CHECK((first->answers == Answers{"reading"}));
  CHECK((second->answers == Answers{"reading"}));
}

TEST(PendingAnswer_AnErrorIsTheOnlyAnswer) {
  auto call = std::make_shared<Call>();
  {
    Answer answer("AddTrack", {call}, std::make_shared<ClosingGate>());
    answer.Error("AddTrack", "no");
    answer.Success();
  }
  CHECK((call->answers == Answers{"AddTrack: no"}));
}

TEST(PendingAnswer_DroppedWorkAnswersWithAnError) {
  auto call = std::make_shared<Call>();
  { Answer answer("GetStats", {call}, std::make_shared<ClosingGate>()); }
  CHECK((call->answers == Answers{"GetStats: The connection is closed"}));
}

TEST(PendingAnswer_SilentOnceThePluginGoes) {
  auto call = std::make_shared<Call>();
  auto answering = std::make_shared<ClosingGate>();
  {
    Answer dropped("GetStats", {call}, answering);
    Answer late("GetStats", {call}, answering);
    answering->CloseWith([] {});
    late.Success(std::string("reading"));
  }
  CHECK(call->answers.empty());
}

// The task runner on Linux runs waiting tasks while it takes an answer. The end
// of a share with sound is one: it waits for the signaling thread, which may be
// answering a reading of the statistics.
TEST(PendingAnswer_OneAnswerCanWaitForAnother) {
  SerialExecutor signaling;
  for (int round = 0; round < 10; ++round) {
    auto reading = std::make_shared<Call>();
    auto adding = std::make_shared<Call>();
    bool answered = false;
    adding->meanwhile = [&] {
      auto done = std::make_shared<std::promise<void>>();
      auto statistics =
          std::make_shared<Answer>("GetStats", Answer::Waiters{reading});
      signaling.Post([done, statistics] {
        statistics->Success(std::string("reading"));
        done->set_value();
      });
      answered = done->get_future().wait_for(5s) == std::future_status::ready;
    };
    Answer("AddTransceiver", {adding}).Success();
    CHECK(answered);
    CHECK((reading->answers == Answers{"reading"}));
    CHECK((adding->answers == Answers{"done"}));
  }
}

// How a track is added on Windows: on a worker, while the app closes the call.
TEST(PendingAnswer_AddingToAClosedConnectionAnswersAndNeverTouchesIt) {
  auto answering = std::make_shared<ClosingGate>();
  auto gate = std::make_shared<ClosingGate>();
  auto connection = std::make_shared<std::atomic<bool>>(true);
  std::weak_ptr<std::atomic<bool>> left = connection;
  std::atomic<bool> used_closed{false};
  std::promise<void> started;
  std::promise<void> finish;
  std::promise<void> all_done;
  std::vector<std::shared_ptr<Call>> calls;
  {
    SerialExecutor executor;
    for (int i = 0; i < 3; ++i) {
      calls.push_back(std::make_shared<Call>());
      auto answer = std::make_shared<Answer>(
          "AddTransceiver", Answer::Waiters{calls.back()}, answering);
      executor.Post([&, i, gate, connection, answer] {
        gate->RunIfOpen([&] {
          if (i == 0) {
            started.set_value();
            finish.get_future().wait();
          }
          used_closed = used_closed || !*connection;
          answer->Success();
        });
      });
    }
    executor.Post([&] { all_done.set_value(); });
    started.get_future().wait();
    std::thread closer([&] { gate->CloseWith([&] { *connection = false; }); });
    std::this_thread::sleep_for(20ms);
    finish.set_value();
    closer.join();
    all_done.get_future().wait();
  }
  CHECK(!used_closed);
  CHECK((calls[0]->answers == Answers{"done"}));
  const Answers closed{"AddTransceiver: The connection is closed"};
  CHECK(calls[1]->answers == closed);
  CHECK(calls[2]->answers == closed);
  connection.reset();
  CHECK(left.expired());
}

}  // namespace
