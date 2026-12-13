# IoSphere — Firebase Data Contract

This is the single agreement between every ESP32 module and the Flutter app.
**If a path or type is not in this file, don't use it.** Ask the backend team to add it first.

- Firebase project: `iosphere-643dc`
- Database: Realtime Database, `https://iosphere-643dc-default-rtdb.europe-west1.firebasedatabase.app`
- Enforced by: [`firebase/database.rules.json`](../firebase/database.rules.json)

---

## 1. The tree

```
/
├── devices/
│   └── {moduleId}/                 one node per student module, e.g. "parking_module"
│       ├── info/                   who/what this module is              ← ESP32 (on boot)
│       ├── sensors/                latest sensor readings               ← ESP32
│       ├── actuators/              actual state of each actuator        ← ESP32
│       ├── commands/               desired state requested by the user  ← App
│       ├── settings/               thresholds and automation switches   ← App
│       └── status/                 heartbeat and connection info        ← ESP32
├── alerts/
│   └── {pushId}/                   critical events from any module      ← ESP32 creates, App acknowledges
├── history/                        (bonus) past readings for charts
│   └── {moduleId}/{sensorName}/{pushId}/                                ← ESP32
└── users/
    └── {uid}/                      (bonus) user profile and role        ← Firebase console only
```

### Who may write what

| Node | ESP32 (device account) | App (human users) |
|---|---|---|
| `info`, `sensors`, `actuators`, `status` | write | read |
| `commands` | read, and may reset a command | write |
| `settings` | read | write |
| `alerts` | create new | read, set `acknowledged` |
| `history` | create new | read |

---

## 2. Naming rules

- `moduleId`: lowercase `snake_case`, ending in `_module`, e.g. `parking_module`.
- Every key below a module uses **camelCase**, e.g. `slot1Distance`, `nightThreshold`.
- Units are **fixed**, and the key never includes the unit:

  | Quantity | Unit | Example key |
  |---|---|---|
  | Distance | cm (number, `-1` = no echo) | `slot1Distance` |
  | Time settings | seconds (number) | `crossingTime`, `gateCloseDelay` |
  | Brightness | % (number, 0–100) | `light1Level` |
  | Raw light sensor | ADC value (number, 0–4095) | `ldrRaw`, `nightThreshold` |
  | Detected-type values | `true` / `false` | `crossRequest`, `slot1Occupied` |

- Command and actuator values are UPPERCASE strings from a fixed list:

  | Actuator kind | Allowed values |
  |---|---|
  | Manual street lights | `"ON"` / `"OFF"` |
  | Parking space LED pair | `"GREEN"` (free) / `"RED"` (taken) |
  | Car traffic light | `"GREEN"` / `"BLINKING"` / `"RED"` |
  | Pedestrian signal | `"STOP"` / `"WALK"` / `"BLINKING"` |
  | Gate (servo) | `"OPEN"` / `"CLOSED"` |

---

## 3. Each node in detail

### `devices/{moduleId}/info`
Written once by the ESP32 when it boots.

| Key | Type | Example |
|---|---|---|
| `name` | string | `"Smart Parking"` |
| `owner` | string | `"Student name"` |
| `type` | string | `"pedestrian"`, `"lighting"`, `"parking"` (the app picks an icon from this) |
| `firmware` | string | `"1.0.0"` |

### `devices/{moduleId}/sensors`
Latest value only: overwrite it, don't append. Values must be a number, boolean or string.
Send a value every **2–5 s**, or immediately when it changes for event sensors (button, detected, occupied).

### `devices/{moduleId}/actuators`
The **actual** state after the ESP32 applied a command or an automation rule, e.g. `fan: "ON"`.
The app shows this, not `commands`, so the user sees what really happened.

### `devices/{moduleId}/commands`
The **desired** state, written by the app, e.g. `fan: "ON"`.
The ESP32 listens to this node (a stream) and applies changes within a few seconds.
A command keeps its value; it is **not** deleted after it's applied.

### `devices/{moduleId}/settings`
Automation parameters that the user changes in the app. The ESP32 reads them on boot and listens for changes.

| Key | Type | Meaning |
|---|---|---|
| `autoMode` | boolean | `true` = automation rules run; `false` = manual commands only |
| `...Threshold` | number | e.g. `tempThreshold: 35` (fan turns on above 35 °C) |

### `devices/{moduleId}/status`

| Key | Type | Meaning |
|---|---|---|
| `lastSeen` | number (ms since epoch) | **Must be the Firebase server timestamp**, not the ESP32's own clock |
| `rssi` | number (dBm) | WiFi signal strength (optional) |
| `ip` | string | local IP address (optional) |

The ESP32 writes `lastSeen` **every 10 seconds**.
The app shows a module as **offline** when `lastSeen` is more than **30 seconds** old.

### `alerts/{pushId}`
Created by the ESP32 with `push()`, so Firebase generates the ID. Never overwrite an existing alert.

| Key | Type | Example |
|---|---|---|
| `moduleId` | string | `"parking_module"` |
| `type` | string | `"parkingFull"`, `"gateBlocked"`, `"sensorFailure"` (see 6.4) |
| `severity` | string | `"critical"`, `"warning"` or `"info"` |
| `message` | string | `"All 3 parking slots are occupied"` |
| `timestamp` | number | server timestamp (ms) |
| `acknowledged` | boolean | `false` when created; the app sets it to `true` |

Don't flood this node: send **one** alert when a condition starts, not one per loop.

### `history/{moduleId}/{sensorName}/{pushId}` (bonus)
`{ "value": 2, "timestamp": <server timestamp> }`, created with `push()`. `value` is a number or a boolean.

| Recorded sensor | Path | Interval | Shown in the app as |
|---|---|---|---|
| Parking free slots | `history/parking_module/freeSlots` | every **30 s** | step chart of the last 10 minutes |

- After each push, the ESP32 deletes the oldest readings so that at most **200** remain.
- To chart another sensor, add a row here first, then push it the same way.

---

## 4. For ESP32 developers

> **There is one ESP32, and it runs all 3 modules.** It still writes each module under its own `devices/{moduleId}/`, and its heartbeat updates `status/lastSeen` of **all three** modules. One multi-path `update()` at the root does this.
>
> The real board runs [`hardware/smart_road_firebase`](../hardware/smart_road_firebase). [`tools/simulator`](../tools/simulator) behaves the same way, for testing without hardware. **Never run both at once.**

How the board talks to Firebase (Realtime Database REST API, in its own task on core 0 so `loop()` is never paused):
1. **Sign in** with the shared device account `devices@iosphere.app`.
   - The password lives in `secrets.h`, which is **git-ignored**.
   - The database rejects any write from a different account.
2. **On login:** writes `info` for all 3 modules.
3. **Every 2 s:** one multi-path `PATCH` with all sensors and actuators. **Every 10 s** it adds the heartbeat (`status/lastSeen` = `{".sv": "timestamp"}`, `rssi`, `ip`).
4. **Every cycle (about 1 s):** reads `devices/` to pick up `settings` and `commands`.
5. **Every 30 s:** pushes `freeSlots` to `history/`, deleting the oldest readings above 200.
6. Any write that doesn't match this contract is **rejected** by the security rules. If a write fails, the Serial Monitor shows the HTTP code. Check the key names and types first.

---

## 5. Example: a complete module

```json
"devices": {
  "lighting_module": {
    "info":      { "name": "Smart Street Lighting", "owner": "Hardware team", "type": "lighting", "firmware": "esp32-1.0" },
    "sensors":   { "ldrRaw": 820, "isNight": true, "light1Detected": true, "light2Detected": false, "light3Detected": false, "light4Detected": false },
    "actuators": { "light1Level": 100, "light2Level": 20, "light3Level": 20, "light4Level": 20 },
    "commands":  { "streetLight": "OFF" },
    "settings":  { "autoMode": true, "nightThreshold": 1500, "lightOffDelay": 2 },
    "status":    { "lastSeen": 1795000000000, "rssi": -61, "ip": "192.168.1.23" }
  }
}
```

---

## 6. The modules

These tables match the real hardware (`hardware/smart_road_firebase`). The ESP32 always reports the real output state in `actuators`.

Parking and the crossing are **always automatic**. Only the street lights have a manual mode (`autoMode = false`).

### 6.1 Pedestrian Crossing: `pedestrian_module`
`info.type = "pedestrian"`

| Node | Key | Type / values | Hardware |
|---|---|---|---|
| sensors | `crossRequest` | bool | a crossing is requested and waiting (button, IR or app) |
| sensors | `pedestrianDetected` | bool | crossing IR sensor (GPIO26) sees someone |
| actuators | `carLight` | `"GREEN"` / `"BLINKING"` / `"RED"` | vehicle LED pair (GPIO12) |
| actuators | `walkSignal` | `"STOP"` / `"WALK"` / `"BLINKING"` | pedestrian LED pair (GPIO14) |
| commands | `walkSignal` | `"WALK"` | the app asks to cross, like pressing the button. The ESP32 sets it back to `"STOP"` once it has taken the request. |
| settings | `crossingTime` | number, s (default 7, app slider 3–15) | how long WALK lasts |

**Automation (the board's own logic):**
1. Cars are GREEN until someone asks: the button, the IR seeing someone for 0.5 s, or the app.
2. Cars keep green for at least 10 s.
3. Then car green blinks for 3 s (`BLINKING`), then all red for 1 s.
4. WALK for `crossingTime`. It lasts longer while the IR still sees someone, up to 15 s.
5. Then walk blinks for 3 s (`BLINKING`), all red for 1.5 s, and cars go GREEN.

Car green and walk green are never on together.

### 6.2 Smart Street Lighting: `lighting_module`
`info.type = "lighting"`

| Node | Key | Type / values | Hardware |
|---|---|---|---|
| sensors | `ldrRaw` | number, 0–4095 | LDR on GPIO36; bright = high |
| sensors | `isNight` | bool | `ldrRaw` below `nightThreshold` |
| sensors | `light1Detected` … `light4Detected` | bool | each light's IR sees a car (held for `lightOffDelay`) |
| actuators | `light1Level` … `light4Level` | number, 0 / 20 / 100 (%) | 4 streetlight LEDs (PWM) |
| commands | `streetLight` | `"ON"` / `"OFF"` | only used when `autoMode` is false: all 4 lights at 100% or off |
| settings | `autoMode` | bool (default true) | |
| settings | `nightThreshold` | number (default 1500) | LDR value below which it counts as night |
| settings | `lightOffDelay` | number, s (default 2) | how long a light stays at 100% after its IR clears |

**Automation:**
- **Day:** all lights off.
- **Night:** each light is dim (20%), and goes to 100% while its IR sees a car, staying there `lightOffDelay` seconds after the car leaves.

### 6.3 Smart Parking: `parking_module`
`info.type = "parking"`

| Node | Key | Type / values | Hardware |
|---|---|---|---|
| sensors | `slot1Distance`, `slot2Distance`, `slot3Distance` | number, cm (`-1` = no echo) | ultrasonic sensors (shared trig GPIO25) |
| sensors | `slot1Occupied`, `slot2Occupied`, `slot3Occupied` | bool | distance below `occupiedDistance`, confirmed 3 readings in a row |
| sensors | `freeSlots` | number, 0–3 | |
| sensors | `carAtGate` | bool | gate IR (GPIO33) sees a car |
| actuators | `slot1Led`, `slot2Led`, `slot3Led` | `"GREEN"` (free) / `"RED"` (taken) | LED pairs |
| actuators | `gate` | `"OPEN"` / `"CLOSED"` | servo barrier (GPIO13) |
| actuators | `lcdText` | `"PARKING FULL"` or `"Free spaces: N/3"` | first line of the I2C LCD |
| commands | `gate` | `"OPEN"` / `"CLOSED"` | manual barrier control from the app. After an app OPEN it closes by itself `gateCloseDelay` s later, and the ESP32 sets the command back to `"CLOSED"`. |
| settings | `occupiedDistance` | number, cm (default 8) | |
| settings | `gateCloseDelay` | number, s (default 3) | barrier closes this long after the gate is clear |

**Automation:**
1. Each space's LED pair is red while taken, green while free.
2. A car at the gate **and** a free space → the barrier opens. It closes `gateCloseDelay` seconds after the gate is clear.
3. When the parking is full, the barrier stays closed.
4. The LCD shows `"PARKING FULL"` or `"Free spaces: N/3"`, plus `"P1:X P2:- P3:X"` on line 2.

### 6.4 Alerts

| type | severity | sent by | when |
|---|---|---|---|
| `parkingFull` | info | parking_module | `freeSlots` becomes 0 |
| `gateBlocked` | warning | parking_module | `carAtGate` while `freeSlots == 0` |
| `sensorFailure` | warning | parking_module | an ultrasonic sensor gives no echo for 10 s |

Send each alert **once**, when its condition starts, and not again until the condition has cleared.
