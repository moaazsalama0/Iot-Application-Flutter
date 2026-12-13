// Names and values from docs/data_contract.md, section 6 (matches the real hardware).
// Use these constants instead of typing strings like 'walkSignal' by hand:
// a typo in a key is silently rejected by the database rules.

/// The moduleId of each hardware module.
class ModuleIds {
  static const String pedestrian = 'pedestrian_module';
  static const String lighting = 'lighting_module';
  static const String parking = 'parking_module';

  static const List<String> all = [pedestrian, lighting, parking];
}

/// Values shared by several modules.
class CommonKeys {
  /// Setting (lighting only): true = automatic, false = the app's streetLight command decides.
  static const String autoMode = 'autoMode';

  static const String on = 'ON';
  static const String off = 'OFF';
  static const String blinking = 'BLINKING';
}

/// 6.1 Pedestrian Crossing (always automatic).
class PedestrianKeys {
  // sensors
  static const String crossRequest = 'crossRequest';
  static const String pedestrianDetected = 'pedestrianDetected';

  // actuators (reported by the ESP32)
  static const String carLight = 'carLight'; // GREEN / BLINKING / RED
  static const String green = 'GREEN';
  static const String red = 'RED';
  static const String walkSignal = 'walkSignal'; // STOP / WALK / BLINKING
  static const String walk = 'WALK';
  static const String stop = 'STOP';

  // command: write walkSignal = WALK to ask for a crossing (like the button)

  // settings
  static const String crossingTime = 'crossingTime';
  static const double defaultCrossingTime = 7; // seconds
  static const double minCrossingTime = 3;
  static const double maxCrossingTime = 15; // the ESP32 never shows WALK for longer
}

/// 6.2 Smart Street Lighting (4 lights + LDR).
class LightingKeys {
  static const int lightCount = 4;

  // sensors
  static const String ldrRaw = 'ldrRaw';
  static const String isNight = 'isNight';
  static String lightDetected(int lightNumber) => 'light${lightNumber}Detected';

  // actuators: brightness 0 / 20 / 100 (%)
  static String lightLevel(int lightNumber) => 'light${lightNumber}Level';

  // command (only used when autoMode is false): ON / OFF for all 4 lights
  static const String streetLight = 'streetLight';

  // settings
  static const String nightThreshold = 'nightThreshold';
  static const String lightOffDelay = 'lightOffDelay';
}

/// 6.3 Smart Parking (always automatic, gate can be opened from the app).
class ParkingKeys {
  static const int slotCount = 3;

  // sensors (slot keys are built from the slot number 1..3)
  static String slotDistance(int slotNumber) => 'slot${slotNumber}Distance';
  static String slotOccupied(int slotNumber) => 'slot${slotNumber}Occupied';
  static const String carAtGate = 'carAtGate';
  static const String freeSlots = 'freeSlots';

  // actuators: slot LED pairs are GREEN (free) / RED (taken)
  static String slotLed(int slotNumber) => 'slot${slotNumber}Led';
  static const String lcdText = 'lcdText';

  /// The text the entrance LCD shows for a number of free spaces.
  static String lcdTextFor(int freeSlotCount) {
    if (freeSlotCount <= 0) {
      return 'PARKING FULL';
    }
    return 'Free spaces: $freeSlotCount/$slotCount';
  }

  // actuator + command, with its values
  static const String gate = 'gate';
  static const String open = 'OPEN';
  static const String closed = 'CLOSED';

  // settings
  static const String occupiedDistance = 'occupiedDistance';
  static const String gateCloseDelay = 'gateCloseDelay';
}

/// 6.4 Alert types.
class AlertTypes {
  static const String parkingFull = 'parkingFull';
  static const String gateBlocked = 'gateBlocked';
  static const String sensorFailure = 'sensorFailure';
}
