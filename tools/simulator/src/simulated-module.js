// SimulatedModule: everything the three modules have in common.
// Each module (parking, lighting, pedestrian) extends this class and only
// implements its own tick() automation and handleCommand() reactions.

import { onValue, push, ref, serverTimestamp, set, update } from 'firebase/database';

export class SimulatedModule {
  constructor(database, moduleId, info, defaultSettings) {
    this.database = database;
    this.moduleId = moduleId;
    this.info = info;
    this.defaultSettings = defaultSettings;

    // Settings come from the app. Until they exist in the database, the defaults are used.
    this.settings = { ...defaultSettings };

    // What was last written, so only changed values are sent.
    this.reportedSensors = {};
    this.reportedActuators = {};

    // Last value seen for each command, so each command is handled once.
    this.lastSeenCommands = {};

    // Alert types whose condition is currently true (each alert is sent only once).
    this.activeAlertTypes = new Set();
  }

  get autoMode() {
    return this.settings.autoMode !== false;
  }

  /** Writes the info node and starts listening to settings and commands. */
  async start() {
    await set(ref(this.database, `devices/${this.moduleId}/info`), this.info);

    const settingsRef = ref(this.database, `devices/${this.moduleId}/settings`);
    onValue(settingsRef, (snapshot) => this.handleSettingsSnapshot(snapshot.val()));

    const commandsRef = ref(this.database, `devices/${this.moduleId}/commands`);
    onValue(commandsRef, (snapshot) => this.handleCommandsSnapshot(snapshot.val()));

    this.log('started');
  }

  handleSettingsSnapshot(remoteSettings) {
    this.settings = { ...this.defaultSettings, ...(remoteSettings ?? {}) };
    this.log(`settings: ${JSON.stringify(this.settings)}`);
    this.onSettingsChanged();
  }

  handleCommandsSnapshot(remoteCommands) {
    const allCommands = remoteCommands ?? {};
    for (const [commandName, commandValue] of Object.entries(allCommands)) {
      if (this.lastSeenCommands[commandName] === commandValue) {
        continue;
      }
      this.lastSeenCommands[commandName] = commandValue;
      this.log(`command received: ${commandName} = ${commandValue}`);
      this.handleCommand(commandName, commandValue);
    }
  }

  // ---------------------------------------------------------------------------
  // Hooks each module overrides
  // ---------------------------------------------------------------------------

  /** Runs once per second: simulate sensors, run automation, report state. */
  tick(nowMillis) {}

  /** Reacts to a command written by the app. */
  handleCommand(commandName, commandValue) {
    this.log(`ignored unknown command ${commandName}`);
  }

  /** Called after the settings change (e.g. autoMode switched off). */
  onSettingsChanged() {}

  // ---------------------------------------------------------------------------
  // Helpers for writing to Firebase
  // ---------------------------------------------------------------------------

  /** Sends only the sensor values that changed since the last write. */
  writeSensors(sensorValues) {
    this.writeChangedValues('sensors', sensorValues, this.reportedSensors);
  }

  /** Sends only the actuator states that changed since the last write. */
  writeActuators(actuatorStates) {
    this.writeChangedValues('actuators', actuatorStates, this.reportedActuators);
  }

  writeChangedValues(nodeName, newValues, reportedValues) {
    const changedValues = {};
    for (const [key, value] of Object.entries(newValues)) {
      if (reportedValues[key] !== value) {
        changedValues[key] = value;
        reportedValues[key] = value;
      }
    }
    if (Object.keys(changedValues).length === 0) {
      return;
    }

    const nodeRef = ref(this.database, `devices/${this.moduleId}/${nodeName}`);
    update(nodeRef, changedValues).catch((error) => {
      this.log(`ERROR writing ${nodeName} ${JSON.stringify(changedValues)}: ${error.message}`);
    });
  }

  /**
   * Makes the next tick send every sensor and actuator value again, not only changes.
   * Called with each heartbeat, so the database always matches the module even if
   * something else overwrote a value (the contract asks for values every few seconds).
   */
  forgetReportedState() {
    this.reportedSensors = {};
    this.reportedActuators = {};
  }

  /**
   * Puts a command back to match the real state (e.g. gate auto-closed),
   * so the app does not keep showing an old command as "pending".
   */
  resetCommand(commandName, commandValue) {
    if (this.lastSeenCommands[commandName] === undefined) {
      return;
    }
    if (this.lastSeenCommands[commandName] === commandValue) {
      return;
    }
    this.lastSeenCommands[commandName] = commandValue;
    const commandRef = ref(this.database, `devices/${this.moduleId}/commands/${commandName}`);
    set(commandRef, commandValue).catch((error) => {
      this.log(`ERROR resetting command ${commandName}: ${error.message}`);
    });
  }

  // ---------------------------------------------------------------------------
  // Alerts: sent once when a condition starts, again only after it cleared
  // ---------------------------------------------------------------------------

  updateAlertCondition(alertType, conditionIsTrue, severity, message) {
    if (!conditionIsTrue) {
      this.activeAlertTypes.delete(alertType);
      return;
    }
    if (this.activeAlertTypes.has(alertType)) {
      return;
    }
    this.activeAlertTypes.add(alertType);
    this.sendAlert(alertType, severity, message);
  }

  sendAlert(alertType, severity, message) {
    const newAlert = {
      moduleId: this.moduleId,
      type: alertType,
      severity,
      message,
      timestamp: serverTimestamp(),
      acknowledged: false,
    };
    push(ref(this.database, 'alerts'), newAlert)
      .then(() => this.log(`ALERT sent: ${alertType} - ${message}`))
      .catch((error) => this.log(`ERROR sending alert ${alertType}: ${error.message}`));
  }

  log(message) {
    const time = new Date().toLocaleTimeString();
    console.log(`[${time}] [${this.moduleId}] ${message}`);
  }
}

/** Random whole number of milliseconds between minSeconds and maxSeconds. */
export function randomDelayMillis(minSeconds, maxSeconds) {
  const seconds = minSeconds + Math.random() * (maxSeconds - minSeconds);
  return Math.round(seconds * 1000);
}
