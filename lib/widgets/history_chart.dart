// HistoryChart: draws a HistoryWindow (the last few minutes) as a step line chart.
// It only draws; getting the readings is HistoryService's job.
// Example (inside a StreamBuilder on HistoryService.watchLatestWindow):
//   HistoryChart(historyWindow: historyWindow, minY: 0, maxY: 3)

import 'package:fl_chart/fl_chart.dart';
import 'package:material_ui/material_ui.dart';

import '../models/history_window.dart';

class HistoryChart extends StatelessWidget {
  /// Minutes between two labels on the time axis.
  static const double timeLabelInterval = 2;

  final HistoryWindow historyWindow;
  final double minY;
  final double maxY;

  /// Draws steps (good for counts like free slots) instead of slopes between readings.
  final bool stepped;

  const HistoryChart({
    super.key,
    required this.historyWindow,
    required this.minY,
    required this.maxY,
    this.stepped = true,
  });

  @override
  Widget build(BuildContext context) {
    final startMillis = historyWindow.startMillis;
    final windowMinutes = (historyWindow.endMillis - startMillis) / 60000;

    if (historyWindow.readings.isEmpty) {
      return SizedBox(
        height: 160,
        child: Center(child: Text('No readings in the last ${windowMinutes.round()} minutes.')),
      );
    }

    final lineColor = Theme.of(context).colorScheme.primary;

    // x = minutes since the start of the window, y = the reading's value.
    final chartPoints = <FlSpot>[];
    for (final reading in historyWindow.readings) {
      final minutesSinceStart = (reading.timestampMillis - startMillis) / 60000;
      chartPoints.add(FlSpot(minutesSinceStart, reading.value));
    }

    return SizedBox(
      height: 160,
      child: LineChart(
        LineChartData(
          minX: 0,
          maxX: windowMinutes,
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
                interval: timeLabelInterval,
                reservedSize: 24,
                // Skip the label at the very right edge; it would overlap the one before it.
                maxIncluded: false,
                getTitlesWidget: (minutesSinceStart, titleMeta) {
                  final labelMillis = startMillis + (minutesSinceStart * 60000).round();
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
