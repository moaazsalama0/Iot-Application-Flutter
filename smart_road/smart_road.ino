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

  Libraries: ESP32Servo, LiquidCrystal I2C (Frank de Brabander).
  Board: Tools > Board > esp32 > ESP32 Dev Module.
  Use a phone charger / powered USB if the servo resets the board.
*/

#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <ESP32Servo.h>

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
const float OCCUPIED_CM = 8.0;             // car closer than this = taken
const int CONFIRM_READINGS = 3;            // same answer this many times before changing
const unsigned long ECHO_TIMEOUT_US = 30000;
const unsigned long PING_EVERY_MS = 70;    // one ping round of all 3 sensors
const int CLOSED_ANGLE = 0, OPEN_ANGLE = 90;
const unsigned long CLOSE_DELAY_MS = 3000; // close barrier after gate clear this long
const unsigned long SERVO_STEP_MS = 15;    // 2 degrees every 15 ms
const unsigned long GATE_CONFIRM_MS = 100; // car must be seen this long at the gate
const unsigned long SERVO_SETTLE_MS = 600; // keep pulses on this long after arriving

// Crossing
const unsigned long CAR_MIN_GREEN_MS = 10000;
const unsigned long CAR_BLINK_MS     = 3000;
const unsigned long ALL_RED_MS       = 1000;
const unsigned long WALK_MS          = 7000;
const unsigned long WALK_MAX_MS      = 15000;
const unsigned long PED_BLINK_MS     = 3000;
const unsigned long CLEAR_RED_MS     = 1500;
const unsigned long BLINK_HALF_MS    = 250;
const unsigned long IR_CONFIRM_MS    = 500;
const unsigned long DEBOUNCE_MS      = 50;

// Streetlights
const unsigned long STREETLIGHT_HOLD_MS = 2000;  // stay on this long after the IR clears
const unsigned long IR_DEBOUNCE_MS      = 30;
const int DIM_LEVEL  = 0;                 // night, nobody there: 20% (0..255)
const int FULL_LEVEL = 255;                // night, IR sees something: 100%
const unsigned long LIGHT_PWM_HZ = 5000;
// LDR: bright light = high reading. Below LDR_NIGHT_BELOW = NIGHT.
// Tune it with tests/test_ldr (raw value in daylight vs covered).
const int LDR_NIGHT_BELOW = 500;
const int LDR_HYSTERESIS  = 100;           // stops flicker near the limit
const unsigned long LDR_READ_EVERY_MS = 500;

// =====================================================================
//                             PINS
// =====================================================================
// Parking
const int TRIG_PIN = 25;
const int ECHO_PINS[3] = {35, 34, 39};
const int SPACE_LED_PINS[3] = {5, 17, 18};
const int SERVO_PIN = 13;
const int GATE_IR_PIN = 33;
const int SDA_PIN = 21, SCL_PIN = 22;
// Crossing
const int CAR_PIN = 12;
const int PED_PIN = 14;
const int BUTTON_PIN = 15;                  // BOOT pin (was GPIO15)
const int CROSS_IR_PIN = 26;
// Streetlights
const int NUM_LIGHTS = 4;
const int LIGHT_PINS[NUM_LIGHTS]    = {2, 23, 16, 1};   // streetlight 4 moved from GPIO1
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
}

void loop() {
  parkingUpdate();
  crossingUpdate();
  streetlightsUpdate();
  printStatus();
}
