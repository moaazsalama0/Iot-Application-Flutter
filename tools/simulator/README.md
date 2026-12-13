# IoSphere fake ESP32 (simulator)

Pretends to be our **single ESP32**, which runs all 3 modules:
- pedestrian crossing
- street lighting
- parking

It signs in with the device account and reads/writes Firebase exactly like the real board, following [docs/data_contract.md](../../docs/data_contract.md) section 6. The app can't tell the difference.

## Setup (once)

```powershell
cd tools\simulator
npm install
copy .env.example .env
```

Then open `.env` and put the device account password in it. **Never commit `.env`**; it's git-ignored.

## Run

| Command | Talks to |
|---|---|
| `npm start` | the **real** Firebase project: the app on your phone shows it live |
| `npm run start:emulator` | the local Firebase emulators (start them first with `firebase emulators:start` in the project root); no password needed |
| `npm start -- --history-seconds 10` | real Firebase, but saves a history reading every 10 s instead of 30 s, so the chart fills quickly for a demo |

While it runs, press:

| Key | Event |
|---|---|
| `b` | pedestrian presses the cross button |
| `p` | a pedestrian is detected waiting |
| `l` | a car drives past the 4 streetlights |
| `n` | switch between day and night (lights only work at night) |
| `c` | a car arrives at the parking gate |
| `x` | a parked car leaves |
| `f` | send a `sensorFailure` alert |
| `q` | quit (all modules show Offline about 30 s later) |

Random cars and pedestrians also come by on their own.

## What it does

- **Every 10 s** it sends one heartbeat for all 3 modules (`status/lastSeen`), so they show **Online**.
- It follows the app's **commands**:
  - `gate`: OPEN/CLOSED
  - `walkSignal`: WALK (asks for a crossing, like the button)
  - `streetLight`: ON/OFF, only applied when the lighting `autoMode` is off
- It runs the same automation as the real board (`hardware/smart_road_firebase`), using the **settings** from the app.
- It reports the real state in `actuators`.
- It sends alerts (`parkingFull`, `gateBlocked`) once, when their condition starts.
- It saves the parking `freeSlots` to `history/` every 30 s, for the app's chart, and keeps the newest 200 readings.

**Stop it before the real ESP32 goes online.** Both would write the same paths.
