import 'package:flutter/services.dart';

import 'package:flutter_test/flutter_test.dart';
import 'package:webrtc_interface/webrtc_interface.dart';

import 'package:flutter_webrtc/src/native/audio_management.dart';
import 'package:flutter_webrtc/src/native/frame_cryptor_impl.dart';
import 'package:flutter_webrtc/src/native/rtc_peerconnection_impl.dart';

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();
  const channel = MethodChannel('FlutterWebRTC.Method');
  final messenger =
      TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger;
  final calls = <MethodCall>[];

  setUp(() {
    calls.clear();
    messenger.setMockMethodCallHandler(channel, (call) async {
      calls.add(call);
      return switch (call.method) {
        'frameCryptorFactoryCreateFrameCryptor' => {'frameCryptorId': 'c'},
        _ => null,
      };
    });
  });
  tearDown(() => messenger.setMockMethodCallHandler(channel, null));

  RTCTrackEvent trackEvent({required String? mid}) {
    const track = {
      'id': 'voice',
      'label': 'voice',
      'kind': 'audio',
      'enabled': true,
    };
    const parameters = {
      'transactionId': '',
      'rtcp': {'cname': '', 'reducedSize': false},
      'headerExtensions': [],
      'encodings': [],
      'codecs': [],
    };
    const receiver = {
      'receiverId': 'voice',
      'track': track,
      'rtpParameters': parameters,
    };
    late RTCTrackEvent heard;
    final pc = RTCPeerConnectionNative('pc', {});
    pc.onTrack = (event) => heard = event;
    pc.eventListener({
      'event': 'onTrack',
      'streams': [],
      'track': track,
      'receiver': receiver,
      if (mid != null)
        'transceiver': {
          'transceiverId': mid,
          'mid': mid,
          'direction': 'recvonly',
          'sender': {
            'senderId': 'sender',
            'ownsTrack': true,
            'track': {},
            'rtpParameters': parameters,
          },
          'receiver': receiver,
        },
    });
    return heard;
  }

  Future<List<Object?>> sectionsAskedFor(RTCRtpReceiver receiver) async {
    await receiver.getStats();
    await FrameCryptorFactoryImpl.instance.createFrameCryptorForRtpReceiver(
      participantId: 'person',
      receiver: receiver,
      algorithm: Algorithm.kAesGcm,
      keyProvider: KeyProviderImpl('keys'),
    );
    return [
      for (final call in calls)
        if (call.method == 'getStats' ||
            call.method == 'frameCryptorFactoryCreateFrameCryptor')
          (call.arguments as Map)['mid'],
    ];
  }

  test('the receiver of a track event asks for its own section', () async {
    final event = trackEvent(mid: '4');
    expect(await sectionsAskedFor(event.receiver!), ['4', '4']);
    calls.clear();
    expect(await sectionsAskedFor(event.transceiver!.receiver), ['4', '4']);
  });

  /// The arguments of a volume and an enabled change, without the changes.
  Future<List<Map>> tracksAskedFor(MediaStreamTrack track) async {
    calls.clear();
    await NativeAudioManagement.setVolume(0.5, track);
    track.enabled = false;
    await pumpEventQueue();
    return [
      for (final call in calls)
        {...call.arguments as Map}
          ..remove('volume')
          ..remove('enabled'),
    ];
  }

  test('volume and enabled reach the track of the event in its section',
      () async {
    final event = trackEvent(mid: '4');
    const own = {'trackId': 'voice', 'peerConnectionId': 'pc', 'mid': '4'};
    expect(await tracksAskedFor(event.track), [own, own]);
    expect(await tracksAskedFor(event.receiver!.track!), [own, own]);
  });

  test('a track without a known section is asked for by its id', () async {
    const byId = {'trackId': 'voice', 'peerConnectionId': 'pc'};
    expect(await tracksAskedFor(trackEvent(mid: null).track), [byId, byId]);
    expect(await tracksAskedFor(trackEvent(mid: '').track), [byId, byId]);
  });

  test('a receiver without a known section is asked for by its id', () async {
    expect(
        await sectionsAskedFor(trackEvent(mid: null).receiver!), [null, null]);
    calls.clear();
    expect(await sectionsAskedFor(trackEvent(mid: '').receiver!), [null, null]);
    expect(calls.any((call) => (call.arguments as Map).containsKey('mid')),
        isFalse);
  });
}
