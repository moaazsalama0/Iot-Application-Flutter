// HistoryRecorder: saves a reading of chosen sensors at a fixed interval
// under history/{moduleId}/{sensorName}/{pushId} = { value, timestamp }
// (contract section 3, "history"). Old readings are deleted so the list stays small.

import {
  get,
  orderByChild,
  push,
  query,
  ref,
  serverTimestamp,
  update,
} from 'firebase/database';

// Readings older than the newest MAX_READINGS_PER_SENSOR are deleted.
const MAX_READINGS_PER_SENSOR = 200;

export class HistoryRecorder {
  /**
   * @param database      the Firebase database
   * @param recordedSensors list of { simulatedModule, sensorName }
   */
  constructor(database, recordedSensors) {
    this.database = database;
    this.recordedSensors = recordedSensors;
  }

  start(intervalSeconds) {
    console.log(`History: saving ${this.describeSensors()} every ${intervalSeconds} s`);
    this.recordAll();
    setInterval(() => this.recordAll(), intervalSeconds * 1000);
  }

  describeSensors() {
    const sensorPaths = [];
    for (const recordedSensor of this.recordedSensors) {
      sensorPaths.push(`${recordedSensor.simulatedModule.moduleId}/${recordedSensor.sensorName}`);
    }
    return sensorPaths.join(', ');
  }

  recordAll() {
    for (const recordedSensor of this.recordedSensors) {
      this.recordOne(recordedSensor.simulatedModule, recordedSensor.sensorName);
    }
  }

  async recordOne(simulatedModule, sensorName) {
    const currentValue = simulatedModule.reportedSensors[sensorName];
    if (currentValue === undefined) {
      return; // the module has not measured this sensor yet
    }

    const historyPath = `history/${simulatedModule.moduleId}/${sensorName}`;
    try {
      await push(ref(this.database, historyPath), { value: currentValue, timestamp: serverTimestamp() });
      await this.deleteOldReadings(historyPath);
    } catch (error) {
      console.error(`History write failed for ${historyPath}: ${error.message}`);
    }
  }

  async deleteOldReadings(historyPath) {
    const oldestFirstQuery = query(ref(this.database, historyPath), orderByChild('timestamp'));
    const snapshot = await get(oldestFirstQuery);

    const readingIdsOldestFirst = [];
    snapshot.forEach((readingSnapshot) => {
      readingIdsOldestFirst.push(readingSnapshot.key);
    });

    const extraReadingCount = readingIdsOldestFirst.length - MAX_READINGS_PER_SENSOR;
    if (extraReadingCount <= 0) {
      return;
    }

    const deletions = {};
    for (const readingId of readingIdsOldestFirst.slice(0, extraReadingCount)) {
      deletions[`${historyPath}/${readingId}`] = null;
    }
    await update(ref(this.database), deletions);
  }
}
