# Smart Road IoT - IoSphere

Smart Road IoT is an integrated road-scale model that combines one ESP32 controller, Firebase, a Flutter mobile app, and a Cisco Packet Tracer network simulation.

- [Full project report](Smart%20Road%20IoT%20Report.pdf)
- [Firebase data contract](docs/data_contract.md)
- [Firebase emulator configuration](firebase.json)
- [Node.js ESP32 simulator](tools/simulator/README.md)
- [Push-notification notifier](tools/notifier/README.md)
- [Packet Tracer simulation](SmartRoad_Simulation.pkt)

## Hardware model

![Smart Road IoT physical model](docs/hardware_model.jpg)

## Project overview

The ESP32 reads sensors and drives the three road subsystems:

1. **Smart parking and gate** - three ultrasonic sensors detect occupied spaces; red/green LEDs show availability; a servo operates the barrier; and an I2C LCD displays the free-space count.
2. **Pedestrian crossing** - a push button, crossing IR sensor, and app command request a safe crossing cycle for the vehicle and pedestrian signals.
3. **Smart streetlighting** - an LDR selects day/night mode, and four IR zones switch streetlights between off, 20% dim, and 100% active states.

The ESP32, Firebase, and the Flutter app exchange live sensor state and commands through Firebase Realtime Database. The app is named **IoSphere**.

## System architecture

```text
Sensors / actuators
        |
        v
ESP32 DevKitC <--- HTTPS REST / Wi-Fi ---> Firebase
                                               |
                                      Realtime Database
                                               |
                                      Flutter app via SDK
                                               |
                                      Firebase Authentication
                                               |
                                      Firebase Cloud Messaging
                                               v
                                           Phone
```

All automation and safety interlocks run on the ESP32. This lets the road continue operating when the internet is unavailable. App commands are optional remote inputs; the board reports the resulting real state in the `actuators` node.

## Repository contents

| Path | Purpose |
|---|---|
| `lib/` | Flutter app, models, Firebase services, screens, and widgets |
| `hardware/smart_road_firebase/` | ESP32 Arduino firmware and secrets template |
| `docs/data_contract.md` | Complete Firebase database contract |
| `firebase/database.rules.json` | Firebase Authentication and Realtime Database rules |
| `tools/simulator/` | Node.js simulator that reproduces the ESP32 |
| `tools/notifier/` | Node.js Firebase Cloud Messaging notifier |
| `SmartRoad_Simulation.pkt` | Cisco Packet Tracer routed IoT network |
| `Smart Road IoT Report.pdf` | Complete hardware, firmware, cloud, network, testing, and BOM report |

## Flutter app

The app provides email/password login, live module status, parking and lighting dashboards, commands, automation settings, alerts, push notifications, and a parking free-spaces history chart.

Screens do not call Firebase directly. They use service classes for authentication, devices, presence, alerts, history, and notifications.

### Run the app

Prerequisites:

- Flutter SDK
- Android Studio or an Android device, or Xcode for iOS
- Access to the configured Firebase project

```powershell
cd C:\MESK\projects\IoT\Iot-Application-Flutter
flutter pub get
flutter run
```

The current configuration uses Firebase project `iosphere-643dc`, region `europe-west1`, and Android/iOS options in `lib/firebase_options.dart`.

## ESP32 firmware

Use [`hardware/smart_road_firebase/smart_road_firebase.ino`](hardware/smart_road_firebase/smart_road_firebase.ino) with the Arduino IDE and the ESP32 board package.

1. Copy `hardware/smart_road_firebase/secrets.example.h` to `hardware/smart_road_firebase/secrets.h`.
2. Enter the 2.4 GHz Wi-Fi network and device-account credentials.
3. Select **ESP32 Dev Module** as the board.
4. Install `ESP32Servo`, `LiquidCrystal_I2C`, and `ArduinoJson`.
5. Upload the sketch and open the Serial Monitor at `115200` baud.

The ESP32 writes live sensor and actuator values every 2 seconds, the heartbeat every 10 seconds, and reads app settings and commands approximately once per second. The hardware and Firebase logic run as separate FreeRTOS tasks so slow network requests do not block the road controls.

Never commit `secrets.h`; it is intentionally ignored by Git.

## Firebase setup

The database contract is defined in [`docs/data_contract.md`](docs/data_contract.md). The database is organized around:

- `devices/{moduleId}` - module information, sensors, real actuators, desired commands, settings, and heartbeat
- `alerts/{pushId}` - ESP32-created alerts with acknowledgement state
- `history/{moduleId}/{sensorName}/{pushId}` - timestamped parking history
- `users/{uid}` - reserved user profiles

There are three module nodes:

| Module | Firebase ID | Main responsibilities |
|---|---|---|
| Pedestrian crossing | `pedestrian_module` | Vehicle and pedestrian signals, crossing request |
| Smart streetlighting | `lighting_module` | LDR mode, four zone IR sensors, PWM streetlights |
| Smart parking | `parking_module` | Three ultrasonic spaces, gate servo, LCD, parking LEDs |

Security rules reject unauthenticated access, separate device-account writes from human-user writes, validate values, prevent alert overwrites, and limit heartbeat timestamps. Deploy or test the rules through the Firebase CLI:

```powershell
firebase emulators:start
firebase deploy --only database
```

## Node.js simulator

The simulator can replace the physical ESP32 for app and Firebase testing:

```powershell
cd tools\simulator
npm install
copy .env.example .env
npm start
```

It signs in with `devices@iosphere.app`, follows the same database contract and automation rules, and writes the same module nodes. Keyboard controls can simulate crossing requests, traffic, day/night changes, parking arrivals, parked cars leaving, and alerts.

Do not run the simulator and the physical ESP32 at the same time because both write the same Firebase paths. The emulator-based command is:

```powershell
npm run start:emulator
```

See [`tools/simulator/README.md`](tools/simulator/README.md) for all controls and options.

## Push notifications

The notifier watches the `alerts` node and sends new alerts to the `alerts` Firebase topic:

```powershell
cd tools\notifier
npm install
copy .env.example .env
npm start
```

Save a Firebase service-account key outside source control and set `SERVICE_ACCOUNT_PATH` in `.env`. The app subscribes signed-in users to the topic and unsubscribes on logout.

See [`tools/notifier/README.md`](tools/notifier/README.md) for emulator and dry-run options.

## Cisco Packet Tracer network

[`SmartRoad_Simulation.pkt`](SmartRoad_Simulation.pkt) models the project as a routed network with three subnets, 12 wireless IoT devices, an IoT server, and 10 automation rules.

Open the file in Cisco Packet Tracer and use Simulation or Realtime mode to test parking, gate, streetlight, and pedestrian behaviour. Packet Tracer represents the network and IoT behavior; it does not reproduce the exact ESP32 GPIO wiring or Firebase backend.

## Testing and validation

The report records checks for:

- Security rules: allowed and forbidden reads and writes
- Flutter/Dart data models with missing values
- Alerts and LCD text
- History data
- Push notifier behavior
- Simulator behavior matched against hardware
- Packet Tracer routing and automation
- Real-device login, live values, commands, alerts, charts, and Android notifications

Packet Tracer tests reported 0% loss on inter-LAN pings and successful routing and automation behavior.

## Limitations

- The notifier runs on a laptop; notifications stop when it is stopped unless it is moved to a hosted Cloud Function.
- The ESP32 uses TLS but the firmware does not currently pin Google's root certificate.
- Every signed-in user can control every module; role-based administration is future work.
- All hardware subsystems currently depend on one ESP32.
- Only free parking-space values are stored in history.
- GPIO12 is a boot strapping pin and may need to be disconnected during some uploads.

## Team responsibilities

| Area | Member | Responsibility |
|---|---|---|
| Hardware | Hardware team | Circuit design, wiring, ESP32 firmware, and component test sketches |
| Backend | Moaaz Salama | Firebase project, authentication, data contract, security rules, and app services |
| Backend | Habiba Attia | Simulator, history/chart, push notifications, and ESP32 cloud connection |
| Network | Network team | Packet Tracer topology, addressing, router and IoT server configuration |
