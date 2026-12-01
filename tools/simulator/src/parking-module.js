// Smart Parking (contract section 6.3): 3 slots with ultrasonic sensors and LEDs,
// an ultrasonic sensor at the gate, a servo gate and an LCD at the entrance.

import { SimulatedModule, randomDelayMillis } from './simulated-module.js';

const SLOT_COUNT = 3;

// Distances the simulated ultrasonic sensors report (cm).
const EMPTY_DISTANCE_CM = 30;
const CAR_DISTANCE_CM = 4;

// A waiting car gives up after this long if the gate never opens.
const CAR_GIVES_UP_AFTER_MILLIS = 20000;

// Time a car needs to drive from the open gate into a slot.
const CAR_DRIVE_IN_MILLIS = 2000;

export class ParkingModule extends SimulatedModule {
  constructor(database) {
    super(
      database,
      'parking_module',
      { name: 'Smart Parking', owner: 'Simulator', type: 'parking', firmware: 'sim-1.0' },
      { autoMode: true, occupiedDistance: 8, gateOpenTime: 5 },
    );

    // The "real world" the sensors look at.
    this.carParkedInSlot = [false, false, false];
    this.carWaitingAtGate = false;
    this.carWaitingSince = 0;
    this.carDrivesInAt = null;

    // The gate (actuator).
    this.gateIsOpen = false;
    this.gateClosesAt = null;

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
    this.log(`the car in slot ${leavingSlotIndex + 1} left`);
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
  // Gate
  // ---------------------------------------------------------------------------

  openGate(nowMillis) {
    if (!this.gateIsOpen) {
      this.log('gate OPEN');
    }
    this.gateIsOpen = true;
    // In auto mode the gate closes by itself; in manual mode it waits for a CLOSED command.
    this.gateClosesAt = this.autoMode ? nowMillis + this.settings.gateOpenTime * 1000 : null;
  }

  closeGate() {
    if (this.gateIsOpen) {
      this.log('gate CLOSED');
    }
    this.gateIsOpen = false;
    this.gateClosesAt = null;
    this.resetCommand('gate', 'CLOSED');
  }

  handleCommand(commandName, commandValue) {
    if (commandName !== 'gate') {
      this.log(`ignored command ${commandName} (only "gate" can be commanded)`);
      return;
    }
    if (commandValue === 'OPEN') {
      this.openGate(Date.now());
    } else if (commandValue === 'CLOSED') {
      this.closeGate();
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
    const gateDistance = this.carWaitingAtGate ? CAR_DISTANCE_CM : EMPTY_DISTANCE_CM;
    const carAtGate = gateDistance < occupiedDistance;

    // 2. Automation: open the gate for a waiting car only if a slot is free.
    if (this.autoMode && carAtGate && freeSlots > 0 && !this.gateIsOpen) {
      this.openGate(nowMillis);
    }
    if (this.gateIsOpen && this.gateClosesAt !== null && nowMillis >= this.gateClosesAt) {
      this.closeGate();
    }

    // 3. The world reacts: the car drives in through the open gate, or gives up.
    this.moveWaitingCar(nowMillis, freeSlots);

    // 4. Alerts (each sent once while its condition lasts).
    this.updateAlertCondition('parkingFull', freeSlots === 0, 'info', 'All 3 parking slots are occupied');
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
      gateDistance,
      slot1Occupied: slotOccupied[0],
      slot2Occupied: slotOccupied[1],
      slot3Occupied: slotOccupied[2],
      carAtGate,
      freeSlots,
    });
    this.writeActuators({
      slot1Led: slotOccupied[0] ? 'ON' : 'OFF',
      slot2Led: slotOccupied[1] ? 'ON' : 'OFF',
      slot3Led: slotOccupied[2] ? 'ON' : 'OFF',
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
        this.log(`the car parked in slot ${freeSlotIndex + 1}`);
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

/** LCD text for a number of free slots (contract section 6.3). */
function lcdTextFor(freeSlots) {
  if (freeSlots <= 0) {
    return 'FULL';
  }
  if (freeSlots === 1) {
    return '1 slot available';
  }
  return `${freeSlots} slots available`;
}
