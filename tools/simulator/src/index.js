// IoSphere fake ESP32.
// Pretends to be the single ESP32 that runs all three modules: it signs in with the
// device account, sends heartbeats, simulates sensors, follows the app's commands
// and runs the automation from docs/data_contract.md section 6.
//
// Run:            npm start              (real Firebase, needs .env)
// Run locally:    npm run start:emulator (Firebase emulators, no password needed)

import 'dotenv/config';
import { ref, serverTimestamp, update } from 'firebase/database';

import { connectAsDevice } from './firebase-connection.js';
import { HistoryRecorder } from './history-recorder.js';
import { LightingModule } from './lighting-module.js';
import { ParkingModule } from './parking-module.js';
import { PedestrianModule } from './pedestrian-module.js';

const TICK_INTERVAL_MILLIS = 1000;
const HEARTBEAT_INTERVAL_MILLIS = 10000;

// ---------------------------------------------------------------------------
// Settings from the command line and .env
// ---------------------------------------------------------------------------

const useEmulator = process.argv.includes('--emulator');

/** Seconds between history readings: 30 by default, or "--history-seconds 10" for demos. */
function readHistoryIntervalSeconds() {
  const flagIndex = process.argv.indexOf('--history-seconds');
  if (flagIndex === -1) {
    return 30;
  }
  const requestedSeconds = Number(process.argv[flagIndex + 1]);
  if (!Number.isFinite(requestedSeconds) || requestedSeconds < 5) {
    console.error('--history-seconds needs a number of at least 5');
    process.exit(1);
  }
  return requestedSeconds;
}

function readDeviceCredentials() {
  const email = process.env.DEVICE_EMAIL ?? 'devices@iosphere.app';
  let password = process.env.DEVICE_PASSWORD;

  if (useEmulator && !password) {
    // The emulator is local and empty, so any password works there.
    password = 'emulator-only-password';
  }
  if (!password || password === 'put-the-device-password-here') {
    console.error('Missing DEVICE_PASSWORD. Copy .env.example to .env and put the device password in it.');
    process.exit(1);
  }
  return { email, password };
}

// ---------------------------------------------------------------------------
// Heartbeat: one ESP32 runs all modules, so one heartbeat updates all of them
// ---------------------------------------------------------------------------

function sendHeartbeat(database, allModules) {
  const heartbeatPaths = {};
  for (const simulatedModule of allModules) {
    // Re-send every value on the next tick, not only the ones that changed.
    simulatedModule.forgetReportedState();

    const statusPath = `devices/${simulatedModule.moduleId}/status`;
    heartbeatPaths[`${statusPath}/lastSeen`] = serverTimestamp();
    heartbeatPaths[`${statusPath}/rssi`] = -55 - Math.round(Math.random() * 15);
  }

  update(ref(database), heartbeatPaths)
    .then(() => console.log(`[${new Date().toLocaleTimeString()}] heartbeat sent`))
    .catch((error) => console.error(`Heartbeat failed: ${error.message}`));
}

// ---------------------------------------------------------------------------
// Keyboard: trigger events by hand (useful for the demo)
// ---------------------------------------------------------------------------

function printKeyboardHelp() {
  console.log('');
  console.log('Keys:  b = press cross button     p = pedestrian arrives');
  console.log('       l = car drives past the streetlights   n = switch day / night');
  console.log('       c = car arrives at parking gate   x = a parked car leaves');
  console.log('       f = send a sensorFailure alert    q = quit (modules go offline after 30 s)');
  console.log('');
}

function listenToKeyboard(parking, lighting, pedestrian) {
  if (!process.stdin.isTTY) {
    return;
  }
  process.stdin.setRawMode(true);
  process.stdin.setEncoding('utf8');
  process.stdin.resume();

  process.stdin.on('data', (pressedKey) => {
    const key = pressedKey.toLowerCase();
    if (key === 'q' || key === '\u0003') {
      console.log('Stopping the simulator.');
      process.exit(0);
    } else if (key === 'b') {
      pedestrian.pressCrossButton();
    } else if (key === 'p') {
      pedestrian.pedestrianArrives();
    } else if (key === 'l') {
      lighting.startCarPass();
    } else if (key === 'n') {
      lighting.toggleDayNight();
    } else if (key === 'c') {
      parking.carArrivesAtGate();
    } else if (key === 'x') {
      parking.randomCarLeaves();
    } else if (key === 'f') {
      parking.sendAlert('sensorFailure', 'warning', 'Ultrasonic sensor P1 gives no echo (simulated)');
    }
  });
}

// ---------------------------------------------------------------------------
// Start
// ---------------------------------------------------------------------------

async function main() {
  const { email, password } = readDeviceCredentials();
  const target = useEmulator ? 'LOCAL EMULATOR' : 'REAL Firebase project';
  console.log(`Connecting to the ${target} as ${email} ...`);

  const database = await connectAsDevice({ email, password, useEmulator });
  console.log('Signed in. Simulating the ESP32 with 3 modules.');

  const parking = new ParkingModule(database);
  const lighting = new LightingModule(database);
  const pedestrian = new PedestrianModule(database);
  const allModules = [parking, lighting, pedestrian];

  for (const simulatedModule of allModules) {
    await simulatedModule.start();
  }

  sendHeartbeat(database, allModules);
  setInterval(() => sendHeartbeat(database, allModules), HEARTBEAT_INTERVAL_MILLIS);

  setInterval(() => {
    const nowMillis = Date.now();
    for (const simulatedModule of allModules) {
      simulatedModule.tick(nowMillis);
    }
  }, TICK_INTERVAL_MILLIS);

  // Wait for the first tick so the sensors have values before history starts.
  setTimeout(() => {
    const historyRecorder = new HistoryRecorder(database, [
      { simulatedModule: parking, sensorName: 'freeSlots' },
    ]);
    historyRecorder.start(readHistoryIntervalSeconds());
  }, TICK_INTERVAL_MILLIS + 500);

  printKeyboardHelp();
  listenToKeyboard(parking, lighting, pedestrian);
}

main().catch((error) => {
  console.error(`Simulator failed to start: ${error.message}`);
  process.exit(1);
});
