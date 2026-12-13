// Smart Street Lighting (contract section 6.2), same behaviour as the real board:
// 4 streetlights, each with its own IR, and an LDR deciding day or night.
// Day: all off. Night: each light dim (20%), full (100%) while its IR sees a car,
// staying full lightOffDelay seconds after. autoMode false: the app's streetLight
// command (ON/OFF) sets all 4 lights.

import { SimulatedModule, randomDelayMillis } from './simulated-module.js';

const LIGHT_COUNT = 4;
const DIM_PERCENT = 20;
const FULL_PERCENT = 100;

// Simulated LDR readings (bright light = high value).
const DAY_LDR = 3000;
const NIGHT_LDR = 800;

// A passing car reaches the next streetlight every 1.5 s and is seen for 1 s.
const NEXT_LIGHT_MILLIS = 1500;
const SEEN_BY_IR_MILLIS = 1000;

export class LightingModule extends SimulatedModule {
  constructor(database) {
    super(
      database,
      'lighting_module',
      { name: 'Smart Street Lighting', owner: 'Simulator', type: 'lighting', firmware: 'sim-2.0' },
      { autoMode: true, nightThreshold: 1500, lightOffDelay: 2 },
    );

    // Start at night so the lights are visible in the app.
    this.isDark = true;

    this.carPassStartedAt = null;
    this.nextCarAt = Date.now() + randomDelayMillis(5, 10);

    this.lastSeenAt = [0, 0, 0, 0];
    this.manualLightsOn = false;
  }

  /** A car drives past the 4 streetlights (random, or from the keyboard). */
  startCarPass() {
    if (this.carPassStartedAt !== null) {
      return;
    }
    this.carPassStartedAt = Date.now();
    this.log('a car is driving past the streetlights');
  }

  /** Switches the simulated daylight (keyboard). */
  toggleDayNight() {
    this.isDark = !this.isDark;
    this.log(`it is now ${this.isDark ? 'dark' : 'bright'} outside`);
  }

  /** Which IRs see the passing car right now. */
  readIrSensors(nowMillis) {
    const irSees = [false, false, false, false];
    if (this.carPassStartedAt === null) {
      return irSees;
    }
    const passMillis = nowMillis - this.carPassStartedAt;
    for (let lightIndex = 0; lightIndex < LIGHT_COUNT; lightIndex++) {
      const carReachesLightAt = lightIndex * NEXT_LIGHT_MILLIS;
      const carIsAtLight = passMillis >= carReachesLightAt && passMillis < carReachesLightAt + SEEN_BY_IR_MILLIS;
      irSees[lightIndex] = carIsAtLight;
    }
    if (passMillis > LIGHT_COUNT * NEXT_LIGHT_MILLIS) {
      this.carPassStartedAt = null;
    }
    return irSees;
  }

  handleCommand(commandName, commandValue) {
    if (commandName !== 'streetLight') {
      this.log(`ignored command ${commandName} (only "streetLight" can be commanded)`);
      return;
    }
    this.manualLightsOn = commandValue === 'ON';
    if (this.autoMode) {
      this.log('streetLight command noted; it applies when autoMode is turned off');
    }
  }

  tick(nowMillis) {
    if (nowMillis >= this.nextCarAt) {
      this.startCarPass();
      this.nextCarAt = nowMillis + randomDelayMillis(20, 40);
    }

    const ldrRaw = this.isDark ? NIGHT_LDR : DAY_LDR;
    const isNight = ldrRaw < this.settings.nightThreshold;
    const irSees = this.readIrSensors(nowMillis);

    const sensorValues = { ldrRaw, isNight };
    const actuatorStates = {};
    for (let lightIndex = 0; lightIndex < LIGHT_COUNT; lightIndex++) {
      if (irSees[lightIndex]) {
        this.lastSeenAt[lightIndex] = nowMillis;
      }
      const holdMillis = this.settings.lightOffDelay * 1000;
      const carHeld = irSees[lightIndex] || nowMillis - this.lastSeenAt[lightIndex] < holdMillis;

      let levelPercent = 0;
      if (!this.autoMode) {
        levelPercent = this.manualLightsOn ? FULL_PERCENT : 0;
      } else if (isNight) {
        levelPercent = carHeld ? FULL_PERCENT : DIM_PERCENT;
      }

      const lightNumber = lightIndex + 1;
      sensorValues[`light${lightNumber}Detected`] = carHeld;
      actuatorStates[`light${lightNumber}Level`] = levelPercent;
    }

    this.writeSensors(sensorValues);
    this.writeActuators(actuatorStates);
  }
}
