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
}
