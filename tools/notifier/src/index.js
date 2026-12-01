// IoSphere notifier: turns every NEW alert in Firebase into a push notification.
// The ESP32 (or the simulator) creates alerts in alerts/. This script watches that
// node and sends one FCM message to the topic "alerts", which every signed-in phone
// subscribes to (lib/services/notification_service.dart).
//
// It runs on a laptop instead of a Cloud Function, so the free Spark plan is enough.
// Phones only get notifications while this script is running.
//
// Run:          npm start               (real project, needs .env + service account key)
// Test locally: npm run start:emulator  (database emulator; prints instead of sending)

import 'dotenv/config';
import { readFileSync } from 'node:fs';

import { cert, initializeApp } from 'firebase-admin/app';
import { getDatabase } from 'firebase-admin/database';
import { getMessaging } from 'firebase-admin/messaging';

/** Must match NotificationService.alertsTopic in the app. */
const ALERTS_TOPIC = 'alerts';

const PROJECT_ID = 'iosphere-643dc';
const DATABASE_URL = 'https://iosphere-643dc-default-rtdb.europe-west1.firebasedatabase.app';

// Only the newest alerts are watched; older ones were already handled.
const WATCHED_ALERT_COUNT = 20;

const useEmulator = process.argv.includes('--emulator');
const dryRun = useEmulator || process.argv.includes('--dry-run');

// ---------------------------------------------------------------------------
// Start Firebase Admin
// ---------------------------------------------------------------------------

function startFirebaseAdmin() {
  if (useEmulator) {
    process.env.FIREBASE_DATABASE_EMULATOR_HOST = '127.0.0.1:9000';
    return initializeApp({ projectId: PROJECT_ID, databaseURL: DATABASE_URL });
  }

  const serviceAccountPath = process.env.SERVICE_ACCOUNT_PATH;
  if (!serviceAccountPath) {
    console.error('Missing SERVICE_ACCOUNT_PATH. Copy .env.example to .env (see README.md).');
    process.exit(1);
  }

  let serviceAccount;
  try {
    serviceAccount = JSON.parse(readFileSync(serviceAccountPath, 'utf8'));
  } catch (error) {
    console.error(`Could not read the service account key at ${serviceAccountPath}: ${error.message}`);
    process.exit(1);
  }

  return initializeApp({ credential: cert(serviceAccount), databaseURL: DATABASE_URL });
}

// ---------------------------------------------------------------------------
// Build and send one notification
// ---------------------------------------------------------------------------

const moduleNameCache = {};

/** Friendly module name from devices/{moduleId}/info/name, e.g. "Smart Parking". */
async function readModuleName(database, moduleId) {
  if (moduleNameCache[moduleId]) {
    return moduleNameCache[moduleId];
  }
  const nameSnapshot = await database.ref(`devices/${moduleId}/info/name`).get();
  const moduleName = nameSnapshot.val() ?? moduleId;
  moduleNameCache[moduleId] = moduleName;
  return moduleName;
}

function severityLabel(severity) {
  if (severity === 'critical') {
    return 'Critical';
  }
  if (severity === 'warning') {
    return 'Warning';
  }
  return 'Info';
}

async function buildMessage(database, alertId, alert) {
  const moduleName = await readModuleName(database, alert.moduleId);
  return {
    topic: ALERTS_TOPIC,
    notification: {
      title: `${severityLabel(alert.severity)}: ${moduleName}`,
      body: alert.message,
    },
    android: {
      priority: 'high',
      // The same tag replaces an older notification for the same alert instead of stacking.
      notification: { tag: alertId },
    },
    data: {
      alertId,
      moduleId: String(alert.moduleId),
      type: String(alert.type),
      severity: String(alert.severity),
    },
  };
}

async function sendNotification(database, alertId, alert) {
  const message = await buildMessage(database, alertId, alert);
  const time = new Date().toLocaleTimeString();

  if (useEmulator) {
    console.log(`[${time}] WOULD SEND to "${ALERTS_TOPIC}": ${message.notification.title} - ${message.notification.body}`);
    return;
  }

  try {
    const messageId = await getMessaging().send(message, dryRun);
    const mode = dryRun ? 'DRY RUN (checked, not delivered)' : 'sent';
    console.log(`[${time}] ${mode}: ${message.notification.title} - ${message.notification.body} (${messageId})`);
  } catch (error) {
    console.error(`[${time}] Could not send notification for alert ${alertId}: ${error.message}`);
  }
}

// ---------------------------------------------------------------------------
// Watch alerts/
// ---------------------------------------------------------------------------

async function main() {
  startFirebaseAdmin();
  const database = getDatabase();
  const alertsRef = database.ref('alerts');

  // Remember the alerts that already exist, so only new ones are sent.
  const handledAlertIds = new Set();
  const existingSnapshot = await alertsRef.get();
  existingSnapshot.forEach((alertSnapshot) => {
    handledAlertIds.add(alertSnapshot.key);
  });

  const target = useEmulator ? 'LOCAL EMULATOR' : 'REAL Firebase project';
  console.log(`Watching alerts/ on the ${target} (${handledAlertIds.size} old alerts skipped).`);
  if (dryRun && !useEmulator) {
    console.log('Dry run: messages are checked by FCM but not delivered to phones.');
  }

  const newestAlertsQuery = alertsRef.orderByChild('timestamp').limitToLast(WATCHED_ALERT_COUNT);
  newestAlertsQuery.on('child_added', (alertSnapshot) => {
    const alertId = alertSnapshot.key;
    if (handledAlertIds.has(alertId)) {
      return;
    }
    handledAlertIds.add(alertId);
    sendNotification(database, alertId, alertSnapshot.val());
  });
}

main().catch((error) => {
  console.error(`Notifier failed to start: ${error.message}`);
  process.exit(1);
});
