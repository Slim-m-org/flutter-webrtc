#include "receiving_receiver.h"

#include <memory>
#include <string>
#include <vector>

#include "check.h"

namespace {

using flutter_webrtc_plugin::ReceivingReceiverForId;

struct Text {
  std::string text;
  std::string std_string() const { return text; }
};

template <typename T>
struct List {
  std::vector<T> items;
  std::vector<T> std_vector() const { return items; }
};

struct Receiver {
  std::string name;
  Text id() const { return {name}; }
};

struct Transceiver {
  std::shared_ptr<Receiver> receives;
  bool receiving;
  std::shared_ptr<Receiver> receiver() const { return receives; }
};

struct Connection {
  std::vector<std::shared_ptr<Transceiver>> all;
  int transceiver_reads = 0;

  std::shared_ptr<Receiver> Add(const std::string& id, bool receiving) {
    auto receiver = std::make_shared<Receiver>(Receiver{id});
    all.push_back(
        std::make_shared<Transceiver>(Transceiver{receiver, receiving}));
    return receiver;
  }

  List<std::shared_ptr<Receiver>> receivers() const {
    List<std::shared_ptr<Receiver>> list;
    for (const auto& transceiver : all) {
      list.items.push_back(transceiver->receives);
    }
    return list;
  }

  List<std::shared_ptr<Transceiver>> transceivers() {
    transceiver_reads++;
    return {all};
  }
};

std::shared_ptr<Receiver> Find(Connection& pc, const std::string& id) {
  return ReceivingReceiverForId(
      pc, id, [](const Transceiver& one) { return one.receiving; });
}

TEST(ReceivingReceiver_ATrackAddedAgainIsTheNewReceiver) {
  Connection pc;
  pc.Add("camera", false);
  pc.Add("microphone", true);
  auto again = pc.Add("camera", true);
  CHECK(Find(pc, "camera") == again);
}

TEST(ReceivingReceiver_ATrackBackInItsOldPlaceIsTheOldReceiver) {
  Connection pc;
  auto first = pc.Add("camera", true);
  pc.Add("camera", false);
  CHECK(Find(pc, "camera") == first);
}

TEST(ReceivingReceiver_TheNewestCountsBeforeAnyDirectionIsAgreed) {
  Connection pc;
  pc.Add("camera", false);
  auto again = pc.Add("camera", false);
  CHECK(Find(pc, "camera") == again);
}

TEST(ReceivingReceiver_ASingleMatchNeverReadsTheTransceivers) {
  Connection pc;
  auto only = pc.Add("camera", false);
  CHECK(Find(pc, "camera") == only);
  CHECK(Find(pc, "other") == nullptr);
  CHECK(pc.transceiver_reads == 0);
}

}  // namespace
