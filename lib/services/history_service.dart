// HistoryService: recent readings of a sensor, for charts (bonus feature).
// The ESP32 pushes a reading every 30 seconds to history/{moduleId}/{sensorName}
// (see docs/data_contract.md section 3). The app only reads them.

import 'dart:async';

import 'package:firebase_database/firebase_database.dart';

import '../models/firebase_value_helpers.dart';
import '../models/history_reading.dart';
import '../models/history_window.dart';

class HistoryService {
  /// How far back a chart looks by default.
  static const Duration defaultWindowLength = Duration(minutes: 10);

  /// How often the window moves forward when no new reading arrives.
  static const Duration refreshInterval = Duration(seconds: 10);

  /// Newest readings downloaded. 10 minutes needs about 20; the rest is spare
  /// for the simulator's faster demo mode (one reading every 5 s or more).
  static const int downloadLimit = 130;

  final FirebaseDatabase _database;

  HistoryService({FirebaseDatabase? database})
      : _database = database ?? FirebaseDatabase.instance;

  /// The readings of the last [windowLength], updated live.
  /// Times are compared in server time, so a wrong phone clock does not matter.
  /// Example: watchLatestWindow(ModuleIds.parking, ParkingKeys.freeSlots)
  Stream<HistoryWindow> watchLatestWindow(
    String moduleId,
    String sensorName, {
    Duration windowLength = defaultWindowLength,
  }) {
    final sensorHistoryRef = _database.ref('history').child(moduleId).child(sensorName);
    final newestReadingsQuery =
        sensorHistoryRef.orderByChild('timestamp').limitToLast(downloadLimit);

    late StreamController<HistoryWindow> controller;
    StreamSubscription<DatabaseEvent>? readingsSubscription;
    StreamSubscription<DatabaseEvent>? offsetSubscription;
    Timer? refreshTimer;

    List<HistoryReading>? downloadedReadings; // null until the first download finishes
    var serverTimeOffsetMillis = 0;

    void emitWindow() {
      final allReadings = downloadedReadings;
      if (allReadings == null) {
        return;
      }
      final phoneNowMillis = DateTime.now().millisecondsSinceEpoch;
      final latestWindow = HistoryWindow.latest(
        allReadings: allReadings,
        serverNowMillis: phoneNowMillis + serverTimeOffsetMillis,
        length: windowLength,
      );
      controller.add(latestWindow);
    }

    void handleReadingsEvent(DatabaseEvent event) {
      final newReadings = <HistoryReading>[];
      for (final rawReading in readMap(event.snapshot.value).values) {
        newReadings.add(HistoryReading.fromFirebase(rawReading));
      }
      downloadedReadings = newReadings;
      emitWindow();
    }

    void handleOffsetEvent(DatabaseEvent event) {
      serverTimeOffsetMillis = readInt(event.snapshot.value) ?? 0;
      emitWindow();
    }

    // Broadcast: the chart can stop and start listening again when it scrolls off screen.
    controller = StreamController<HistoryWindow>.broadcast(
      onListen: () {
        offsetSubscription =
            _database.ref('.info/serverTimeOffset').onValue.listen(handleOffsetEvent);
        readingsSubscription =
            newestReadingsQuery.onValue.listen(handleReadingsEvent, onError: controller.addError);
        refreshTimer = Timer.periodic(refreshInterval, (_) => emitWindow());
      },
      onCancel: () {
        refreshTimer?.cancel();
        readingsSubscription?.cancel();
        offsetSubscription?.cancel();
      },
    );

    return controller.stream;
  }
}
