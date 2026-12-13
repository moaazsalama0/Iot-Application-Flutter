// HistoryWindow: the readings of the last few minutes, plus the time range they cover.
// The range is kept so a chart always shows the full window, even with few readings.

import 'history_reading.dart';

class HistoryWindow {
  /// Readings inside the window, oldest first.
  final List<HistoryReading> readings;

  /// Server times, in milliseconds since epoch.
  final int startMillis;
  final int endMillis;

  const HistoryWindow({
    required this.readings,
    required this.startMillis,
    required this.endMillis,
  });

  /// Keeps only the readings from the last [length] before [serverNowMillis].
  factory HistoryWindow.latest({
    required List<HistoryReading> allReadings,
    required int serverNowMillis,
    required Duration length,
  }) {
    final startMillis = serverNowMillis - length.inMilliseconds;

    final recentReadings = <HistoryReading>[];
    for (final reading in allReadings) {
      final isInsideWindow =
          reading.timestampMillis >= startMillis && reading.timestampMillis <= serverNowMillis;
      if (isInsideWindow) {
        recentReadings.add(reading);
      }
    }
    recentReadings.sort((first, second) => first.timestampMillis.compareTo(second.timestampMillis));

    return HistoryWindow(
      readings: recentReadings,
      startMillis: startMillis,
      endMillis: serverNowMillis,
    );
  }
}
