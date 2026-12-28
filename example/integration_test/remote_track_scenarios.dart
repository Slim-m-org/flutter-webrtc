import 'dart:async';
import 'dart:typed_data';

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
      await call.negotiate(renames: [again]);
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
        renames: [again],
        beforeTheAnswer: () async =>
            between = await _packets((await call.nextTrack()).receiver!),
      );
      return (before, between);
    });

/// What a receiver whose id another receiver has too got for itself.
typedef OwnReceiver = ({String section, Set<String> counted, bool opened});

/// Gives the section of an incoming audio track to somebody else and then brings
/// the track back in a new one, as a server does that fills any free section.
/// Both receivers carry the first track's id then. Returns, for the somebody
/// else and for the track, its section, the sections in its statistics, and
/// whether its frames were opened with its own key; needs a microphone.
Future<List<OwnReceiver>> receiversThatShareAnId() =>
    _withIncomingAudio((call) async {
      final id = call.first.track.id!;
      final other = (from: id, to: 'somebody-else');
      await call.sender.setDirection(TransceiverDirection.Inactive);
      await call.negotiate();
      await call.sender.setDirection(TransceiverDirection.SendOnly);
      await call.negotiate(renames: [other]);
      final theirs = await call.nextTrack();
      final again = await call.addAgain();
      await call.negotiate(renames: [other, again]);
      final back = await call.nextTrack();

      final keys = await frameCryptorFactory.createDefaultKeyProvider(
          KeyProviderOptions(
              sharedKey: false,
              ratchetSalt: Uint8List.fromList('salt'.codeUnits),
              ratchetWindowSize: 0));
      final senders = [call.sender.sender, call.again.sender];
      final cryptors = <FrameCryptor>[];
      final opened = <String>{};
      try {
        for (final (index, event) in [theirs, back].indexed) {
          final person = 'person-$index';
          await keys.setKey(
              participantId: person,
              index: 0,
              key: Uint8List.fromList(List.filled(32, index + 1)));
          final sealing =
              await frameCryptorFactory.createFrameCryptorForRtpSender(
                  participantId: person,
                  sender: senders[index],
                  algorithm: Algorithm.kAesGcm,
                  keyProvider: keys);
          cryptors.add(sealing);
          await sealing.setEnabled(true);
          final opening =
              await frameCryptorFactory.createFrameCryptorForRtpReceiver(
                  participantId: person,
                  receiver: event.receiver!,
                  algorithm: Algorithm.kAesGcm,
                  keyProvider: keys);
          cryptors.add(opening);
          opening.onFrameCryptorStateChanged = (person, state) {
            if (state == FrameCryptorState.FrameCryptorStateOk) {
              opened.add(person);
            }
          };
          await opening.setEnabled(true);
        }
        await Future<void>.delayed(_soundStarts);
        return [
          for (final (index, event) in [theirs, back].indexed)
            (
              section: event.transceiver!.mid,
              counted: {
                for (final report in await event.receiver!.getStats())
                  if (report.type == 'inbound-rtp')
                    report.values['mid'] as String,
              },
              opened: opened.contains('person-$index'),
            ),
        ];
      } finally {
        for (final cryptor in cryptors) {
          await cryptor.dispose();
        }
        await keys.dispose();
      }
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
  late final RTCRtpTransceiver again;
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
    again =
        await _addSender(_from, RTCRtpMediaType.RTCRtpMediaTypeAudio, _track);
    return (from: again.sender.senderId, to: first.track.id!);
  }

  Future<void> negotiate({
    List<_Rename> renames = const [],
    Future<void> Function()? beforeTheAnswer,
  }) async {
    final offer = await _from.createOffer();
    await _from.setLocalDescription(offer);
    final sdp = renames.fold(
        offer.sdp!, (sdp, one) => sdp.replaceAll(one.from, one.to));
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
