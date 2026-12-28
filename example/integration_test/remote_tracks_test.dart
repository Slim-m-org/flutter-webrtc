import 'dart:io';

import 'package:flutter_test/flutter_test.dart';
import 'package:integration_test/integration_test.dart';

import 'remote_track_scenarios.dart';

void main() {
  IntegrationTestWidgetsFlutterBinding.ensureInitialized();

  testWidgets('a track that arrives while transceivers are listed',
      (tester) async {
    await tester.runAsync(() async {
      expect(await addTracksWhileListingTransceivers(), 4);
    });
  });

  testWidgets('a transceiver is found after others were listed',
      (tester) async {
    await tester.runAsync(() async {
      expect(await turnTransceiversAfterAListing(), 0);
    });
  });

  testWidgets('connections that end while their statistics are read',
      (tester) async {
    await tester.runAsync(() async {
      final (asked, answered, _) = await endConnectionsWhileReadingStatistics();
      expect(answered, asked);
    });
  });

  testWidgets('connections that close while transceivers are added',
      (tester) async {
    await tester.runAsync(() async {
      final (asked, answered, _) = await closeConnectionsWhileAdding();
      expect(answered, asked);
    });
  });

  testWidgets('nothing is left of a call that ended', (tester) async {
    await tester.runAsync(() async {
      expect(await soundsLeftOfEndedCalls(), 0);
    });
  }, skip: !Platform.isLinux && !Platform.isWindows);

  // Needs a microphone and, on Android, the permission for it.
  testWidgets('a track that was removed and added again has its own statistics',
      (tester) async {
    await tester.runAsync(() async {
      final (before, after) = await packetRatesOfATrackAddedAgain();
      expect(before, greaterThan(0));
      expect(after, greaterThan(0));
    });
  });

  testWidgets('a moved track has its own statistics before the answer',
      (tester) async {
    await tester.runAsync(() async {
      final (before, between) = await packetsOfATrackMovedByAnOffer();
      expect(before, greaterThan(0));
      expect(between, 0);
    });
  });

  testWidgets('two receivers with one id each have their own media',
      (tester) async {
    await tester.runAsync(() async {
      for (final own in await receiversThatShareAnId()) {
        expect(own.counted, {own.section});
        expect(own.opened, isTrue);
      }
    });
  });

  // Needs a microphone that hears something.
  testWidgets('of two tracks with one id only the chosen one falls silent',
      (tester) async {
    await tester.runAsync(() async {
      expect(await soundOfTracksThatShareAnId(), {
        'at first': (true, true),
        'theirs at volume 0': (false, true),
        'theirs disabled': (false, true),
        'mine at volume 0': (true, false),
        'mine disabled': (true, false),
        'all on again': (true, true),
        'mine gone, theirs at volume 0': (false, false),
      });
    });
  });

  // Newer versions of WebRTC may announce the track again for its stream.
  testWidgets('a track that gains a stream later still obeys its first event',
      (tester) async {
    await tester.runAsync(() async {
      final (without, withStream, heard) = await trackThatGainsAStream();
      expect(without, 1);
      expect(withStream, lessThanOrEqualTo(1));
      expect(heard, [true, false, true]);
    });
  });

  testWidgets('a picture stays when another track with its id comes',
      (tester) async {
    await tester.runAsync(() async {
      final (before, after) = await pictureOfATrackThatSharesItsId();
      expect(before, greaterThan(0));
      expect(after, before);
    });
  }, skip: Platform.isLinux);
}
