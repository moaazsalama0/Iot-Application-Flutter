// Smart Street Lighting (contract section 6.2): an analog IR distance sensor
// detects near vehicles and switches the street light on, then off after a delay.

import { SimulatedModule, randomDelayMillis } from './simulated-module.js';

// What the IR sensor reports when nothing is in front of it (its maximum range, cm).
const NOTHING_NEAR_DISTANCE_CM = 80;

// Closest a passing car gets to the sensor (cm), and how long the pass takes.
const CLOSEST_CAR_DISTANCE_CM = 12;
const CAR_PASS_DURATION_MILLIS = 6000;

export class LightingModule extends SimulatedModule {
  constructor(database) {
    super(
      database,
      'lighting_module',
      { name: 'Smart Street Lighting', owner: 'Simulator', type: 'lighting', firmware: 'sim-1.0' },
      { autoMode: true, nearThreshold: 20, lightOffDelay: 5 },
    );

    this.carPassStartedAt = null;
    this.nextCarAt = Date.now() + randomDelayMillis(5, 10);

    this.lightIsOn = false;
    this.lastVehicleNearAt = 0;
  }

  /** A car drives past the sensor (random, or from the keyboard). */
  startCarPass() {
    if (this.carPassStartedAt !== null) {
      return;
    }
    this.carPassStartedAt = Date.now();
    this.log('a car is passing the street light');
  }

  /** Distance the IR sensor sees right now. */
  measureVehicleDistance(nowMillis) {
    if (this.carPassStartedAt === null) {
      return NOTHING_NEAR_DISTANCE_CM;
    }

    const passProgress = (nowMillis - this.carPassStartedAt) / CAR_PASS_DURATION_MILLIS;
    if (passProgress >= 1) {
      this.carPassStartedAt = null;
      return NOTHING_NEAR_DISTANCE_CM;
    }

    // The car comes closer, is closest halfway through, then drives away.
    const closeness = Math.sin(Math.PI * passProgress);
    const distance = NOTHING_NEAR_DISTANCE_CM - (NOTHING_NEAR_DISTANCE_CM - CLOSEST_CAR_DISTANCE_CM) * closeness;
    return Math.round(distance * 10) / 10;
  }

  setLight(turnOn) {
    if (this.lightIsOn !== turnOn) {
      this.log(`street light ${turnOn ? 'ON' : 'OFF'}`);
    }
    this.lightIsOn = turnOn;
  }

  handleCommand(commandName, commandValue) {
    if (commandName !== 'streetLight') {
      this.log(`ignored command ${commandName} (only "streetLight" can be commanded)`);
      return;
    }
    if (this.autoMode) {
      this.log('streetLight command noted; it applies when autoMode is turned off');
      return;
    }
    this.setLight(commandValue === 'ON');
  }

  onSettingsChanged() {
    // Switching to manual mode applies the app's last streetLight command.
    const lastLightCommand = this.lastSeenCommands.streetLight;
    if (!this.autoMode && lastLightCommand !== undefined) {
      this.setLight(lastLightCommand === 'ON');
    }
  }

  tick(nowMillis) {
    if (nowMillis >= this.nextCarAt) {
      this.startCarPass();
      this.nextCarAt = nowMillis + randomDelayMillis(20, 40);
    }

    const vehicleDistance = this.measureVehicleDistance(nowMillis);

    if (this.autoMode) {
      const vehicleIsNear = vehicleDistance < this.settings.nearThreshold;
      if (vehicleIsNear) {
        this.lastVehicleNearAt = nowMillis;
        this.setLight(true);
      } else if (this.lightIsOn) {
        const millisSinceVehicle = nowMillis - this.lastVehicleNearAt;
        if (millisSinceVehicle > this.settings.lightOffDelay * 1000) {
          this.setLight(false);
        }
      }
    }

    this.writeSensors({ vehicleDistance });
    this.writeActuators({ streetLight: this.lightIsOn ? 'ON' : 'OFF' });
  }
}
