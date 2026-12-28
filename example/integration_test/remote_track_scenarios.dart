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
      await _addSender(sender);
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

/// Lists the transceivers between adding one and turning it, as anything in the
/// app may. Returns how often the added one could no longer be turned.
Future<int> turnTransceiversAfterAListing({int rounds = 20}) async {
  final pc = await createPeerConnection(_config);
  try {
    for (var round = 0; round < rounds; round++) {
      final added = await _addSender(pc);
      await pc.getTransceivers();
      try {
        await added.setDirection(TransceiverDirection.Inactive);
      } catch (_) {
        // Then the offer still sends it.
      }
    }
    final offer = await pc.createOffer();
    return rounds - 'a=inactive'.allMatches(offer.sdp!).length;
  } finally {
    await pc.dispose();
  }
}

/// Ends connections while statistics are read from them. Returns how many
/// readings were asked for, how many got an answer, good or bad, and the
/// longest time it took to end two connections.
Future<(int, int, Duration)> endConnectionsWhileReadingStatistics(
    {int rounds = 10, int tracks = 4, int passes = 3}) async {
  var asked = 0;
  var answered = 0;
  var slowest = Duration.zero;
  final answers = <Future<void>>[];
  void ask(Future<Object?> Function() read) {
    asked++;
    answers.add(read().then((_) {}, onError: (_) {}).then((_) {
      answered++;
    }));
  }

  for (var round = 0; round < rounds; round++) {
    final sender = await createPeerConnection(_config);
    final receiver = await createPeerConnection(_config);
    final receivers = <RTCRtpReceiver>[];
    receiver.onTrack = (event) => receivers.add(event.receiver!);
    for (var track = 0; track < tracks; track++) {
      await _addSender(sender);
    }
    final offer = await sender.createOffer();
    await sender.setLocalDescription(offer);
    await receiver.setRemoteDescription(offer);
    final answer = await receiver.createAnswer();
    await receiver.setLocalDescription(answer);
    await sender.setRemoteDescription(answer);
    // Every other round ends in the middle of a reading, not before the first.
    for (var pass = 0; pass < passes; pass++) {
      for (final one in receivers) {
        ask(one.getStats);
      }
      ask(receiver.getStats);
      ask(sender.getStats);
      if (round.isOdd) await Future<void>.delayed(Duration.zero);
    }
    final clock = Stopwatch()..start();
    await Future.wait([sender.dispose(), receiver.close()]);
    if (clock.elapsed > slowest) slowest = clock.elapsed;
    for (final one in receivers) {
      if (passes > 0) ask(one.getStats);
    }
    await Future.wait([sender.close(), receiver.dispose()]);
  }
  await Future.wait(answers).timeout(_patience, onTimeout: () => []);
  return (asked, answered, slowest);
}

/// Ends calls the way livekit_client does, closing before disposing. Returns
/// how many of their sounds the plugin still holds on to afterwards.
Future<int> soundsLeftOfEndedCalls({int calls = 10}) async {
  final sounds = <MediaStreamTrack>[];
  for (var call = 0; call < calls; call++) {
    final sender = await createPeerConnection(_config);
    final receiver = await createPeerConnection(_config);
    final sound = Completer<MediaStreamTrack>();
    receiver.onTrack = (event) => sound.complete(event.track);
    await sender.addTransceiver(
      kind: RTCRtpMediaType.RTCRtpMediaTypeAudio,
      init: RTCRtpTransceiverInit(direction: TransceiverDirection.SendOnly),
    );
    final offer = await sender.createOffer();
    await sender.setLocalDescription(offer);
    await receiver.setRemoteDescription(offer);
    sounds.add(await sound.future.timeout(_patience));
    for (final one in [sender, receiver]) {
      await one.close();
      await one.dispose();
    }
  }
  var left = 0;
  for (final sound in sounds) {
    // Desktop refuses the volume of a track it no longer knows.
    await Helper.setVolume(1, sound).then((_) => left++, onError: (_) => left);
  }
  return left;
}

/// Closes connections while transceivers are being added to them. Returns how
/// many were asked for, how many calls got an answer, good or bad, and how
/// many transceivers were added.
Future<(int, int, int)> closeConnectionsWhileAdding({int rounds = 50}) async {
  var asked = 0;
  var added = 0;
  var refused = 0;
  final answers = <Future<void>>[];
  for (var round = 0; round < rounds; round++) {
    final connection = await createPeerConnection(_config);
    for (var i = 0; i < 4; i++) {
      asked++;
      answers.add(connection
          .addTransceiver(
            kind: RTCRtpMediaType.RTCRtpMediaTypeVideo,
            init:
                RTCRtpTransceiverInit(direction: TransceiverDirection.SendOnly),
          )
          .then((_) => added++, onError: (_) => refused++));
    }
    await connection.close();
    await connection.dispose();
  }
  await Future.wait(answers).timeout(_patience, onTimeout: () => []);
  return (asked, added + refused, added);
}

/// Removes an incoming audio track and adds it again in a new media section, as
/// a server may on a new subscription. Returns by how much the packet counter in
/// its statistics grows in a second, before and after; needs a microphone.
Future<(num, num)> packetRatesOfATrackAddedAgain() =>
    _withIncoming((call) async {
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
    _withIncoming((call) async {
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
    _withIncoming((call) async {
      final theirs = await call.giveSectionAway();
      final back = await call.bringBack();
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

/// Turns one of two people whose tracks share an id down, off, or away. Returns
/// for every step whether the somebody else and the track are still heard;
/// needs a microphone that hears something.
Future<Map<String, (bool, bool)>> soundOfTracksThatShareAnId() =>
    _withIncoming((call) async {
      final theirs = await call.giveSectionAway();
      final back = await call.bringBack();
      Future<(bool, bool)> heard() async {
        // The level follows a change only after the buffered sound has played.
        await Future<void>.delayed(const Duration(seconds: 1));
        final before = [await _energy(theirs), await _energy(back)];
        await Future<void>.delayed(const Duration(seconds: 1));
        final after = [await _energy(theirs), await _energy(back)];
        return (after[0] - before[0] > 1e-7, after[1] - before[1] > 1e-7);
      }

      await Future<void>.delayed(_soundStarts);
      final steps = {'at first': await heard()};
      for (final (name, event) in [('theirs', theirs), ('mine', back)]) {
        await Helper.setVolume(0, event.track);
        steps['$name at volume 0'] = await heard();
        await Helper.setVolume(1, event.track);
        event.track.enabled = false;
        steps['$name disabled'] = await heard();
        event.track.enabled = true;
      }
      steps['all on again'] = await heard();
      await call.again.setDirection(TransceiverDirection.Inactive);
      await call.negotiate(renames: call.renames);
      try {
        await Helper.setVolume(0, theirs.track);
        steps['mine gone, theirs at volume 0'] = await heard();
      } catch (_) {
        steps['mine gone, theirs not found'] = await heard();
      }
      return steps;
    });

/// Shows the somebody else in a renderer while the track comes back at half the
/// size. Returns the width in that renderer before and after; needs a camera.
Future<(double, double)> pictureOfATrackThatSharesItsId() =>
    _withIncoming(video: true, (call) async {
      final theirs = await call.giveSectionAway();
      final renderer = RTCVideoRenderer();
      await renderer.initialize();
      try {
        renderer.srcObject = theirs.streams.first;
        await Future<void>.delayed(const Duration(seconds: 5));
        final before = renderer.value.width;
        await call.bringBack();
        await Future<void>.delayed(const Duration(seconds: 5));
        return (before, renderer.value.width);
      } finally {
        renderer.srcObject = null;
        await renderer.dispose();
      }
    });

/// Offers a second audio track without a stream and gives it one later. Returns
/// how often each offer announced it, and whether it is heard, then turned to 0
/// through its first event, then on again; needs a microphone that hears
/// something.
Future<(int, int, List<bool>)> trackThatGainsAStream() =>
    _withIncoming((call) async {
      final again = (await call.addAgain()).from;
      Future<int> announced(List<_Rename> renames) async {
        final before = call.announced.length;
        await call.negotiate(renames: renames);
        await Future<void>.delayed(const Duration(seconds: 1));
        return call.announced.length - before;
      }

      final without = await announced([
        (from: RegExp('msid:\\S+ (?=$again)'), to: 'msid:- '),
      ]);
      final event = call.announced.last;
      final withStream = await announced([]);
      final heard = <bool>[];
      for (final volume in [1.0, 0.0, 1.0]) {
        await Helper.setVolume(volume, event.track);
        await Future<void>.delayed(_soundStarts);
        final before = await _energy(event);
        await Future<void>.delayed(const Duration(seconds: 1));
        heard.add(await _energy(event) - before > 1e-7);
      }
      return (without, withStream, heard);
    });

typedef _Rename = ({Pattern from, String to});

/// Two connections in this app, with one track that flows between them.
class _Call {
  _Call(this._from, this._to, this.announced, this._events, this._track);

  final RTCPeerConnection _from;
  final RTCPeerConnection _to;
  final List<RTCTrackEvent> announced;
  final StreamIterator<RTCTrackEvent> _events;
  final MediaStreamTrack _track;
  late final RTCRtpTransceiver sender;
  late final RTCRtpTransceiver again;
  late final RTCTrackEvent first;
  final renames = <_Rename>[];

  /// Ends the first track and gives its section to somebody else.
  Future<RTCTrackEvent> giveSectionAway() async {
    renames.add((from: _track.id!, to: 'somebody-else'));
    await sender.setDirection(TransceiverDirection.Inactive);
    await negotiate();
    await sender.setDirection(TransceiverDirection.SendOnly);
    await negotiate(renames: renames);
    return nextTrack();
  }

  /// Sends the first track again, which needs a new section now.
  Future<RTCTrackEvent> bringBack() async {
    renames.add(await addAgain());
    await negotiate(renames: renames);
    return nextTrack();
  }

  Future<RTCTrackEvent> nextTrack() async {
    await _events.moveNext().timeout(_patience);
    if (_events.current.track.id != first.track.id) {
      throw StateError('the track came back as ${_events.current.track.id}');
    }
    return _events.current;
  }

  /// Sends the track in a new section; the next offer has to give it its old id.
  Future<_Rename> addAgain() async {
    again = await _addSender(_from, _track, true);
    return (from: again.sender.senderId, to: first.track.id!);
  }

  Future<void> negotiate({
    List<_Rename> renames = const [],
    Future<void> Function()? beforeTheAnswer,
  }) async {
    final offer = await _from.createOffer();
    await _from.setLocalDescription(offer);
    // The track is local here too, so without its own name that one is found.
    final sdp = [...renames, (from: _track.id!, to: 'the-track')]
        .fold(offer.sdp!, (sdp, one) => sdp.replaceAll(one.from, one.to));
    await _to.setRemoteDescription(RTCSessionDescription(sdp, offer.type));
    await beforeTheAnswer?.call();
    final answer = await _to.createAnswer();
    await _to.setLocalDescription(answer);
    await _from.setRemoteDescription(answer);
  }
}

Future<T> _withIncoming<T>(Future<T> Function(_Call) scenario,
    {bool video = false}) async {
  final from = await createPeerConnection(_config);
  final to = await createPeerConnection(_config);
  final trackEvents = StreamController<RTCTrackEvent>();
  final announced = <RTCTrackEvent>[];
  to.onTrack = (event) {
    announced.add(event);
    trackEvents.add(event);
  };
  final events = StreamIterator(trackEvents.stream);
  final forTo = <RTCIceCandidate>[];
  final forFrom = <RTCIceCandidate>[];
  from.onIceCandidate = forTo.add;
  to.onIceCandidate = forFrom.add;
  final source = await navigator.mediaDevices.getUserMedia(video
      ? {'audio': false, 'video': true}
      // A steady test tone would otherwise be taken for noise.
      : {
          'audio': {
            'echoCancellation': false,
            'noiseSuppression': false,
            'autoGainControl': false,
          }
        });
  final track = source.getTracks().single;
  try {
    final call = _Call(from, to, announced, events, track)
      ..sender = await _addSender(from, track);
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
    await source.dispose();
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

Future<num> _energy(RTCTrackEvent event) async => [
      for (final report in await event.receiver!.getStats())
        if (report.type == 'inbound-rtp')
          report.values['totalAudioEnergy'] as num? ?? 0,
    ].fold<num>(0, (sum, energy) => sum + energy);

Future<num> _packetsPerSecond(RTCRtpReceiver receiver) async {
  await Future<void>.delayed(_soundStarts);
  final before = await _packets(receiver);
  await Future<void>.delayed(const Duration(seconds: 1));
  return await _packets(receiver) - before;
}

/// Offers [track], or a video section without one. [smaller] halves a picture.
Future<RTCRtpTransceiver> _addSender(
  RTCPeerConnection pc, [
  MediaStreamTrack? track,
  bool smaller = false,
]) async {
  final init = RTCRtpTransceiverInit(
    direction: TransceiverDirection.SendOnly,
    streams: [await createLocalMediaStream('stream')],
    sendEncodings: [
      if (smaller && track?.kind == 'video')
        RTCRtpEncoding(scaleResolutionDownBy: 2),
    ],
  );
  return track == null
      ? pc.addTransceiver(
          kind: RTCRtpMediaType.RTCRtpMediaTypeVideo, init: init)
      : pc.addTransceiver(
          track: track,
          kind: track.kind == 'video'
              ? RTCRtpMediaType.RTCRtpMediaTypeVideo
              : RTCRtpMediaType.RTCRtpMediaTypeAudio,
          init: init);
}
