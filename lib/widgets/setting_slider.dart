// SettingSlider: changes one numeric setting of a module, e.g. the crossing time.
// The value is saved once, when the user lets go, not on every step of the drag.

import 'package:material_ui/material_ui.dart';

class SettingSlider extends StatefulWidget {
  final String label;
  final String unit;

  /// The value stored in the database right now.
  final double savedValue;

  final double minValue;
  final double maxValue;

  /// Distance between two slider steps.
  final double stepSize;

  /// Saves the new value. It must handle its own errors.
  final Future<void> Function(double newValue) onSave;

  const SettingSlider({
    super.key,
    required this.label,
    required this.unit,
    required this.savedValue,
    required this.minValue,
    required this.maxValue,
    required this.onSave,
    this.stepSize = 1,
  });

  @override
  State<SettingSlider> createState() => _SettingSliderState();
}

class _SettingSliderState extends State<SettingSlider> {
  /// The value under the user's finger. Null when the saved value is shown.
  double? _draggedValue;

  Future<void> _saveValue(double newValue) async {
    await widget.onSave(newValue);
    if (!mounted) {
      return;
    }
    // Show the database value again, also when saving failed.
    // If the user already started a new drag, keep following the finger.
    if (_draggedValue == newValue) {
      setState(() => _draggedValue = null);
    }
  }

  @override
  Widget build(BuildContext context) {
    final currentValue = _draggedValue ?? widget.savedValue;
    final sliderValue = currentValue.clamp(widget.minValue, widget.maxValue).toDouble();
    final stepCount = ((widget.maxValue - widget.minValue) / widget.stepSize).round();

    return Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        Text(
          '${widget.label}: ${currentValue.round()} ${widget.unit}',
          style: Theme.of(context).textTheme.titleSmall,
        ),
        Slider(
          value: sliderValue,
          min: widget.minValue,
          max: widget.maxValue,
          divisions: stepCount,
          label: '${sliderValue.round()} ${widget.unit}',
          onChanged: (newValue) => setState(() => _draggedValue = newValue),
          onChangeEnd: _saveValue,
        ),
      ],
    );
  }
}
