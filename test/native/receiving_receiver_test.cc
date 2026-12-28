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

enum class Direction { kSendRecv, kSendOnly, kRecvOnly, kInactive, kStopped };

struct Transceiver {
  std::shared_ptr<Receiver> receives;
  Direction fired;
  Direction current;
  Direction fired_direction() const { return fired; }
  Direction current_direction() const { return current; }
  std::shared_ptr<Receiver> receiver() const { return receives; }
};

struct Connection {
  std::vector<std::shared_ptr<Transceiver>> all;
  int transceiver_reads = 0;

  std::shared_ptr<Receiver> Add(const std::string& id,
                                Direction fired,
                                Direction current) {
    auto receiver = std::make_shared<Receiver>(Receiver{id});
    all.push_back(
        std::make_shared<Transceiver>(Transceiver{receiver, fired, current}));
    return receiver;
  }

  std::shared_ptr<Receiver> Add(const std::string& id, Direction agreed) {
    return Add(id, agreed, agreed);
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

TEST(ReceivingReceiver_ATrackAddedAgainIsTheNewReceiver) {
  Connection pc;
  pc.Add("camera", Direction::kInactive);
  pc.Add("microphone", Direction::kRecvOnly);
  auto again = pc.Add("camera", Direction::kRecvOnly);
  CHECK(ReceivingReceiverForId(pc, "camera") == again);
}

TEST(ReceivingReceiver_ATrackBackInItsOldPlaceIsTheOldReceiver) {
  Connection pc;
  auto first = pc.Add("camera", Direction::kSendRecv);
  pc.Add("camera", Direction::kInactive);
  CHECK(ReceivingReceiverForId(pc, "camera") == first);
}

TEST(ReceivingReceiver_ATrackMovedByAnOfferIsTheNewReceiverBeforeTheAnswer) {
  Connection pc;
  pc.Add("camera", Direction::kInactive, Direction::kRecvOnly);
  auto moved = pc.Add("camera", Direction::kRecvOnly, Direction::kInactive);
  CHECK(ReceivingReceiverForId(pc, "camera") == moved);
}

TEST(ReceivingReceiver_ATrackMovedBackByAnOfferIsTheOldReceiver) {
  Connection pc;
  auto first =
      pc.Add("camera", Direction::kRecvOnly, Direction::kInactive);
  pc.Add("camera", Direction::kInactive, Direction::kRecvOnly);
  CHECK(ReceivingReceiverForId(pc, "camera") == first);
}

TEST(ReceivingReceiver_TheNewestCountsWhenNoneReceives) {
  Connection pc;
  pc.Add("camera", Direction::kSendOnly);
  auto again = pc.Add("camera", Direction::kStopped);
  CHECK(ReceivingReceiverForId(pc, "camera") == again);
}

TEST(ReceivingReceiver_ASingleMatchNeverReadsTheTransceivers) {
  Connection pc;
  auto only = pc.Add("camera", Direction::kInactive);
  CHECK(ReceivingReceiverForId(pc, "camera") == only);
  CHECK(ReceivingReceiverForId(pc, "other") == nullptr);
  CHECK(pc.transceiver_reads == 0);
}

}  // namespace
