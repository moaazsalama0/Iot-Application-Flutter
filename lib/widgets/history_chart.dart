// HistoryChart: draws a list of HistoryReading as a step line chart.
// It only draws; getting the readings is HistoryService's job.
// Example (inside a StreamBuilder on HistoryService.watchRecentReadings):
//   HistoryChart(readings: readings, minY: 0, maxY: 3)

import 'package:fl_chart/fl_chart.dart';
import 'package:material_ui/material_ui.dart';

import '../models/history_reading.dart';

class HistoryChart extends StatelessWidget {
  final List<HistoryReading> readings;
  final double minY;
  final double maxY;

  /// Draws steps (good for counts like free slots) instead of slopes between readings.
  final bool stepped;

  const HistoryChart({
    super.key,
    required this.readings,
    required this.minY,
    required this.maxY,
    this.stepped = true,
  });

  @override
  Widget build(BuildContext context) {
    if (readings.isEmpty) {
      return const SizedBox(
        height: 160,
        child: Center(child: Text('No history yet. Readings are saved every minute.')),
      );
    }

    final lineColor = Theme.of(context).colorScheme.primary;
    final firstTimestampMillis = readings.first.timestampMillis;

    // x = minutes since the first reading, y = the reading's value.
    final chartPoints = <FlSpot>[];
    for (final reading in readings) {
      final minutesSinceFirst = (reading.timestampMillis - firstTimestampMillis) / 60000;
      chartPoints.add(FlSpot(minutesSinceFirst, reading.value));
    }

    return SizedBox(
      height: 160,
      child: LineChart(
        LineChartData(
          minY: minY,
          maxY: maxY,
          lineBarsData: [
            LineChartBarData(
              spots: chartPoints,
              isStepLineChart: stepped,
              color: lineColor,
              barWidth: 2,
              dotData: const FlDotData(show: false),
              belowBarData: BarAreaData(show: true, color: lineColor.withValues(alpha: 0.15)),
            ),
          ],
          gridData: const FlGridData(drawVerticalLine: false, horizontalInterval: 1),
          borderData: FlBorderData(show: false),
          titlesData: FlTitlesData(
            topTitles: const AxisTitles(),
            rightTitles: const AxisTitles(),
            leftTitles: const AxisTitles(
              sideTitles: SideTitles(showTitles: true, interval: 1, reservedSize: 28),
            ),
            bottomTitles: AxisTitles(
              sideTitles: SideTitles(
                showTitles: true,
                reservedSize: 24,
                // Skip the label at the very right edge; it would overlap the one before it.
                maxIncluded: false,
                getTitlesWidget: (minutesSinceFirst, titleMeta) {
                  final labelMillis = firstTimestampMillis + (minutesSinceFirst * 60000).round();
                  return SideTitleWidget(
                    meta: titleMeta,
                    child: Text(_formatClockTime(labelMillis), style: const TextStyle(fontSize: 10)),
                  );
                },
              ),
            ),
          ),
        ),
      ),
    );
  }

  /// "14:05" style label for a timestamp.
  static String _formatClockTime(int timestampMillis) {
    final time = DateTime.fromMillisecondsSinceEpoch(timestampMillis);
    final hours = time.hour.toString().padLeft(2, '0');
    final minutes = time.minute.toString().padLeft(2, '0');
    return '$hours:$minutes';
  }
}
