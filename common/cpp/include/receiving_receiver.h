#ifndef FLUTTER_WEBRTC_RECEIVING_RECEIVER_H_
#define FLUTTER_WEBRTC_RECEIVING_RECEIVER_H_

#include <string>

namespace flutter_webrtc_plugin {

/// The receiver with [id] that media arrives at now, or null.
/// A track that is removed and added again can get a second receiver with the
/// same id; the first one stays in the list and no longer receives anything.
///
/// [is_receiving] tells whether a transceiver's current direction receives.
/// The transceivers are only read for an id that is there twice: a Plan B
/// connection has none, and asking it for them ends the app.
template <typename PeerConnection, typename IsReceiving>
auto ReceivingReceiverForId(PeerConnection& pc,
                            const std::string& id,
                            IsReceiving is_receiving) {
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
        is_receiving(*transceiver)) {
      return receiver;
    }
  }
  return newest;
}

}  // namespace flutter_webrtc_plugin

#endif  // FLUTTER_WEBRTC_RECEIVING_RECEIVER_H_
