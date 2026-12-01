// Connects to Firebase and signs in as the device account, exactly like the real ESP32.

import { initializeApp } from 'firebase/app';
import {
  connectAuthEmulator,
  createUserWithEmailAndPassword,
  getAuth,
  signInWithEmailAndPassword,
} from 'firebase/auth';
import { connectDatabaseEmulator, getDatabase } from 'firebase/database';

// Web app "simulator" registered in the iosphere-643dc project.
// This config only identifies the project; it is not a secret.
const firebaseConfig = {
  apiKey: 'AIzaSyCpDnmEmYxddFswXCiXDTeuLJTSom7yAT0',
  authDomain: 'iosphere-643dc.firebaseapp.com',
  databaseURL: 'https://iosphere-643dc-default-rtdb.europe-west1.firebasedatabase.app',
  projectId: 'iosphere-643dc',
  storageBucket: 'iosphere-643dc.firebasestorage.app',
  messagingSenderId: '60014844362',
  appId: '1:60014844362:web:03de165a4588eb11b81733',
};

/**
 * Signs in and returns the database.
 * With useEmulator = true it talks to the local Firebase emulators instead of
 * the real project, and creates the device account there if it does not exist.
 */
export async function connectAsDevice({ email, password, useEmulator }) {
  const firebaseApp = initializeApp(firebaseConfig);
  const auth = getAuth(firebaseApp);
  const database = getDatabase(firebaseApp);

  if (useEmulator) {
    connectAuthEmulator(auth, 'http://127.0.0.1:9099', { disableWarnings: true });
    connectDatabaseEmulator(database, '127.0.0.1', 9000);
  }

  try {
    await signInWithEmailAndPassword(auth, email, password);
  } catch (signInError) {
    if (!useEmulator) {
      throw signInError;
    }
    // The emulator starts empty, so create the device account on first run.
    await createUserWithEmailAndPassword(auth, email, password);
  }

  return database;
}
