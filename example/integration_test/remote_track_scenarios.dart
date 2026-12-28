import 'dart:async';

import 'package:flutter_webrtc/flutter_webrtc.dart';

const _config = {'sdpSemantics': 'unified-plan'};

/// Lets tracks arrive while a call to list the transceivers is under way, as in
/// an app that looks a track up during a reconnect.
/// Returns how many of the track events carried their transceiver.
Future<int> addTracksWhileListingTransceivers({int rounds = 4}) async {
  final sender = await createPeerConnection(_config);
  final receiver = await createPeerConnection(_config);
  final trackEvents = StreamController<RTCTrackEvent>();
  receiver.onTrack = trackEvents.add;
  final events = StreamIterator(trackEvents.stream);
  var withTransceiver = 0;
  try {
    for (var round = 0; round < rounds; round++) {
      await _addSender(sender, RTCRtpMediaType.RTCRtpMediaTypeVideo);
      final offer = await sender.createOffer();
      await sender.setLocalDescription(offer);
      // The transceivers listed here are let go by the next listing, which then
      // waits in WebRTC until the new track has been reported.
      await receiver.getTransceivers();
      final described = receiver.setRemoteDescription(offer);
      final listed = receiver.getTransceivers();
      await described;
      await listed;
      final answer = await receiver.createAnswer();
      await receiver.setLocalDescription(answer);
      await sender.setRemoteDescription(answer);
      await events.moveNext().timeout(_patience);
      if (events.current.transceiver != null) withTransceiver++;
    }
    return withTransceiver;
  } finally {
    await events.cancel();
    await sender.dispose();
    await receiver.dispose();
  }
}

/// Removes an incoming audio track and adds it again in a new media section, as
/// a server may on a new subscription. Returns by how much the packet counter in
/// its statistics grows in a second, before and after; needs a microphone.
Future<(num, num)> packetRatesOfATrackAddedAgain() async {
  final sender = await createPeerConnection(_config);
  final receiver = await createPeerConnection(_config);
  final trackEvents = StreamController<RTCTrackEvent>();
  receiver.onTrack = trackEvents.add;
  final events = StreamIterator(trackEvents.stream);
  final toReceiver = <RTCIceCandidate>[];
  final toSender = <RTCIceCandidate>[];
  sender.onIceCandidate = toReceiver.add;
  receiver.onIceCandidate = toSender.add;
  final microphone = await navigator.mediaDevices.getUserMedia({'audio': true});
  final track = microphone.getAudioTracks().single;
  try {
    final first =
        await _addSender(sender, RTCRtpMediaType.RTCRtpMediaTypeAudio, track);
    await _negotiate(sender, receiver);
    // A candidate is refused before the descriptions are there.
    await Future<void>.delayed(const Duration(seconds: 1));
    await Future.wait(toReceiver.map(receiver.addCandidate));
    await Future.wait(toSender.map(sender.addCandidate));
    await events.moveNext().timeout(_patience);
    final firstTrack = events.current;
    final before = await _packetsPerSecond(firstTrack.receiver!);

    await first.setDirection(TransceiverDirection.Inactive);
    await _negotiate(sender, receiver);

    final second =
        await _addSender(sender, RTCRtpMediaType.RTCRtpMediaTypeAudio, track);
    await _negotiate(sender, receiver,
        renameTrack: (from: second.sender.senderId, to: firstTrack.track.id!));
    await events.moveNext().timeout(_patience);
    if (events.current.track.id != firstTrack.track.id) {
      throw StateError('the track came back as ${events.current.track.id}');
    }
    return (before, await _packetsPerSecond(events.current.receiver!));
  } finally {
    await events.cancel();
    await track.stop();
    await microphone.dispose();
    await sender.dispose();
    await receiver.dispose();
  }
}

const _patience = Duration(seconds: 20);

Future<num> _packetsPerSecond(RTCRtpReceiver receiver) async {
  Future<num> count() async => [
        for (final report in await receiver.getStats())
          if (report.type == 'inbound-rtp')
            report.values['packetsReceived'] as num,
      ].fold<num>(0, (sum, packets) => sum + packets);

  // Sound needs a moment to flow after the descriptions are exchanged.
  await Future<void>.delayed(const Duration(seconds: 3));
  final before = await count();
  await Future<void>.delayed(const Duration(seconds: 1));
  return await count() - before;
}

Future<RTCRtpTransceiver> _addSender(
  RTCPeerConnection pc,
  RTCRtpMediaType kind, [
  MediaStreamTrack? track,
]) async {
  final init = RTCRtpTransceiverInit(
    direction: TransceiverDirection.SendOnly,
    streams: [await createLocalMediaStream('stream')],
  );
  return track == null
      ? pc.addTransceiver(kind: kind, init: init)
      : pc.addTransceiver(track: track, kind: kind, init: init);
}

Future<void> _negotiate(
  RTCPeerConnection sender,
  RTCPeerConnection receiver, {
  ({String from, String to})? renameTrack,
}) async {
  final offer = await sender.createOffer();
  await sender.setLocalDescription(offer);
  final sdp = renameTrack == null
      ? offer.sdp
      : offer.sdp!.replaceAll(renameTrack.from, renameTrack.to);
  await receiver.setRemoteDescription(RTCSessionDescription(sdp, offer.type));
  final answer = await receiver.createAnswer();
  await receiver.setLocalDescription(answer);
  await sender.setRemoteDescription(answer);
}
