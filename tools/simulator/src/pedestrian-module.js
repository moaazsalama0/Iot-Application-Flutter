// Pedestrian Crossing (contract section 6.1), same phases as the real board:
// cars GREEN (at least 10 s) -> car green BLINKING 3 s -> all RED 1 s ->
// WALK crossingTime (longer while someone is seen, max 15 s) ->
// walk BLINKING 3 s -> all RED 1.5 s -> cars GREEN.

import { SimulatedModule, randomDelayMillis } from './simulated-module.js';

// Fixed on the ESP32 (same values as smart_road_firebase.ino).
const CAR_MIN_GREEN_MILLIS = 10000;
const CAR_BLINK_MILLIS = 3000;
const ALL_RED_MILLIS = 1000;
const WALK_MAX_MILLIS = 15000;
const PED_BLINK_MILLIS = 3000;
const CLEAR_RED_MILLIS = 1500;

// How long a simulated pedestrian stands in front of the IR sensor.
const PEDESTRIAN_SEEN_MILLIS = 6000;

// The phases of the crossing.
const CARS_GO = 'CARS_GO';
const CARS_WARN = 'CARS_WARN';
const ALL_RED_BEFORE = 'ALL_RED_BEFORE';
const WALK = 'WALK';
const WALK_WARN = 'WALK_WARN';
const ALL_RED_AFTER = 'ALL_RED_AFTER';

export class PedestrianModule extends SimulatedModule {
  constructor(database) {
    super(
      database,
      'pedestrian_module',
      { name: 'Pedestrian Crossing', owner: 'Simulator', type: 'pedestrian', firmware: 'sim-2.0' },
      { crossingTime: 7 },
    );

    this.phase = CARS_GO;
    this.phaseStartedAt = Date.now();
    this.requestPending = false;

    this.pedestrianSeenUntil = 0;
    this.nextPedestrianAt = Date.now() + randomDelayMillis(10, 20);
  }

  // ---------------------------------------------------------------------------
  // World events (random, or triggered from the keyboard)
  // ---------------------------------------------------------------------------

  pressCrossButton() {
    this.log('the cross button was pressed');
    this.addRequest('button');
  }

  pedestrianArrives() {
    this.pedestrianSeenUntil = Date.now() + PEDESTRIAN_SEEN_MILLIS;
    this.log('a pedestrian is seen by the crossing IR');
  }

  addRequest(source) {
    const carsStillGo = this.phase === CARS_GO || this.phase === CARS_WARN;
    if (!carsStillGo || this.requestPending) {
      return;
    }
    this.requestPending = true;
    this.log(`crossing request from ${source}`);
  }

  handleCommand(commandName, commandValue) {
    if (commandName !== 'walkSignal') {
      this.log(`ignored command ${commandName} (only "walkSignal" = WALK can be sent)`);
      return;
    }
    if (commandValue === 'WALK') {
      this.addRequest('app');
      // Like the board: the request is taken, so the command goes back to STOP.
      this.resetCommand('walkSignal', 'STOP');
    }
  }

  // ---------------------------------------------------------------------------
  // Phases
  // ---------------------------------------------------------------------------

  enterPhase(newPhase, nowMillis) {
    this.phase = newPhase;
    this.phaseStartedAt = nowMillis;
    this.log(`phase: ${newPhase}`);
  }

  advancePhase(nowMillis, pedestrianSeen) {
    const timeInPhase = nowMillis - this.phaseStartedAt;
    const walkMillis = this.settings.crossingTime * 1000;

    if (this.phase === CARS_GO && this.requestPending && timeInPhase >= CAR_MIN_GREEN_MILLIS) {
      this.enterPhase(CARS_WARN, nowMillis);
    } else if (this.phase === CARS_WARN && timeInPhase >= CAR_BLINK_MILLIS) {
      this.enterPhase(ALL_RED_BEFORE, nowMillis);
    } else if (this.phase === ALL_RED_BEFORE && timeInPhase >= ALL_RED_MILLIS) {
      this.requestPending = false;
      this.enterPhase(WALK, nowMillis);
    } else if (this.phase === WALK) {
      const walkIsOver = timeInPhase >= WALK_MAX_MILLIS || (timeInPhase >= walkMillis && !pedestrianSeen);
      if (walkIsOver) {
        this.enterPhase(WALK_WARN, nowMillis);
      }
    } else if (this.phase === WALK_WARN && timeInPhase >= PED_BLINK_MILLIS) {
      this.enterPhase(ALL_RED_AFTER, nowMillis);
    } else if (this.phase === ALL_RED_AFTER && timeInPhase >= CLEAR_RED_MILLIS) {
      this.enterPhase(CARS_GO, nowMillis);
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

    const pedestrianSeen = nowMillis < this.pedestrianSeenUntil;
    if (pedestrianSeen) {
      this.addRequest('IR sensor');
    }
    this.advancePhase(nowMillis, pedestrianSeen);

    let carLight = 'RED';
    if (this.phase === CARS_GO) {
      carLight = 'GREEN';
    } else if (this.phase === CARS_WARN) {
      carLight = 'BLINKING';
    }

    let walkSignal = 'STOP';
    if (this.phase === WALK) {
      walkSignal = 'WALK';
    } else if (this.phase === WALK_WARN) {
      walkSignal = 'BLINKING';
    }

    this.writeSensors({ crossRequest: this.requestPending, pedestrianDetected: pedestrianSeen });
    this.writeActuators({ carLight, walkSignal });
  }
}
