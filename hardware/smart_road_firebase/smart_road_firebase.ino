/*
  Smart Road - COMPLETE PROJECT (ESP32-WROOM-32 DevKit, "ESP32 Dev Module")
  ==========================================================================
  One sketch for everything: smart parking + gate, pedestrian crossing,
  and 4 IR-controlled streetlights. Nothing in loop() uses long delay()s,
  so all parts run at the same time.

  ---------------------------- PIN MAPPING ----------------------------
  Parking
    Ultrasonic Trig (all 3, shared) -> GPIO25
    Echo P1 -> GPIO34   Echo P2 -> GPIO35   Echo P3 -> GPIO39 (VN)
        (each echo through the 1k / 2k divider: 5 V echo -> 3.3 V)
    LED pairs  P1 -> GPIO5   P2 -> GPIO17   P3 -> GPIO18
        (HIGH = green = free, LOW = red = taken)
    Servo (barrier) signal -> GPIO13, red -> 5V, brown -> GND
    Gate IRs (entrance + exit, OUTs joined) -> GPIO33
    LCD I2C   SDA -> GPIO21   SCL -> GPIO22
  Crossing
    Vehicle LED pair    -> GPIO12 (HIGH = green, LOW = red, INPUT = off)
    Pedestrian LED pair -> GPIO14 (HIGH = walk,  LOW = don't walk, INPUT = off)
    Push button         -> GPIO0 to GND (internal pull-up, no resistor)
                           (GPIO0 is the BOOT pin, so the board's BOOT button
                            also works as the crossing button)
    Crossing IR sensor  -> GPIO26
  Streetlights (LED -> 220 ohm -> GND, IR VCC -> 3V3)
    1: LED GPIO2,  IR GPIO4
    2: LED GPIO23, IR GPIO19
    3: LED GPIO16, IR GPIO27
    4: LED GPIO15, IR GPIO32   (moved from GPIO1, see warnings)
    LDR divider middle point -> GPIO36 (VP)
        (3V3 -> LDR -> middle point -> 10k -> GND. 3V3 only, never 5 V)
  All IR modules: VCC -> 3V3 (not 5 V), OUT goes LOW when they see something.

  ------------------------- ESP32 PIN WARNINGS -------------------------
  * The Serial Monitor uses GPIO1 (TX) and GPIO3 (RX). Nothing else may be
    wired to them, so streetlight 4 can't stay on GPIO1. Rewire 2 things:
      - push button wire: GPIO15 -> GPIO0
      - streetlight 4 LED: GPIO1 -> GPIO15
    The pins are the constants BUTTON_PIN and LIGHT_PINS below if you
    choose differently. Don't hold the button while pressing EN or
    plugging in USB, or the board waits for an upload instead of running.
  * GPIO12 (vehicle LED pair) is a boot strapping pin: if it is HIGH at
    power-on the board won't start/flash. The pair normally keeps it low,
    but if the board stops booting or uploading, unplug the GPIO12 wire,
    upload, and plug it back in (or move the vehicle pair to another pin).
  * GPIO15 (streetlight 4), GPIO2 and GPIO5 are also strapping pins. They
    are fine with an LED to GND (GPIO15 low at boot only hides the boot
    text in the Serial Monitor; your sketch's own prints still appear).
  * GPIO34/35/39 are input-only: fine for the echo pins.
  * GPIO16/17 are only free on WROOM boards (not WROVER with PSRAM).

  ----------------------------- BEHAVIOUR -----------------------------
  Parking: each space is TAKEN when a car is closer than OCCUPIED_CM
    (middle of the last 3 readings, must agree CONFIRM_READINGS times).
    LED pair red/green per space. LCD shows "Free spaces: n/3" or
    "PARKING FULL" plus "P1:X P2:- P3:X".
    Barrier opens when a car is at the gate AND a space is free, and closes
    3 s after the gate is clear. When full it stays closed (a leaving car
    frees its space first, so the exit still opens).
  Crossing: cars green until someone asks (button or IR seen 0.5 s).
    Cars keep green at least 10 s. Then: car green blinks 3 s -> all red 1 s
    -> WALK 7 s (longer while the IR still sees someone, max 15 s) ->
    walk blinks 3 s -> all red 1.5 s -> cars green.
    Car green and walk green are never on together.
  Streetlights: the LDR decides day or night.
    DAY   -> all streetlights OFF.
    NIGHT -> each streetlight is DIM (20%), and goes FULL (100%) while its
             IR sees something, staying full STREETLIGHT_HOLD_MS after.

  Libraries: ESP32Servo, LiquidCrystal I2C (Frank de Brabander),
             ArduinoJson (Benoit Blanchon, version 7).
  Board: Tools > Board > esp32 > ESP32 Dev Module.
  Use a phone charger / powered USB if the servo resets the board.

  ------------------------- FIREBASE (IoSphere) -------------------------
  Added by the backend team. The logic above is unchanged; the cloud code is
  in the "FIREBASE CLOUD CONNECTION" section at the end and runs in its own
  task on core 0, so slow internet requests never pause loop().
  - Connects to WiFi (reconnects if it drops) and signs in as the device account.
  - Every 2 s: sends sensors/actuators of all 3 modules. Every 10 s: heartbeat.
  - Reads settings and commands from the app (docs/data_contract.md section 6).
  - Sends alerts (parkingFull, gateBlocked, sensorFailure) and free-spaces history.
  WiFi name/password and the device password go in secrets.h (copy
  secrets.example.h). secrets.h is git-ignored: never commit it.
*/

#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <ESP32Servo.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include "secrets.h"

// Types used by functions below. They must stay here at the top, before any
// function, because the Arduino IDE adds function prototypes above the code.
enum PairColor { RED, GREEN, OFF };
enum Phase { CARS_GO, CARS_WARN, ALL_RED_BEFORE, WALK, WALK_WARN, ALL_RED_AFTER };

// =====================================================================
//                           SETTINGS
// =====================================================================
// Serial Monitor at 115200 baud: events are printed as they happen, and a
// full status block every STATUS_EVERY_MS.
const unsigned long STATUS_EVERY_MS = 1000;

// Parking
// "volatile" (not const): the app can change these through Firebase.
// The starting values are the same as before.
volatile float OCCUPIED_CM = 8.0;          // car closer than this = taken (app: occupiedDistance)
const int CONFIRM_READINGS = 3;            // same answer this many times before changing
const unsigned long ECHO_TIMEOUT_US = 30000;
const unsigned long PING_EVERY_MS = 70;    // one ping round of all 3 sensors
const int CLOSED_ANGLE = 0, OPEN_ANGLE = 90;
volatile unsigned long CLOSE_DELAY_MS = 3000; // close barrier after gate clear this long (app: gateCloseDelay)
const unsigned long SERVO_STEP_MS = 15;    // 2 degrees every 15 ms
const unsigned long GATE_CONFIRM_MS = 100; // car must be seen this long at the gate
const unsigned long SERVO_SETTLE_MS = 600; // keep pulses on this long after arriving

// Crossing
const unsigned long CAR_MIN_GREEN_MS = 10000;
const unsigned long CAR_BLINK_MS     = 3000;
const unsigned long ALL_RED_MS       = 1000;
volatile unsigned long WALK_MS       = 7000;   // app: crossingTime
const unsigned long WALK_MAX_MS      = 15000;
const unsigned long PED_BLINK_MS     = 3000;
const unsigned long CLEAR_RED_MS     = 1500;
const unsigned long BLINK_HALF_MS    = 250;
const unsigned long IR_CONFIRM_MS    = 500;
const unsigned long DEBOUNCE_MS      = 50;

// Streetlights
volatile unsigned long STREETLIGHT_HOLD_MS = 2000;  // stay on this long after the IR clears (app: lightOffDelay)
const unsigned long IR_DEBOUNCE_MS      = 30;
const int DIM_LEVEL  = 51;                 // night, nobody there: 20% (0..255)
const int FULL_LEVEL = 255;                // night, IR sees something: 100%
const unsigned long LIGHT_PWM_HZ = 5000;
// LDR: bright light = high reading. Below LDR_NIGHT_BELOW = NIGHT.
// Tune it with tests/test_ldr (raw value in daylight vs covered).
volatile int LDR_NIGHT_BELOW = 1500;      // app: nightThreshold
const int LDR_HYSTERESIS  = 100;           // stops flicker near the limit
const unsigned long LDR_READ_EVERY_MS = 500;

// =====================================================================
//                             PINS
// =====================================================================
// Parking
const int TRIG_PIN = 25;
const int ECHO_PINS[3] = {34, 35, 39};
const int SPACE_LED_PINS[3] = {5, 17, 18};
const int SERVO_PIN = 13;
const int GATE_IR_PIN = 33;
const int SDA_PIN = 21, SCL_PIN = 22;
// Crossing
const int CAR_PIN = 12;
const int PED_PIN = 14;
const int BUTTON_PIN = 0;                  // BOOT pin (was GPIO15)
const int CROSS_IR_PIN = 26;
// Streetlights
const int NUM_LIGHTS = 4;
const int LIGHT_PINS[NUM_LIGHTS]    = {2, 23, 16, 15};   // streetlight 4 moved from GPIO1
const int LIGHT_IR_PINS[NUM_LIGHTS] = {4, 19, 27, 32};
const int LDR_PIN = 36;                    // VP, LDR divider middle point

// =====================================================================
//                         SERIAL PRINTING
// =====================================================================
// Every event line starts with the time in seconds, e.g. "[  12.3 s] ..."
#define LOG(...)   do { Serial.printf("[%7.1f s] ", millis() / 1000.0); Serial.printf(__VA_ARGS__); } while (0)

// IR modules: LOW = something detected
bool irSees(int pin) { return digitalRead(pin) == LOW; }

// =====================================================================
//                          SMART PARKING
// =====================================================================
LiquidCrystal_I2C* lcd = nullptr;
Servo barrier;

bool occupied[3] = {false, false, false};
float lastCm[3] = {-1, -1, -1};          // latest middle-of-3 distance, -1 = no echo
int changeCount[3] = {0, 0, 0};
float pingHistory[3][3];                 // [sensor][last 3 readings]
int pingSlot = 0;
int pingsDone = 0;
unsigned long lastPing = 0;
int lastMask = -1;

int barrierAngle = CLOSED_ANGLE;         // where the servo is now
int barrierTarget = CLOSED_ANGLE;        // where it is going
bool servoAttached = false;
unsigned long lastServoStep = 0;
unsigned long servoArrivedAt = 0;

bool gateCar = false;
unsigned long gateSeenSince = 0;
unsigned long lastGateCar = 0;

// Fire all 3 sensors at once (shared trig), time all 3 echoes together
void pingAll(float cm[3]) {
  bool started[3] = {false, false, false}, finished[3] = {false, false, false};
  unsigned long riseAt[3] = {0, 0, 0}, width[3] = {0, 0, 0};

  unsigned long w = millis();            // wait for old echoes to end
  while (millis() - w < 50 &&
         (digitalRead(ECHO_PINS[0]) || digitalRead(ECHO_PINS[1]) || digitalRead(ECHO_PINS[2]))) {}

  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);

  unsigned long t0 = micros();
  while (micros() - t0 < ECHO_TIMEOUT_US) {
    unsigned long now = micros();
    int done = 0;
    for (int i = 0; i < 3; i++) {
      if (finished[i]) { done++; continue; }
      int level = digitalRead(ECHO_PINS[i]);
      if (!started[i] && level == HIGH) { started[i] = true; riseAt[i] = now; }
      else if (started[i] && level == LOW) { width[i] = now - riseAt[i]; finished[i] = true; }
    }
    if (done == 3) break;
  }
  for (int i = 0; i < 3; i++) cm[i] = finished[i] ? width[i] / 58.0 : -1;
}

void showSpaceLed(int i, bool taken) {
  digitalWrite(SPACE_LED_PINS[i], taken ? LOW : HIGH);   // LOW = red, HIGH = green
}

int freeSpaces() {
  int n = 0;
  for (int i = 0; i < 3; i++) if (!occupied[i]) n++;
  return n;
}

void updateLcd() {
  if (lcd == nullptr) return;
  int f = freeSpaces();
  lcd->clear();
  lcd->setCursor(0, 0);
  if (f == 0) {
    lcd->print("PARKING FULL");
  } else {
    lcd->print("Free spaces: ");
    lcd->print(f);
    lcd->print("/3");
  }
  lcd->setCursor(0, 1);                  // e.g. "P1:X P2:- P3:X"
  for (int i = 0; i < 3; i++) {
    lcd->print("P"); lcd->print(i + 1); lcd->print(occupied[i] ? ":X " : ":- ");
  }
}

void setBarrier(int target) {
  if (target == barrierTarget) return;
  barrierTarget = target;
  LOG(">>> Barrier %s\n", target == OPEN_ANGLE ? "OPENING" : "CLOSING");
}

// Moves the servo a little each call; detaches when there (no buzzing, less current)
void servoUpdate() {
  if (barrierAngle != barrierTarget) {
    if (!servoAttached) { barrier.attach(SERVO_PIN, 500, 2400); servoAttached = true; }
    if (millis() - lastServoStep >= SERVO_STEP_MS) {
      lastServoStep = millis();
      int a = barrierAngle + ((barrierTarget > barrierAngle) ? 2 : -2);
      if (abs(barrierTarget - a) < 2) a = barrierTarget;
      barrierAngle = a;
      barrier.write(a);
      if (a == barrierTarget) {
        servoArrivedAt = millis();
        LOG(">>> Barrier %s\n", a == OPEN_ANGLE ? "is OPEN" : "is CLOSED");
      }
    }
  } else if (servoAttached && millis() - servoArrivedAt > SERVO_SETTLE_MS) {
    barrier.detach();
    servoAttached = false;
  }
}

void parkingSetup() {
  pinMode(TRIG_PIN, OUTPUT);
  digitalWrite(TRIG_PIN, LOW);
  for (int i = 0; i < 3; i++) {
    pinMode(ECHO_PINS[i], INPUT);
    pinMode(SPACE_LED_PINS[i], OUTPUT);
    showSpaceLed(i, false);
  }
  pinMode(GATE_IR_PIN, INPUT);

  Wire.begin(SDA_PIN, SCL_PIN);
  byte addr = 0;
  for (byte a : {0x27, 0x3F}) {          // the two usual LCD addresses
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) { addr = a; break; }
  }
  if (addr) {
    lcd = new LiquidCrystal_I2C(addr, 16, 2);
    lcd->init();
    lcd->backlight();
    LOG("LCD found at 0x%02X\n", addr);
  } else {
    LOG("LCD not found at 0x27 or 0x3F - continuing without it\n");
  }

  // Put the barrier closed at start (position unknown, so go straight there)
  barrier.attach(SERVO_PIN, 500, 2400);
  barrier.write(CLOSED_ANGLE);
  servoAttached = true;
  servoArrivedAt = millis();             // detaches after SERVO_SETTLE_MS
  barrierAngle = barrierTarget = CLOSED_ANGLE;

  updateLcd();
  lastMask = 0;
}

void parkingUpdate() {
  // ---- one ping round every PING_EVERY_MS ----
  if (millis() - lastPing >= PING_EVERY_MS) {
    lastPing = millis();
    float cm[3];
    pingAll(cm);
    for (int i = 0; i < 3; i++) pingHistory[i][pingSlot] = cm[i];
    pingSlot = (pingSlot + 1) % 3;
    if (pingsDone < 3) pingsDone++;

    if (pingsDone >= 3) {
      for (int i = 0; i < 3; i++) {
        float a = pingHistory[i][0], b = pingHistory[i][1], c = pingHistory[i][2];
        float mid = max(min(a, b), min(max(a, b), c));   // middle of three
        lastCm[i] = mid;
        if (mid <= 0) continue;          // no echo: keep the old state
        bool nowTaken = mid < OCCUPIED_CM;
        if (nowTaken != occupied[i]) {
          if (++changeCount[i] >= CONFIRM_READINGS) {
            occupied[i] = nowTaken;
            changeCount[i] = 0;
            LOG("P%d: %s (%.1f cm)\n", i + 1, nowTaken ? "TAKEN" : "free", mid);
          }
        } else {
          changeCount[i] = 0;
        }
      }
    }

    int mask = 0;
    for (int i = 0; i < 3; i++) {
      showSpaceLed(i, occupied[i]);
      if (occupied[i]) mask |= (1 << i);
    }
    if (mask != lastMask) {              // only redraw when something changed
      updateLcd();
      lastMask = mask;
      LOG("Free spaces: %d/3\n", freeSpaces());
    }
  }

  // ---- gate ----
  bool seen = irSees(GATE_IR_PIN);
  if (seen) {
    if (gateSeenSince == 0) gateSeenSince = millis();
    lastGateCar = millis();
  } else {
    gateSeenSince = 0;
  }
  bool confirmed = seen && (millis() - gateSeenSince >= GATE_CONFIRM_MS);
  if (confirmed && !gateCar) {
    if (freeSpaces() > 0) LOG(">>> Car at gate, a space is free\n");
    else                  LOG(">>> Car at gate but PARKING FULL: staying closed\n");
  }
  if (!seen && gateCar) LOG(">>> Gate IR: clear\n");
  gateCar = confirmed;

  if (gateCar && freeSpaces() > 0) setBarrier(OPEN_ANGLE);
  if (barrierTarget == OPEN_ANGLE && !seen && millis() - lastGateCar > CLOSE_DELAY_MS)
    setBarrier(CLOSED_ANGLE);

  servoUpdate();
}

// =====================================================================
//                        PEDESTRIAN CROSSING
// =====================================================================
const char* const PHASE_NAMES[] = {
  "Cars GREEN, pedestrians RED",
  "Cars green BLINKING (warning)",
  "All RED (safety gap)",
  "Cars RED, pedestrians WALK",
  "Walk green BLINKING (hurry up)",
  "All RED (clearing)"
};

Phase phase = CARS_GO;
unsigned long phaseStart = 0;
bool requestPending = false;
PairColor carNow = OFF, pedNow = OFF;

bool irSomeone = false;          // raw reading
bool irPresent = false;          // seen for IR_CONFIRM_MS
bool irArmed = true;             // IR may ask again only after it has seen nobody
unsigned long irSeenSince = 0;

void setPair(int pin, PairColor c) {
  if (c == OFF) { pinMode(pin, INPUT); return; }   // both LEDs dark
  pinMode(pin, OUTPUT);
  digitalWrite(pin, c == GREEN ? HIGH : LOW);
}

// The only place both lights change. Refuses car green + walk green, and
// switches the light going to red first so the two greens never overlap.
void setLights(PairColor car, PairColor ped) {
  if (car == GREEN && ped == GREEN) {
    LOG("!!! SAFETY: refused car GREEN + walk GREEN together\n");
    car = RED; ped = RED;
  }
  if (car != GREEN) { setPair(CAR_PIN, car); setPair(PED_PIN, ped); }
  else              { setPair(PED_PIN, ped); setPair(CAR_PIN, car); }
  carNow = car; pedNow = ped;
}

void enterPhase(Phase p) {
  phase = p;
  phaseStart = millis();
  switch (p) {
    case CARS_GO:        setLights(GREEN, RED); break;
    case CARS_WARN:      setLights(GREEN, RED); break;
    case ALL_RED_BEFORE: setLights(RED,   RED); break;
    case WALK:           setLights(RED, GREEN); break;
    case WALK_WARN:      setLights(RED, GREEN); break;
    case ALL_RED_AFTER:  setLights(RED,   RED); break;
  }
  LOG("[%.1f s] %s\n", millis() / 1000.0, PHASE_NAMES[p]);
}

bool blinkOn(unsigned long elapsed) { return (elapsed / BLINK_HALF_MS) % 2 == 0; }

bool buttonPressed() {
  static int lastStable = HIGH, lastRead = HIGH;
  static unsigned long changedAt = 0;
  int r = digitalRead(BUTTON_PIN);
  if (r != lastRead) { lastRead = r; changedAt = millis(); }
  if (millis() - changedAt > DEBOUNCE_MS && r != lastStable) {
    lastStable = r;
    if (r == LOW) { LOG("  Button pressed\n"); return true; }
  }
  return false;
}

void updateCrossIr() {
  bool s = irSees(CROSS_IR_PIN);
  if (s && !irSomeone) irSeenSince = millis();
  if (s != irSomeone) LOG("  Crossing IR: %s\n", s ? "someone" : "nobody");
  irSomeone = s;
  irPresent = irSomeone && (millis() - irSeenSince >= IR_CONFIRM_MS);
}

void addRequest(const char* source) {
  if (!requestPending) {
    requestPending = true;
    LOG(">>> Crossing request from %s\n", source);
  }
}

void crossingSetup() {
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  pinMode(CROSS_IR_PIN, INPUT);
  setLights(RED, RED);                   // start safe: everything red
}

void crossingStart() { enterPhase(CARS_GO); }

void crossingUpdate() {
  updateCrossIr();

  if (phase == CARS_GO || phase == CARS_WARN) {
    if (buttonPressed()) addRequest("button");
    if (!irSomeone) irArmed = true;
    if (irPresent && irArmed) addRequest("IR sensor");
  } else {
    buttonPressed();                     // keep debouncer in step, ignore mid-crossing
  }

  unsigned long t = millis() - phaseStart;
  switch (phase) {
    case CARS_GO:
      if (requestPending && t >= CAR_MIN_GREEN_MS) enterPhase(CARS_WARN);
      break;
    case CARS_WARN:
      setPair(CAR_PIN, blinkOn(t) ? GREEN : OFF);   // green <-> off, never walk
      if (t >= CAR_BLINK_MS) enterPhase(ALL_RED_BEFORE);
      break;
    case ALL_RED_BEFORE:
      if (t >= ALL_RED_MS) {
        requestPending = false;
        irArmed = false;
        enterPhase(WALK);
      }
      break;
    case WALK:
      if (t >= WALK_MAX_MS || (t >= WALK_MS && !irPresent)) enterPhase(WALK_WARN);
      break;
    case WALK_WARN:
      if (carNow == RED) setPair(PED_PIN, blinkOn(t) ? GREEN : OFF);
      if (t >= PED_BLINK_MS) enterPhase(ALL_RED_AFTER);
      break;
    case ALL_RED_AFTER:
      if (t >= CLEAR_RED_MS) enterPhase(CARS_GO);
      break;
  }
}

// =====================================================================
//                           STREETLIGHTS
// =====================================================================
ESP32PWM lightPwm[NUM_LIGHTS];           // PWM through ESP32Servo, so it never clashes with the servo
int lightLevel[NUM_LIGHTS] = {-1, -1, -1, -1};
unsigned long lastSeen[NUM_LIGHTS] = {0, 0, 0, 0};
unsigned long rawSince[NUM_LIGHTS] = {0, 0, 0, 0};
bool rawState[NUM_LIGHTS] = {false, false, false, false};
bool carHeld[NUM_LIGHTS] = {false, false, false, false};

bool isNight = false;
int ldrRaw = -1;

// Set by the cloud task from the app's settings/commands (lighting_module).
volatile bool lightsAuto = true;
volatile bool lightsManualOn = false;
unsigned long lastLdrRead = 0;

void setLightLevel(int i, int level) {
  if (level == lightLevel[i]) return;
  lightLevel[i] = level;
  lightPwm[i].write(level);
}

// Reads the LDR (average of 16) and decides day / night with hysteresis
void updateLdr(bool force) {
  if (!force && millis() - lastLdrRead < LDR_READ_EVERY_MS) return;
  lastLdrRead = millis();
  long sum = 0;
  for (int k = 0; k < 16; k++) sum += analogRead(LDR_PIN);
  int raw = sum / 16;
  bool wasNight = isNight;
  if (force) isNight = raw < LDR_NIGHT_BELOW;
  else if (!isNight && raw < LDR_NIGHT_BELOW - LDR_HYSTERESIS) isNight = true;
  else if (isNight && raw > LDR_NIGHT_BELOW + LDR_HYSTERESIS) isNight = false;
  ldrRaw = raw;
  if (force || isNight != wasNight) LOG(">>> LDR %d: it is now %s\n", raw, isNight ? "NIGHT: streetlights dim" : "DAY: streetlights off");
}

void streetlightsSetup() {
  pinMode(LDR_PIN, INPUT);
  analogSetPinAttenuation(LDR_PIN, ADC_11db);   // full 0..3.3 V range
  for (int i = 0; i < NUM_LIGHTS; i++) {
    pinMode(LIGHT_IR_PINS[i], INPUT);
    lightPwm[i].attachPin(LIGHT_PINS[i], LIGHT_PWM_HZ, 8);   // 8 bit: 0..255
    setLightLevel(i, 0);
  }
  updateLdr(true);
}

void streetlightsUpdate() {
  updateLdr(false);
  for (int i = 0; i < NUM_LIGHTS; i++) {
    bool s = irSees(LIGHT_IR_PINS[i]);
    if (s != rawState[i]) { rawState[i] = s; rawSince[i] = millis(); }
    bool sees = rawState[i] && (millis() - rawSince[i] >= IR_DEBOUNCE_MS);
    if (sees) lastSeen[i] = millis();

    bool car = sees || (carHeld[i] && millis() - lastSeen[i] < STREETLIGHT_HOLD_MS);
    if (car != carHeld[i]) {
      carHeld[i] = car;
      LOG("Streetlight %d IR: %s\n", i + 1, car ? "something there" : "clear");
    }
    // Day: off.  Night: dim, full brightness while the IR sees something.
    int level = !isNight ? 0 : (car ? FULL_LEVEL : DIM_LEVEL);
    // Added: manual mode from the app (autoMode off) overrides the automation.
    if (!lightsAuto) level = lightsManualOn ? FULL_LEVEL : 0;
    setLightLevel(i, level);
  }
}

// =====================================================================
//                     STATUS BLOCK (Serial Monitor)
// =====================================================================
void printStatus() {
  static unsigned long lastStatus = 0;
  if (millis() - lastStatus < STATUS_EVERY_MS) return;
  lastStatus = millis();

  Serial.printf("---------------- status at %.1f s ----------------\n", millis() / 1000.0);
  Serial.print("PARKING  ");
  for (int i = 0; i < 3; i++) {
    if (lastCm[i] > 0) Serial.printf("P%d %5.1f cm %-5s | ", i + 1, lastCm[i], occupied[i] ? "TAKEN" : "free");
    else               Serial.printf("P%d  no echo %-5s | ", i + 1, occupied[i] ? "TAKEN" : "free");
  }
  Serial.printf("free %d/3 %s\n", freeSpaces(), freeSpaces() == 0 ? "(FULL)" : "");
  Serial.printf("GATE     IR %-5s | barrier %s (angle %d, target %d) | LCD %s\n",
                irSees(GATE_IR_PIN) ? "CAR" : "clear",
                barrierAngle == OPEN_ANGLE ? "OPEN" : (barrierAngle == CLOSED_ANGLE ? "CLOSED" : "MOVING"),
                barrierAngle, barrierTarget, lcd ? "ok" : "NOT FOUND");
  Serial.printf("CROSSING %s (%lu s in phase) | cars %s, walk %s\n",
                PHASE_NAMES[phase], (millis() - phaseStart) / 1000,
                carNow == GREEN ? "GREEN" : "RED", pedNow == GREEN ? "GREEN" : "RED");
  Serial.printf("         button %s | IR %s | request %s\n",
                digitalRead(BUTTON_PIN) == LOW ? "PRESSED" : "up",
                irSomeone ? "someone" : "nobody", requestPending ? "WAITING" : "none");
  Serial.printf("LIGHTS   LDR %d -> %s | ", ldrRaw, isNight ? "NIGHT" : "DAY");
  for (int i = 0; i < NUM_LIGHTS; i++) {
    Serial.printf("SL%d %s %3d%% | ", i + 1, irSees(LIGHT_IR_PINS[i]) ? "IR!" : "   ",
                  lightLevel[i] * 100 / 255);
  }
  Serial.println();
}

// =====================================================================
//                        ARDUINO ENTRY POINTS
// =====================================================================
void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println();
  Serial.println("=================================================");
  Serial.println(" Smart Road - complete project");
  Serial.println("=================================================");
  for (int t = 0; t < 4; t++) ESP32PWM::allocateTimer(t);   // servo + streetlight PWM
  crossingSetup();        // lights to all-red first, so they are safe immediately
  streetlightsSetup();
  parkingSetup();
  delay(1000);            // short all-red pause at start (setup only)
  crossingStart();
  LOG("Setup done. Status every %lu ms.\n", STATUS_EVERY_MS);
  startCloud();           // added: WiFi + Firebase in a separate task
}

void loop() {
  applyAppCommands();     // added: gate / crossing commands from the app
  parkingUpdate();
  crossingUpdate();
  streetlightsUpdate();
  printStatus();
}

// =====================================================================
//                     FIREBASE CLOUD CONNECTION
//          (added by the backend team - see docs/data_contract.md)
// =====================================================================
// Everything here runs in its own FreeRTOS task on core 0. loop() runs on
// core 1, so slow internet requests never pause the parking, crossing or
// streetlight timing above. The task only READS the variables above, and
// passes app commands to loop() through the app* flags.

const char* FIREBASE_API_KEY = "AIzaSyCpDnmEmYxddFswXCiXDTeuLJTSom7yAT0";   // identifies the project, not a secret
const char* DATABASE_URL     = "https://iosphere-643dc-default-rtdb.europe-west1.firebasedatabase.app";

const unsigned long REPORT_EVERY_MS    = 2000;           // sensors + actuators
const unsigned long HEARTBEAT_EVERY_MS = 10000;          // status/lastSeen
const unsigned long HISTORY_EVERY_MS   = 30000;          // free spaces history
const unsigned long TOKEN_REFRESH_MS   = 50UL * 60UL * 1000UL;   // login lasts 60 min
const unsigned long NO_ECHO_ALERT_MS   = 10000;          // ultrasonic silent this long = sensorFailure
const int MAX_HISTORY_READINGS         = 200;

WiFiClientSecure secureClient;
String idToken = "";
bool signedIn = false;
unsigned long tokenAt = 0;

// Commands from the app, handed to loop() (core 1)
volatile bool appOpenGate = false;
volatile bool appCloseGate = false;
volatile bool appCrossRequest = false;

// Called from loop(): applies app commands using the existing functions
void applyAppCommands() {
  if (appOpenGate) {
    appOpenGate = false;
    LOG(">>> App: open the barrier\n");
    lastGateCar = millis();              // closes CLOSE_DELAY_MS later by the normal rule
    setBarrier(OPEN_ANGLE);
  }
  if (appCloseGate) {
    appCloseGate = false;
    LOG(">>> App: close the barrier\n");
    setBarrier(CLOSED_ANGLE);
  }
  if (appCrossRequest) {
    appCrossRequest = false;
    if (phase == CARS_GO || phase == CARS_WARN) addRequest("app");
  }
}

// ---------------------------------------------------------------------
// WiFi and login
// ---------------------------------------------------------------------
void ensureWifi() {
  if (WiFi.status() == WL_CONNECTED) return;
  signedIn = false;
  LOG("Cloud: connecting to WiFi \"%s\" ...\n", WIFI_SSID);
  WiFi.disconnect();
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) vTaskDelay(pdMS_TO_TICKS(250));
  if (WiFi.status() == WL_CONNECTED) LOG("Cloud: WiFi connected, IP %s\n", WiFi.localIP().toString().c_str());
  else LOG("Cloud: WiFi not available, retrying...\n");
}

bool signIn() {
  HTTPClient http;
  String url = String("https://identitytoolkit.googleapis.com/v1/accounts:signInWithPassword?key=") + FIREBASE_API_KEY;
  http.begin(secureClient, url);
  http.setTimeout(8000);
  http.addHeader("Content-Type", "application/json");

  JsonDocument request;
  request["email"] = DEVICE_EMAIL;
  request["password"] = DEVICE_PASSWORD;
  request["returnSecureToken"] = true;
  String body;
  serializeJson(request, body);

  int code = http.POST(body);
  String response = http.getString();
  http.end();
  if (code != 200) {
    LOG("Cloud: sign-in FAILED (%d) - check DEVICE_EMAIL / DEVICE_PASSWORD in secrets.h\n", code);
    signedIn = false;
    return false;
  }

  JsonDocument result;
  deserializeJson(result, response);
  idToken = result["idToken"].as<String>();
  tokenAt = millis();
  signedIn = true;
  LOG("Cloud: signed in as %s\n", DEVICE_EMAIL);
  return true;
}

// One request to the Realtime Database REST API. Returns the HTTP code.
int firebaseRequest(const char* method, const String& path, const String& body, String* response, const String& extraQuery) {
  if (WiFi.status() != WL_CONNECTED || !signedIn) return -1;
  HTTPClient http;
  String url = String(DATABASE_URL) + path + ".json?auth=" + idToken + extraQuery;
  http.begin(secureClient, url);
  http.setTimeout(8000);
  http.addHeader("Content-Type", "application/json");
  int code = http.sendRequest(method, body);
  String text = http.getString();
  http.end();
  if (response != nullptr) *response = text;
  if (code == 401) signedIn = false;     // login expired: sign in again
  if (code != 200) LOG("Cloud: %s %s failed (%d) %s\n", method, path.c_str(), code, text.c_str());
  return code;
}

int patchRoot(JsonDocument& doc) {
  String body;
  serializeJson(doc, body);
  return firebaseRequest("PATCH", "/", body, nullptr, "");
}

// ---------------------------------------------------------------------
// What the app sees (keys from docs/data_contract.md section 6)
// ---------------------------------------------------------------------
const char* carLightText() {
  if (phase == CARS_GO) return "GREEN";
  if (phase == CARS_WARN) return "BLINKING";
  return "RED";
}

const char* walkSignalText() {
  if (phase == WALK) return "WALK";
  if (phase == WALK_WARN) return "BLINKING";
  return "STOP";
}

String lcdText() {
  int f = freeSpaces();
  if (f == 0) return "PARKING FULL";
  return String("Free spaces: ") + f + "/3";
}

void writeInfo() {
  JsonDocument doc;
  JsonObject parking = doc["devices/parking_module/info"].to<JsonObject>();
  parking["name"] = "Smart Parking";      parking["owner"] = "Hardware team"; parking["type"] = "parking";    parking["firmware"] = "esp32-1.0";
  JsonObject crossing = doc["devices/pedestrian_module/info"].to<JsonObject>();
  crossing["name"] = "Pedestrian Crossing"; crossing["owner"] = "Hardware team"; crossing["type"] = "pedestrian"; crossing["firmware"] = "esp32-1.0";
  JsonObject lights = doc["devices/lighting_module/info"].to<JsonObject>();
  lights["name"] = "Smart Street Lighting"; lights["owner"] = "Hardware team"; lights["type"] = "lighting";   lights["firmware"] = "esp32-1.0";
  if (patchRoot(doc) == 200) LOG("Cloud: module info written\n");
}

void reportState(bool withHeartbeat) {
  JsonDocument doc;
  String p = "devices/parking_module/";
  for (int i = 0; i < 3; i++) {
    String slot = String("slot") + (i + 1);
    doc[p + "sensors/" + slot + "Distance"] = lastCm[i] > 0 ? round(lastCm[i] * 10) / 10.0 : -1;
    doc[p + "sensors/" + slot + "Occupied"] = occupied[i];
    doc[p + "actuators/" + slot + "Led"] = occupied[i] ? "RED" : "GREEN";
  }
  doc[p + "sensors/freeSlots"] = freeSpaces();
  doc[p + "sensors/carAtGate"] = gateCar;
  doc[p + "actuators/gate"] = barrierTarget == OPEN_ANGLE ? "OPEN" : "CLOSED";
  doc[p + "actuators/lcdText"] = lcdText();

  String c = "devices/pedestrian_module/";
  doc[c + "sensors/crossRequest"] = requestPending;
  doc[c + "sensors/pedestrianDetected"] = irSomeone;
  doc[c + "actuators/carLight"] = carLightText();
  doc[c + "actuators/walkSignal"] = walkSignalText();

  String l = "devices/lighting_module/";
  doc[l + "sensors/ldrRaw"] = ldrRaw;
  doc[l + "sensors/isNight"] = isNight;
  for (int i = 0; i < NUM_LIGHTS; i++) {
    String light = String("light") + (i + 1);
    doc[l + "sensors/" + light + "Detected"] = carHeld[i];
    doc[l + "actuators/" + light + "Level"] = lightLevel[i] < 0 ? 0 : lightLevel[i] * 100 / 255;
  }

  if (withHeartbeat) {
    const char* modules[3] = {"parking_module", "pedestrian_module", "lighting_module"};
    for (int m = 0; m < 3; m++) {
      String s = String("devices/") + modules[m] + "/status/";
      doc[s + "lastSeen"][".sv"] = "timestamp";
      doc[s + "rssi"] = WiFi.RSSI();
      doc[s + "ip"] = WiFi.localIP().toString();
    }
  }
  patchRoot(doc);
}

// ---------------------------------------------------------------------
// Settings and commands from the app
// ---------------------------------------------------------------------
String lastGateCommand = "";
String lastWalkCommand = "";
bool firstPoll = true;

void setCommand(const char* moduleId, const char* commandName, const char* value) {
  String path = String("/devices/") + moduleId + "/commands/" + commandName;
  firebaseRequest("PUT", path, String("\"") + value + "\"", nullptr, "");
}

void readSettings(JsonDocument& devices) {
  JsonVariant parking = devices["parking_module"]["settings"];
  if (!parking["occupiedDistance"].isNull() && parking["occupiedDistance"].as<float>() > 0)
    OCCUPIED_CM = parking["occupiedDistance"].as<float>();
  if (!parking["gateCloseDelay"].isNull() && parking["gateCloseDelay"].as<float>() > 0)
    CLOSE_DELAY_MS = (unsigned long)(parking["gateCloseDelay"].as<float>() * 1000);

  JsonVariant crossing = devices["pedestrian_module"]["settings"];
  if (!crossing["crossingTime"].isNull() && crossing["crossingTime"].as<float>() > 0)
    WALK_MS = (unsigned long)(crossing["crossingTime"].as<float>() * 1000);

  JsonVariant lights = devices["lighting_module"]["settings"];
  if (!lights["nightThreshold"].isNull() && lights["nightThreshold"].as<int>() > 0)
    LDR_NIGHT_BELOW = lights["nightThreshold"].as<int>();
  if (!lights["lightOffDelay"].isNull() && lights["lightOffDelay"].as<float>() >= 0)
    STREETLIGHT_HOLD_MS = (unsigned long)(lights["lightOffDelay"].as<float>() * 1000);
  if (!lights["autoMode"].isNull()) lightsAuto = lights["autoMode"].as<bool>();
}

void readCommands(JsonDocument& devices) {
  String gate = devices["parking_module"]["commands"]["gate"] | "";
  String walk = devices["pedestrian_module"]["commands"]["walkSignal"] | "";
  String light = devices["lighting_module"]["commands"]["streetLight"] | "";

  // On the first read only remember the values: old commands must not fire at boot.
  if (!firstPoll && gate != lastGateCommand) {
    if (gate == "OPEN") appOpenGate = true;
    if (gate == "CLOSED") appCloseGate = true;
  }
  lastGateCommand = gate;

  if (!firstPoll && walk != lastWalkCommand && walk == "WALK") {
    appCrossRequest = true;
    setCommand("pedestrian_module", "walkSignal", "STOP");   // request taken
    walk = "STOP";
  }
  lastWalkCommand = walk;

  lightsManualOn = (light == "ON");
  firstPoll = false;

  // The barrier closed by itself: put the command back so the next OPEN counts again.
  if (lastGateCommand == "OPEN" && barrierTarget == CLOSED_ANGLE && !appOpenGate) {
    setCommand("parking_module", "gate", "CLOSED");
    lastGateCommand = "CLOSED";
  }
}

void pollApp() {
  String response;
  if (firebaseRequest("GET", "/devices", "", &response, "") != 200) return;
  JsonDocument devices;
  if (deserializeJson(devices, response)) return;
  readSettings(devices);
  readCommands(devices);
}

// ---------------------------------------------------------------------
// Alerts (sent once when a condition starts) and history
// ---------------------------------------------------------------------
bool alertActive[3] = {false, false, false};   // parkingFull, gateBlocked, sensorFailure
unsigned long noEchoSince[3] = {0, 0, 0};

bool sendAlert(const char* moduleId, const char* type, const char* severity, const String& message) {
  JsonDocument alert;
  alert["moduleId"] = moduleId;
  alert["type"] = type;
  alert["severity"] = severity;
  alert["message"] = message;
  alert["timestamp"][".sv"] = "timestamp";
  alert["acknowledged"] = false;
  String body;
  serializeJson(alert, body);
  bool ok = firebaseRequest("POST", "/alerts", body, nullptr, "") == 200;
  if (ok) LOG("Cloud: ALERT %s - %s\n", type, message.c_str());
  return ok;
}

void updateAlert(int index, bool condition, const char* moduleId, const char* type, const char* severity, const String& message) {
  if (!condition) { alertActive[index] = false; return; }
  if (alertActive[index]) return;
  if (sendAlert(moduleId, type, severity, message)) alertActive[index] = true;
}

void checkAlerts() {
  bool full = freeSpaces() == 0;
  updateAlert(0, full, "parking_module", "parkingFull", "info", "All 3 parking spaces are occupied");
  updateAlert(1, full && gateCar, "parking_module", "gateBlocked", "warning", "A car is waiting at the gate but the parking is full");

  int silentSensor = 0;
  for (int i = 0; i < 3; i++) {
    if (lastCm[i] > 0) { noEchoSince[i] = 0; continue; }
    if (noEchoSince[i] == 0) noEchoSince[i] = millis();
    if (millis() - noEchoSince[i] > NO_ECHO_ALERT_MS) silentSensor = i + 1;
  }
  updateAlert(2, silentSensor > 0, "parking_module", "sensorFailure", "warning",
              String("Ultrasonic sensor P") + silentSensor + " gives no echo");
}

int historyPushes = 0;

void deleteOldHistory() {
  const String path = "/history/parking_module/freeSlots";
  String keys;
  if (firebaseRequest("GET", path, "", &keys, "&shallow=true") != 200) return;
  JsonDocument shallow;
  if (deserializeJson(shallow, keys)) return;
  int extra = shallow.as<JsonObject>().size() - MAX_HISTORY_READINGS;
  if (extra <= 0) return;

  String oldest;
  String query = String("&orderBy=%22timestamp%22&limitToFirst=") + extra;
  if (firebaseRequest("GET", path, "", &oldest, query) != 200) return;
  JsonDocument oldReadings;
  if (deserializeJson(oldReadings, oldest)) return;
  JsonDocument deletions;
  for (JsonPair reading : oldReadings.as<JsonObject>()) {
    deletions[String("history/parking_module/freeSlots/") + reading.key().c_str()] = nullptr;
  }
  patchRoot(deletions);
}

void saveHistory() {
  JsonDocument reading;
  reading["value"] = freeSpaces();
  reading["timestamp"][".sv"] = "timestamp";
  String body;
  serializeJson(reading, body);
  firebaseRequest("POST", "/history/parking_module/freeSlots", body, nullptr, "");
  if (++historyPushes % 10 == 0) deleteOldHistory();
}

// ---------------------------------------------------------------------
// The cloud task
// ---------------------------------------------------------------------
void cloudTask(void* unused) {
  WiFi.mode(WIFI_STA);
  secureClient.setInsecure();            // HTTPS without certificate checking (simple for a student project)
  unsigned long lastReport = 0, lastBeat = 0, lastHistory = 0;

  for (;;) {
    ensureWifi();
    bool tokenOld = signedIn && millis() - tokenAt > TOKEN_REFRESH_MS;
    if (WiFi.status() == WL_CONNECTED && (!signedIn || tokenOld)) {
      if (signIn() && !tokenOld) writeInfo();
    }

    if (signedIn) {
      bool beatDue = lastBeat == 0 || millis() - lastBeat >= HEARTBEAT_EVERY_MS;
      if (beatDue || millis() - lastReport >= REPORT_EVERY_MS) {
        reportState(beatDue);
        lastReport = millis();
        if (beatDue) lastBeat = millis();
      }
      pollApp();
      checkAlerts();
      if (lastHistory == 0 || millis() - lastHistory >= HISTORY_EVERY_MS) {
        saveHistory();
        lastHistory = millis();
      }
    }
    vTaskDelay(pdMS_TO_TICKS(200));
  }
}

void startCloud() {
  xTaskCreatePinnedToCore(cloudTask, "cloud", 16384, nullptr, 1, nullptr, 0);
  LOG("Cloud task started (WiFi + Firebase on core 0)\n");
}
