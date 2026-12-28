#include <atomic>
#include <chrono>
#include <future>
#include <thread>

#include "check.h"
#include "closing_gate.h"

namespace {

using flutter_webrtc_plugin::ClosingGate;
using namespace std::chrono_literals;

TEST(ClosingGate_NothingRunsOnceClosed) {
  ClosingGate gate;
  int uses = 0;
  int closes = 0;
  CHECK(gate.RunIfOpen([&] { ++uses; }));
  CHECK(!gate.IsClosed());
  gate.CloseWith([&] { ++closes; });
  CHECK(gate.IsClosed());
  CHECK(!gate.RunIfOpen([&] { ++uses; }));
  // A connection is disposed and then closed.
  gate.CloseWith([&] { ++closes; });
  CHECK(uses == 1);
  CHECK(closes == 2);
}

TEST(ClosingGate_ClosingWaitsForTheUseUnderWay) {
  ClosingGate gate;
  std::promise<void> started;
  std::promise<void> finish;
  std::atomic<bool> closed{false};
  bool closed_during_use = false;
  std::thread user([&] {
    gate.RunIfOpen([&] {
      started.set_value();
      finish.get_future().wait();
      closed_during_use = closed;
    });
  });
  started.get_future().wait();
  std::thread closer([&] { gate.CloseWith([&] { closed = true; }); });
  std::this_thread::sleep_for(20ms);
  finish.set_value();
  user.join();
  closer.join();
  CHECK(!closed_during_use);
  CHECK(closed);
}

TEST(ClosingGate_UsesInALoopCannotKeepItOpen) {
  ClosingGate gate;
  std::promise<void> started;
  std::thread user([&] {
    bool first = true;
    while (gate.RunIfOpen([] { std::this_thread::sleep_for(1ms); })) {
      if (first) started.set_value();
      first = false;
    }
  });
  started.get_future().wait();
  gate.CloseWith([] {});
  user.join();
}

}  // namespace
