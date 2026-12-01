// HistoryService: past readings of a sensor, for charts (bonus feature).
// The ESP32 pushes a reading every minute to history/{moduleId}/{sensorName}
// (see docs/data_contract.md section 3). The app only reads them.

import 'package:firebase_database/firebase_database.dart';

import '../models/firebase_value_helpers.dart';
import '../models/history_reading.dart';

class HistoryService {
  /// How many of the newest readings a chart shows by default.
  static const int defaultReadingLimit = 50;

  final FirebaseDatabase _database;

  HistoryService({FirebaseDatabase? database})
      : _database = database ?? FirebaseDatabase.instance;

  /// The newest readings of one sensor, oldest first (ready to draw left to right).
  /// Updates live when the ESP32 adds a reading.
  /// Example: watchRecentReadings(ModuleIds.parking, ParkingKeys.freeSlots)
  Stream<List<HistoryReading>> watchRecentReadings(
    String moduleId,
    String sensorName, {
    int readingLimit = defaultReadingLimit,
  }) {
    final sensorHistoryRef = _database.ref('history').child(moduleId).child(sensorName);
    final newestReadingsQuery = sensorHistoryRef.orderByChild('timestamp').limitToLast(readingLimit);

    return newestReadingsQuery.onValue.map((event) {
      final readings = <HistoryReading>[];
      final rawReadings = readMap(event.snapshot.value);
      for (final rawReading in rawReadings.values) {
        readings.add(HistoryReading.fromFirebase(rawReading));
      }
      readings.sort((first, second) => first.timestampMillis.compareTo(second.timestampMillis));
      return readings;
    });
  }
}
