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
Future<(num, num)> packetRatesOfATrackAddedAgain() =>
    _withIncomingAudio((call) async {
      final before = await _packetsPerSecond(call.first.receiver!);
      await call.sender.setDirection(TransceiverDirection.Inactive);
      await call.negotiate();
      final again = await call.addAgain();
      await call.negotiate(renameTrack: again);
      return (
        before,
        await _packetsPerSecond((await call.nextTrack()).receiver!)
      );
    });

/// Moves an incoming audio track to a new media section in one offer. Returns
/// the packets in its statistics before that and between the offer and the
/// answer, when the new section cannot have any yet; needs a microphone.
Future<(num, num)> packetsOfATrackMovedByAnOffer() =>
    _withIncomingAudio((call) async {
      await Future<void>.delayed(_soundStarts);
      final before = await _packets(call.first.receiver!);
      await call.sender.setDirection(TransceiverDirection.Inactive);
      final again = await call.addAgain();
      late final num between;
      await call.negotiate(
        renameTrack: again,
        beforeTheAnswer: () async =>
            between = await _packets((await call.nextTrack()).receiver!),
      );
      return (before, between);
    });

typedef _Rename = ({String from, String to});

/// Two connections in this app, with one audio track that flows between them.
class _AudioCall {
  _AudioCall(this._from, this._to, this._events, this._track);

  final RTCPeerConnection _from;
  final RTCPeerConnection _to;
  final StreamIterator<RTCTrackEvent> _events;
  final MediaStreamTrack _track;
  late final RTCRtpTransceiver sender;
  late final RTCTrackEvent first;

  Future<RTCTrackEvent> nextTrack() async {
    await _events.moveNext().timeout(_patience);
    if (_events.current.track.id != first.track.id) {
      throw StateError('the track came back as ${_events.current.track.id}');
    }
    return _events.current;
  }

  /// Sends the track in a new section; the next offer has to give it its old id.
  Future<_Rename> addAgain() async {
    final again =
        await _addSender(_from, RTCRtpMediaType.RTCRtpMediaTypeAudio, _track);
    return (from: again.sender.senderId, to: first.track.id!);
  }

  Future<void> negotiate({
    _Rename? renameTrack,
    Future<void> Function()? beforeTheAnswer,
  }) async {
    final offer = await _from.createOffer();
    await _from.setLocalDescription(offer);
    final sdp = renameTrack == null
        ? offer.sdp
        : offer.sdp!.replaceAll(renameTrack.from, renameTrack.to);
    await _to.setRemoteDescription(RTCSessionDescription(sdp, offer.type));
    await beforeTheAnswer?.call();
    final answer = await _to.createAnswer();
    await _to.setLocalDescription(answer);
    await _from.setRemoteDescription(answer);
  }
}

Future<T> _withIncomingAudio<T>(Future<T> Function(_AudioCall) scenario) async {
  final from = await createPeerConnection(_config);
  final to = await createPeerConnection(_config);
  final trackEvents = StreamController<RTCTrackEvent>();
  to.onTrack = trackEvents.add;
  final events = StreamIterator(trackEvents.stream);
  final forTo = <RTCIceCandidate>[];
  final forFrom = <RTCIceCandidate>[];
  from.onIceCandidate = forTo.add;
  to.onIceCandidate = forFrom.add;
  final microphone = await navigator.mediaDevices.getUserMedia({'audio': true});
  final track = microphone.getAudioTracks().single;
  try {
    final call = _AudioCall(from, to, events, track)
      ..sender =
          await _addSender(from, RTCRtpMediaType.RTCRtpMediaTypeAudio, track);
    await call.negotiate();
    // A candidate is refused before the descriptions are there.
    await Future<void>.delayed(const Duration(seconds: 1));
    await Future.wait(forTo.map(to.addCandidate));
    await Future.wait(forFrom.map(from.addCandidate));
    await events.moveNext().timeout(_patience);
    call.first = events.current;
    return await scenario(call);
  } finally {
    await events.cancel();
    await track.stop();
    await microphone.dispose();
    await from.dispose();
    await to.dispose();
  }
}

const _patience = Duration(seconds: 20);

/// Sound needs a moment to flow after the descriptions are exchanged.
const _soundStarts = Duration(seconds: 3);

Future<num> _packets(RTCRtpReceiver receiver) async => [
      for (final report in await receiver.getStats())
        if (report.type == 'inbound-rtp')
          report.values['packetsReceived'] as num,
    ].fold<num>(0, (sum, packets) => sum + packets);

Future<num> _packetsPerSecond(RTCRtpReceiver receiver) async {
  await Future<void>.delayed(_soundStarts);
  final before = await _packets(receiver);
  await Future<void>.delayed(const Duration(seconds: 1));
  return await _packets(receiver) - before;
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
