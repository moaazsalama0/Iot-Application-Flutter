# IoSphere notifier (push notifications)

Sends a **phone push notification** for every **new** alert in `alerts/`:
- the ESP32 or the simulator creates an alert
- the notifier sends it with Firebase Cloud Messaging (FCM) to the topic `alerts`
- every phone with a signed-in user is subscribed to that topic (`lib/services/notification_service.dart`)

It runs on a laptop instead of a Cloud Function, so the **free Spark plan** is enough.
**Phones only get notifications while this script is running.**

## Setup (once)

1. In the Firebase console: **Project settings → Service accounts → Generate new private key**.
   - This downloads a JSON file. It's a password for the whole project: **never commit or share it**.
2. Save it in this folder as `service-account.json`. It's git-ignored.
3. Install and configure:
   ```powershell
   cd tools\notifier
   npm install
   copy .env.example .env
   ```

## Run

| Command | What happens |
|---|---|
| `npm start` | Watches the real project and sends real notifications. |
| `npm start -- --dry-run` | FCM checks each message but doesn't deliver it, so you can test the key safely. |
| `npm run start:emulator` | Watches the local database emulator and only prints what it would send. |

Alerts that already existed when the notifier started are skipped, so restarting it doesn't re-send old alerts.

## Demo checklist

1. Log in to the app on the phone or emulator and allow notifications when asked. The app subscribes to `alerts`.
2. Put the app in the background, or close it.
3. Run the notifier (`npm start`) and the simulator.
4. In the simulator, press `f`, or wait for the parking to fill up. A notification appears on the phone.
