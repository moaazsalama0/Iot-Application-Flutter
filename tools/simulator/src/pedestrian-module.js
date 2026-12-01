// Pedestrian Crossing (contract section 6.1): a cross button and a pedestrian
// sensor start the crossing sequence: cars YELLOW -> RED, people WALK, then back.

import { SimulatedModule, randomDelayMillis } from './simulated-module.js';

// Fixed on the ESP32 (not a setting), as agreed in the contract.
const YELLOW_DURATION_MILLIS = 3000;

// Short pause with cars still RED after WALK ends, so nobody is left on the road.
const CLEARING_DURATION_MILLIS = 1000;

// How long a pressed button / a detected pedestrian stays "true".
const BUTTON_PRESS_MILLIS = 1500;
const PEDESTRIAN_WAITS_MILLIS = 5000;

// The phases of the crossing.
const CARS_GREEN = 'CARS_GREEN';
const CARS_YELLOW = 'CARS_YELLOW';
const PEOPLE_WALKING = 'PEOPLE_WALKING';
const CLEARING = 'CLEARING';

export class PedestrianModule extends SimulatedModule {
  constructor(database) {
    super(
      database,
      'pedestrian_module',
      { name: 'Pedestrian Crossing', owner: 'Simulator', type: 'pedestrian', firmware: 'sim-1.0' },
      { autoMode: true, crossingTime: 10 },
    );

    this.phase = CARS_GREEN;
    this.phaseEndsAt = null;

    this.buttonPressedUntil = 0;
    this.pedestrianWaitingUntil = 0;
    this.nextPedestrianAt = Date.now() + randomDelayMillis(10, 20);
  }

  // ---------------------------------------------------------------------------
  // World events (random, or triggered from the keyboard)
  // ---------------------------------------------------------------------------

  pressCrossButton() {
    this.buttonPressedUntil = Date.now() + BUTTON_PRESS_MILLIS;
    this.log('the cross button was pressed');
  }

  pedestrianArrives() {
    this.pedestrianWaitingUntil = Date.now() + PEDESTRIAN_WAITS_MILLIS;
    this.log('a pedestrian is waiting at the crossing');
  }

  // ---------------------------------------------------------------------------
  // Crossing sequence
  // ---------------------------------------------------------------------------

  changePhase(newPhase, nowMillis, durationMillis) {
    this.phase = newPhase;
    this.phaseEndsAt = durationMillis === null ? null : nowMillis + durationMillis;
    this.log(`phase: ${newPhase}`);
  }

  startCrossing(nowMillis) {
    if (this.phase !== CARS_GREEN) {
      return;
    }
    this.changePhase(CARS_YELLOW, nowMillis, YELLOW_DURATION_MILLIS);
  }

  stopWalking(nowMillis) {
    if (this.phase !== PEOPLE_WALKING) {
      return;
    }
    this.changePhase(CLEARING, nowMillis, CLEARING_DURATION_MILLIS);
  }

  handleCommand(commandName, commandValue) {
    if (commandName !== 'walkSignal') {
      this.log(`ignored command ${commandName} (only "walkSignal" can be commanded)`);
      return;
    }
    if (commandValue === 'WALK') {
      this.startCrossing(Date.now());
    } else if (commandValue === 'STOP') {
      this.stopWalking(Date.now());
    }
  }

  advancePhase(nowMillis) {
    const phaseIsOver = this.phaseEndsAt !== null && nowMillis >= this.phaseEndsAt;
    if (!phaseIsOver) {
      return;
    }

    if (this.phase === CARS_YELLOW) {
      // In auto mode WALK ends after crossingTime; in manual mode it waits for a STOP command.
      const walkDuration = this.autoMode ? this.settings.crossingTime * 1000 : null;
      this.changePhase(PEOPLE_WALKING, nowMillis, walkDuration);
      // The waiting people are now crossing, so the request is served.
      this.buttonPressedUntil = 0;
      this.pedestrianWaitingUntil = 0;
    } else if (this.phase === PEOPLE_WALKING) {
      this.changePhase(CLEARING, nowMillis, CLEARING_DURATION_MILLIS);
    } else if (this.phase === CLEARING) {
      this.changePhase(CARS_GREEN, nowMillis, null);
      this.resetCommand('walkSignal', 'STOP');
    }
  }

  // ---------------------------------------------------------------------------
  // Main loop (once per second)
  // ---------------------------------------------------------------------------

  tick(nowMillis) {
    if (nowMillis >= this.nextPedestrianAt) {
      this.pedestrianArrives();
      this.nextPedestrianAt = nowMillis + randomDelayMillis(40, 80);
    }

    const crossRequest = nowMillis < this.buttonPressedUntil;
    const pedestrianDetected = nowMillis < this.pedestrianWaitingUntil;

    if (this.autoMode && (crossRequest || pedestrianDetected)) {
      this.startCrossing(nowMillis);
    }
    this.advancePhase(nowMillis);

    let carLight = 'RED';
    if (this.phase === CARS_GREEN) {
      carLight = 'GREEN';
    } else if (this.phase === CARS_YELLOW) {
      carLight = 'YELLOW';
    }
    const walkSignal = this.phase === PEOPLE_WALKING ? 'WALK' : 'STOP';

    this.writeSensors({ crossRequest, pedestrianDetected });
    this.writeActuators({ walkSignal, carLight });
  }
}
