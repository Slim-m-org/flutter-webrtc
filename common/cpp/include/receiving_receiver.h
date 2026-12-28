#ifndef FLUTTER_WEBRTC_RECEIVING_RECEIVER_H_
#define FLUTTER_WEBRTC_RECEIVING_RECEIVER_H_

#include <string>
#include <type_traits>

namespace flutter_webrtc_plugin {

/// Whether the last remote description lets media arrive at [transceiver].
/// The current direction only changes with the answer, so between an offer that
/// moves a track and its answer it still names the section the track left.
template <typename Transceiver>
bool IsReceiving(const Transceiver& transceiver) {
  const auto direction = transceiver.fired_direction();
  using Direction = std::decay_t<decltype(direction)>;
  return direction == Direction::kRecvOnly || direction == Direction::kSendRecv;
}

/// The receiver with [id] that media arrives at now, or null.
/// A track that is removed and added again can get a second receiver with the
/// same id; the first one stays in the list and no longer receives anything.
///
/// The transceivers are only read for an id that is there twice: a Plan B
/// connection has none, and asking it for them ends the app.
template <typename PeerConnection>
auto ReceivingReceiverForId(PeerConnection& pc, const std::string& id) {
  const auto receivers = pc.receivers().std_vector();
  typename decltype(pc.receivers().std_vector())::value_type newest{};
  int matches = 0;
  for (const auto& receiver : receivers) {
    if (receiver->id().std_string() == id) {
      newest = receiver;
      matches++;
    }
  }
  if (matches < 2) {
    return newest;
  }
  const auto transceivers = pc.transceivers().std_vector();
  for (const auto& transceiver : transceivers) {
    auto receiver = transceiver->receiver();
    if (receiver.get() && receiver->id().std_string() == id &&
        IsReceiving(*transceiver)) {
      return receiver;
    }
  }
  return newest;
}

/// The receiver of the media section [mid], or the one that [id] stands for
/// where the caller or the connection does not know the section. A receiver
/// keeps its first id for life, also when its section carries another track
/// later, so two that receive can share an id.
template <typename PeerConnection>
auto ReceiverForSection(PeerConnection& pc,
                        const std::string& mid,
                        const std::string& id) {
  if (!mid.empty()) {
    const auto transceivers = pc.transceivers().std_vector();
    for (const auto& transceiver : transceivers) {
      if (transceiver->mid().std_string() == mid) {
        return transceiver->receiver();
      }
    }
  }
  return ReceivingReceiverForId(pc, id);
}

}  // namespace flutter_webrtc_plugin

#endif  // FLUTTER_WEBRTC_RECEIVING_RECEIVER_H_
