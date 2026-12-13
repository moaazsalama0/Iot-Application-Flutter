// Smart Parking (contract section 6.3), same behaviour as the real board:
// 3 ultrasonic spaces with red/green LED pairs, a gate IR, a servo barrier
// that opens for a car when a space is free and closes gateCloseDelay s
// after the gate is clear, and an LCD ("PARKING FULL" / "Free spaces: N/3").

import { SimulatedModule, randomDelayMillis } from './simulated-module.js';

const SLOT_COUNT = 3;

// Distances the simulated ultrasonic sensors report (cm).
const EMPTY_DISTANCE_CM = 30;
const CAR_DISTANCE_CM = 4;

// A waiting car gives up after this long if the barrier never opens.
const CAR_GIVES_UP_AFTER_MILLIS = 20000;

// Time a car needs to drive from the open barrier into a space.
const CAR_DRIVE_IN_MILLIS = 2000;

export class ParkingModule extends SimulatedModule {
  constructor(database) {
    super(
      database,
      'parking_module',
      { name: 'Smart Parking', owner: 'Simulator', type: 'parking', firmware: 'sim-2.0' },
      { occupiedDistance: 8, gateCloseDelay: 3 },
    );

    // The "real world" the sensors look at.
    this.carParkedInSlot = [false, false, false];
    this.carWaitingAtGate = false;
    this.carWaitingSince = 0;
    this.carDrivesInAt = null;

    // The barrier (actuator) and when a car was last seen at the gate.
    this.gateIsOpen = false;
    this.lastCarAtGateAt = 0;

    this.nextRandomEventAt = Date.now() + randomDelayMillis(8, 15);
  }

  // ---------------------------------------------------------------------------
  // World events (random, or triggered from the keyboard)
  // ---------------------------------------------------------------------------

  carArrivesAtGate() {
    if (this.carWaitingAtGate) {
      this.log('a car is already waiting at the gate');
      return;
    }
    this.carWaitingAtGate = true;
    this.carWaitingSince = Date.now();
    this.log('a car arrived at the gate');
  }

  randomCarLeaves() {
    const parkedSlotIndexes = [];
    for (let slotIndex = 0; slotIndex < SLOT_COUNT; slotIndex++) {
      if (this.carParkedInSlot[slotIndex]) {
        parkedSlotIndexes.push(slotIndex);
      }
    }
    if (parkedSlotIndexes.length === 0) {
      this.log('no parked car can leave');
      return;
    }
    const leavingSlotIndex = parkedSlotIndexes[Math.floor(Math.random() * parkedSlotIndexes.length)];
    this.carParkedInSlot[leavingSlotIndex] = false;
    this.log(`the car in space ${leavingSlotIndex + 1} left`);
  }

  runRandomEvent() {
    const parkedCarCount = this.carParkedInSlot.filter((isParked) => isParked).length;
    const carShouldArrive = parkedCarCount === 0 || Math.random() < 0.55;
    if (carShouldArrive && !this.carWaitingAtGate) {
      this.carArrivesAtGate();
    } else {
      this.randomCarLeaves();
    }
  }

  // ---------------------------------------------------------------------------
  // Barrier
  // ---------------------------------------------------------------------------

  setBarrier(shouldBeOpen) {
    if (this.gateIsOpen !== shouldBeOpen) {
      this.log(`barrier ${shouldBeOpen ? 'OPEN' : 'CLOSED'}`);
    }
    this.gateIsOpen = shouldBeOpen;
    if (!shouldBeOpen) {
      // Like the board: once closed, put an app OPEN command back to CLOSED.
      this.resetCommand('gate', 'CLOSED');
    }
  }

  handleCommand(commandName, commandValue) {
    if (commandName !== 'gate') {
      this.log(`ignored command ${commandName} (only "gate" can be commanded)`);
      return;
    }
    if (commandValue === 'OPEN') {
      // Closes by the normal rule, gateCloseDelay after the gate is clear.
      this.lastCarAtGateAt = Date.now();
      this.setBarrier(true);
    } else if (commandValue === 'CLOSED') {
      this.setBarrier(false);
    }
  }

  // ---------------------------------------------------------------------------
  // Main loop (once per second)
  // ---------------------------------------------------------------------------

  tick(nowMillis) {
    if (nowMillis >= this.nextRandomEventAt) {
      this.runRandomEvent();
      this.nextRandomEventAt = nowMillis + randomDelayMillis(15, 30);
    }

    // 1. Read the "sensors" and work out occupancy, like the ESP32 does.
    const occupiedDistance = this.settings.occupiedDistance;
    const slotDistances = [];
    const slotOccupied = [];
    let freeSlots = 0;
    for (let slotIndex = 0; slotIndex < SLOT_COUNT; slotIndex++) {
      const distance = this.carParkedInSlot[slotIndex] ? CAR_DISTANCE_CM : EMPTY_DISTANCE_CM;
      const isOccupied = distance < occupiedDistance;
      slotDistances.push(distance);
      slotOccupied.push(isOccupied);
      if (!isOccupied) {
        freeSlots++;
      }
    }
    const carAtGate = this.carWaitingAtGate;
    if (carAtGate) {
      this.lastCarAtGateAt = nowMillis;
    }

    // 2. Automation: open for a car when a space is free, close after the gate is clear.
    if (carAtGate && freeSlots > 0) {
      this.setBarrier(true);
    }
    const gateClearForMillis = nowMillis - this.lastCarAtGateAt;
    if (this.gateIsOpen && !carAtGate && gateClearForMillis > this.settings.gateCloseDelay * 1000) {
      this.setBarrier(false);
    }

    // 3. The world reacts: the car drives in through the open barrier, or gives up.
    this.moveWaitingCar(nowMillis, freeSlots);

    // 4. Alerts (each sent once while its condition lasts).
    this.updateAlertCondition('parkingFull', freeSlots === 0, 'info', 'All 3 parking spaces are occupied');
    this.updateAlertCondition(
      'gateBlocked',
      carAtGate && freeSlots === 0,
      'warning',
      'A car is waiting at the gate but the parking is full',
    );

    // 5. Report everything to Firebase.
    this.writeSensors({
      slot1Distance: slotDistances[0],
      slot2Distance: slotDistances[1],
      slot3Distance: slotDistances[2],
      slot1Occupied: slotOccupied[0],
      slot2Occupied: slotOccupied[1],
      slot3Occupied: slotOccupied[2],
      carAtGate,
      freeSlots,
    });
    this.writeActuators({
      slot1Led: slotOccupied[0] ? 'RED' : 'GREEN',
      slot2Led: slotOccupied[1] ? 'RED' : 'GREEN',
      slot3Led: slotOccupied[2] ? 'RED' : 'GREEN',
      gate: this.gateIsOpen ? 'OPEN' : 'CLOSED',
      lcdText: lcdTextFor(freeSlots),
    });
  }

  moveWaitingCar(nowMillis, freeSlots) {
    if (!this.carWaitingAtGate) {
      return;
    }

    const canDriveIn = this.gateIsOpen && freeSlots > 0;
    if (canDriveIn && this.carDrivesInAt === null) {
      this.carDrivesInAt = nowMillis + CAR_DRIVE_IN_MILLIS;
    }

    if (this.carDrivesInAt !== null && nowMillis >= this.carDrivesInAt) {
      const freeSlotIndex = this.carParkedInSlot.indexOf(false);
      if (freeSlotIndex >= 0) {
        this.carParkedInSlot[freeSlotIndex] = true;
        this.log(`the car parked in space ${freeSlotIndex + 1}`);
      }
      this.carWaitingAtGate = false;
      this.carDrivesInAt = null;
      return;
    }

    const waitedMillis = nowMillis - this.carWaitingSince;
    if (!this.gateIsOpen && waitedMillis > CAR_GIVES_UP_AFTER_MILLIS) {
      this.carWaitingAtGate = false;
      this.carDrivesInAt = null;
      this.log('the waiting car gave up and drove away');
    }
  }
}

/** LCD first line for a number of free spaces (contract section 6.3). */
function lcdTextFor(freeSlots) {
  if (freeSlots <= 0) {
    return 'PARKING FULL';
  }
  return `Free spaces: ${freeSlots}/${SLOT_COUNT}`;
}
