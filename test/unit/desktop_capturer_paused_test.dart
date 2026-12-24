import 'package:flutter_test/flutter_test.dart';

import 'package:flutter_webrtc/src/native/desktop_capturer_impl.dart';

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();

  test('a paused screen reaches Dart, and so does its return', () {
    final capturer = DesktopCapturerNative.instance;
    final events = <String>[];
    final subscriptions = [
      capturer.onCapturePaused.stream.listen((id) => events.add('paused $id')),
      capturer.onCaptureResumed.stream
          .listen((id) => events.add('resumed $id')),
      capturer.onCaptureError.stream.listen((id) => events.add('error $id')),
    ];

    capturer.handleEvent('desktopCapturerPaused', {'id': '1'});
    capturer.handleEvent('desktopCapturerResumed', {'id': '1'});

    expect(events, ['paused 1', 'resumed 1']);
    for (final subscription in subscriptions) {
      subscription.cancel();
    }
  });
}
