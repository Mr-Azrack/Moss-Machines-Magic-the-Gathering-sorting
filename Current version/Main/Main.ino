#include <LiquidCrystal_I2C.h>
#include <Stepper.h>
#include <Wire.h>
#include "Adafruit_VL6180X.h"
#include "motion_profile.h"

// ============================================================
// ERROR CODES — mirrors error_codes.py on the PC side
// Format: <Error,EXXX,short description>
// ============================================================
#define EC_TOF_NOT_FOUND      "E501"
#define EC_TOF_SYS_ERR        "E502"
#define EC_TOF_ECE            "E503"
#define EC_TOF_NO_CONVERGE    "E504"
#define EC_PICKUP_RETRY       "E505"
#define EC_OVERFLOW_FULL      "E506"
#define EC_CMD_NOT_STARTED    "E507"
#define EC_CMD_STARTED        "E508"
#define EC_NOT_AT_HOME        "E509"
#define EC_HOME_X_FAIL        "E510"
#define EC_HOME_Y_FAIL        "E511"
#define EC_HOME_Z_FAIL        "E512"
#define EC_BUF_OVERFLOW       "E513"
#define EC_UNKNOWN_CMD        "E514"
#define EC_LOADING_POSITION   "E515"
#define EC_Z_TRAVEL_HEIGHT     "E516"
#define EC_LOADING_SEEK_FAIL    "E517"
#define EC_TRAY_X_LIMIT          "E518"
#define EC_CYCLE_STOPPED          "E519"
#define FIRMWARE_ID             "MOSS-75B1CAB9A26199CC"

#define REPORT_ERROR(code, msg) \
  do { \
    Serial.println("<Error," + String(code) + "," + String(msg) + ">"); \
    lcd.setCursor(0, 1); lcd.print(String(code) + " " + String(msg).substring(0, 11)); \
  } while(0)

enum Pins {
    Zmin = 18, Xmin = 3, Ymin = 14, Xmax = 2, Ymax = 15, Zmax = 19,
    Lights = 8, Vacuum1 = 9, Vacuum2 = 10,
    Xenable = 38, Yenable = 56, Zenable = 62, E0enable = 24, E1enable = 30,
    Xstep = 54, Ystep = 60, Zstep = 46, E0step = 26, E1step = 36,
    Xdir = 55, Ydir = 61, Zdir = 48, E0dir = 28, E1dir = 34
};

const byte DEFAULT_LIGHT_BRIGHTNESS = 100; // 0..255 PWM on RAMPS D8

Adafruit_VL6180X vl = Adafruit_VL6180X();
LiquidCrystal_I2C lcd(0x27, 16, 2);

boolean atHomePosition = false;
boolean machineStarted = false;
boolean loadingParked = false;           // Xmax/Ymin switches asserted, Z fully raised
boolean loadingReturnReady = false;      // Returned to calibrated pickup/home
boolean loadingMotionActive = false;     // STOP responsive during parking
boolean loadingRecoveryRequired = false; // interrupted move -> empty hopper and HOME
boolean abortRequested = false;
byte PickupRetry;
long pickupRangeMmLast = -1, pickupStepsLast = 0, pickupCheckMmLast = -1;
const byte STOP_BYTE = 0x18;
const byte COMMAND_CAPACITY = 96;
char commandBuffer[COMMAND_CAPACITY];
byte commandLength = 0;
bool discardCommand = false;

const char* MatchingValues[] = {"RejectCard", "tray1", "tray7", "tray14", "tray18","tray25", "tray26", "tray27", "tray28", "tray29", "tray30", "tray31", "tray32"};
const int loopStart[] = {33, 1, 7, 14, 18, 25, 26, 27, 28, 29, 30, 31, 32};
const int loopEnd[] = {33, 6, 13, 17, 24, 25, 26, 27, 28, 29, 30, 31, 32};
boolean match = 0;
const int xOffsets[6] = {-3, -2, -1, 1, 2, 3};
const int yOffsets[4] = {-2, -1, 1, 2};
const short X[6][5]={{31,27,21,28,32},{23,11,9,12,24},{17,5,1,6,18},{19,7,2,8,20},{25,13,10,14,26},{33,29,22,30,34}};
const short Y[4][7]={{32,24,18,16,20,26,34},{28,12,6,4,8,14,30},{27,11,5,3,7,13,29},{31,23,17,15,19,25,33}};
short CountArray[35], upcount;
String AssignedTrayValue[35], Tempval1;
uint8_t range[6];

byte X_ENDSTOP_MIN, Y_ENDSTOP_MIN, Z_ENDSTOP_MIN, X_ENDSTOP_MAX, Y_ENDSTOP_MAX, Z_ENDSTOP_MAX;
long zPositionSteps = 0;
const long Z_SOFT_MAX_STEPS = 155000L;  // Automatic sorting travel cap.
const long Z_MANUAL_CAL_MAX_STEPS = 155000L;  // Manual calibration maximum; keep manual jogs supervised.
const short PICKUP_CONTACT_MM = 5;
const long PICKUP_COMPRESSION_STEPS = 3740L;  // ~4.0 mm extra cup compression at Zcal 935.
// Positive Z is downward from the fixed camera/home plane.
const long CARRY_DEPTH_STEPS = 28050L;  // 30 mm at calibrated Zcal=935.
const long MIN_EMPTY_CARRY_RANGE_MM = 30L; // Keep empty stack well separated from a held card.
const long CARRY_PICKUP_VERIFY_MM = 15L;  // Held-card verification at the lower plane.
const byte MAX_PICKUP_ATTEMPTS = 3;
// Vacuum1 establishes the seal, then remains off during the carry; the check valve holds vacuum.
const unsigned short PICKUP_VACUUM_PULSE_MS = 1000;
// Vacuum2 gives a short positive-pressure pulse at the bin; tune after the first controlled test.
const unsigned short VACUUM_BLOWOFF_PULSE_MS = 300;
const unsigned short DROP_SETTLE_MS = 500;

short initial_pickup_distance = 6000;
short Xcal = 350, Ycal = 475, Zcal = 935;
short speed = 500, zspeed = 28, zespeed = 36;
short pickup_threshold = 40, release_threshold = 40;
short HCC = 10, YCourseCorrection = 1, XCourseCorrection = 0;
// Pickup travel home is 3000 Z steps below the Zmin switch.
const long PICKUP_Z_FROM_LIMIT_STEPS = 3000L;
const unsigned long LOADING_Z_SEEK_TIMEOUT_MS = 60000UL;
const unsigned long LOADING_XY_SEEK_TIMEOUT_MS = 15000UL;
const byte ENDSTOP_TRIGGERED = LOW;
const unsigned short TRAY_X_MIN_PULSE_DELAY_US = 700;
const uint16_t XY_RAMP_CRUISE_MIN_US = 600;
const uint16_t Z_RAMP_CRUISE_MIN_US = 65;
const uint16_t Z_UP_RAMP_CRUISE_MIN_US = 60;
const uint32_t XY_RAMP_STEPS = 288;
const uint32_t Z_RAMP_STEPS = 8800;
const uint32_t Z_DOWN_SLOW_TAIL_STEPS = 2000;
const short REJECT_TRAY = 33;
const short REJECT_X_INSET_STEPS = 24;
const short REJECT_Y_INSET_STEPS = 24;

void setup() {
  byte pins[] = { Xstep, Ystep, Zstep, E0step, E1step, Xdir, Ydir, Zdir, E0dir, E1dir, Xenable, Yenable, Zenable, E0enable, E1enable, Vacuum1, Vacuum2, Lights};
  for (byte pin : pins) { pinMode(pin, OUTPUT); }
  // Endstops are active LOW (pressed = 0). Floating INPUT pins can
  // falsely read 0 and make LOAD CARDS claim it reached the switches
  // without moving. Pull-ups make an open switch reliably read HIGH.
  byte endstopPins[] = {Xmin, Xmax, Ymin, Ymax, Zmin, Zmax};
  for (byte pin : endstopPins) { pinMode(pin, INPUT_PULLUP); }

  digitalWrite(Xenable, LOW);
  digitalWrite(Yenable, LOW);
  digitalWrite(Zenable, LOW);
  digitalWrite(E0enable, LOW);
  digitalWrite(E1enable, LOW);
  digitalWrite(Vacuum1, LOW);
  digitalWrite(Vacuum2, LOW);
  TCCR4B = (TCCR4B & 0b11111000) | 0x01; // Timer4 /1: ~31 kHz PWM on D8
  analogWrite(Lights, DEFAULT_LIGHT_BRIGHTNESS);

  Serial.begin(9600);
  Wire.begin();
  Wire.setWireTimeout(25000UL, true); // Do not wait forever for an I2C transaction.
  lcd.init();
  lcd.backlight();
  Wire.setWireTimeout(25000UL, true);
  digitalWrite(13, HIGH);
  while (!Serial) { delay(10); }
  Serial.println("Adafruit VL6180x test!");
  while (!vl.begin()) {
    REPORT_ERROR(EC_TOF_NOT_FOUND, "No ToF sensor");
    PrintLCD("E501 No ToF", "Check I2C wiring");
    delay(1000);
  }
  Serial.println("Sensor found!");
  PrintLCD("ToF sensor", "found");
  delay(100);
  Serial.println("<Arduino is ready>");
}

void loop() {
  if (AssignedTrayValue[34] != "OverflowTray") AssignedTrayValue[34] = "OverflowTray";
  if (AssignedTrayValue[33] != "RejectCard") AssignedTrayValue[33] = "RejectCard";

  // No unsolicited range measurement or LCD reinitialization while idle.
  // Range measurements are made only when a command actually needs them.
  if (readCommand()) {
    if (pollStopByte(false)) return;
    PrintLCD("Received: ", Tempval1);
    if (pollStopByte(false)) return;
    DetermineAction();
    Serial.println(F("<Arduino is ready>"));
    Tempval1 = "";
  }
}

void applySerialStop() {
  const bool interrupted = loadingMotionActive || (!atHomePosition && !loadingParked);
  while (Serial.available()) Serial.read();
  commandLength = 0;
  discardCommand = false;
  if (interrupted) {
    atHomePosition = false;
    loadingParked = false;
    loadingReturnReady = false;
    loadingRecoveryRequired = true;
  }
  StopMachine();
  // Notify the PC before any display access.
  if (interrupted) Serial.println(F("<Error,E519,Cycle stopped>"));
  Serial.println(F("<OK,MachineStopped>"));
  PrintLCD("STOPPED", "Cycle aborted");
}

bool pollStopByte(bool discardOrdinaryData) {
  if (!discardOrdinaryData && Serial.peek() != STOP_BYTE) return false;
  while (Serial.available()) {
    if (Serial.read() == STOP_BYTE) {
      applySerialStop();
      return true;
    }
  }
  return false;
}

bool readCommand() {
  while (Serial.available()) {
    const byte incoming = Serial.read();
    if (incoming == STOP_BYTE) {
      applySerialStop();
      return false;
    } else if (incoming == '\n') {
      if (discardCommand) {
        REPORT_ERROR(EC_BUF_OVERFLOW, "Command too long");
      } else if (commandLength) {
        commandBuffer[commandLength] = '\0';
        Tempval1 = commandBuffer;
        Tempval1.trim();
        commandLength = 0;
        if (Tempval1.length()) return true;
      }
      commandLength = 0;
      discardCommand = false;
    } else if (incoming != '\r' && !discardCommand) {
      if (commandLength < COMMAND_CAPACITY - 1) commandBuffer[commandLength++] = incoming;
      else discardCommand = true;
    }
  }
  return false;
}

void stopVacuum1() {
  digitalWrite(Vacuum1, LOW);
}

boolean checkEmergencyStop() {
  return abortRequested || pollStopByte(true);
}

boolean delayWithStop(unsigned long waitMs) {
  unsigned long startedAt = millis();
  while (millis() - startedAt < waitMs) {

    if (abortRequested) return false;
    if (machineStarted && checkEmergencyStop()) return false;
    delay(10);
  }
  return true;
}

// Release the card over the selected tray at the fixed lower carry plane.
// No extra Z movement at the destination; release uses Vacuum2 blow-off.
boolean releaseCardAtTravelHeight() {
  if (abortRequested || !machineStarted) return false;
  if (zPositionSteps != CARRY_DEPTH_STEPS) {
    atHomePosition = false;
    loadingReturnReady = false;
    loadingRecoveryRequired = true;
    StopMachine();
    REPORT_ERROR(EC_Z_TRAVEL_HEIGHT, "Z not at carry plane");
    return false;
  }

  // Keep the gantry energized while releasing; disabling it can lose position.
  stopVacuum1();
  digitalWrite(Vacuum2, LOW);
  if (!delayWithStop(100)) return false;

  // Pump2 exhaust provides a brief blow-off pulse through the existing line.
  digitalWrite(Vacuum2, HIGH);
  boolean blowoffComplete = delayWithStop(VACUUM_BLOWOFF_PULSE_MS);
  digitalWrite(Vacuum2, LOW);
  if (!blowoffComplete) return false;

  return delayWithStop(DROP_SETTLE_MS);
}

boolean pick(long steps, long liftSteps) {
  PickupRetry = 0;
  while (PickupRetry < MAX_PICKUP_ATTEMPTS) {
    Move1(0, steps, zspeed, false);
    if (abortRequested) return false;

    // Pull vacuum for the seal interval. The check valve maintains grip while
    // Vacuum1 stays off during lift, carry, and release.
    digitalWrite(Vacuum1, HIGH);
    if (!delayWithStop(PICKUP_VACUUM_PULSE_MS)) {
      stopVacuum1();
      return false;
    }
    stopVacuum1();

    Move1(1, liftSteps, zespeed, false);
    if (abortRequested) {
      stopVacuum1();
      return false;
    }
    if (zPositionSteps != CARRY_DEPTH_STEPS) {
      atHomePosition = false;
      loadingRecoveryRequired = true;
      StopMachine();
      REPORT_ERROR(EC_Z_TRAVEL_HEIGHT, "Pickup lift position invalid");
      return false;
    }

    if (!ReadRange(3)) return false;
    pickupCheckMmLast = ((long)range[2] + (long)range[3]) / 2L;
    Serial.println("<Info,Tray,pickupAttempt=" + String(PickupRetry + 1) +
                   ",pickupCheckMm=" + String(pickupCheckMmLast) +
                   ",pickupThreshold=" + String(pickup_threshold) +
                   ",pickupSteps=" + String(pickupStepsLast) + ">");
    if (pickupCheckMmLast <= pickup_threshold &&
        range[2] > 0 && range[3] > 0 &&
        range[2] <= CARRY_PICKUP_VERIFY_MM && range[3] <= CARRY_PICKUP_VERIFY_MM) {
      return true;
    }

    stopVacuum1();
    // Return the EMPTY head to the original sensing plane before retrying.
    Move1(1, CARRY_DEPTH_STEPS - (long)initial_pickup_distance, zespeed, false);
    if (abortRequested) return false;
    if (zPositionSteps != initial_pickup_distance) {
      atHomePosition = false;
      loadingRecoveryRequired = true;
      StopMachine();
      REPORT_ERROR(EC_Z_TRAVEL_HEIGHT, "Retry Z position invalid");
      return false;
    }
    PickupRetry++;
    if (PickupRetry < MAX_PICKUP_ATTEMPTS) {
      if (!delayWithStop(150)) return false;
    }
  }

  stopVacuum1();
  digitalWrite(Vacuum2, LOW);
  machineStarted = false;
  REPORT_ERROR(EC_PICKUP_RETRY, "3 retries failed");
  PrintLCD("E505 Pickup", "Cycle stopped");
  return false;
}

boolean moveFromEndstopsToPickupXY() {
  // Precision/recovery move: return one axis at a time so the faster travel
  // timing does not load both XY pairs simultaneously while establishing the
  // calibrated pickup origin.
  Move4(1, 0, Xcal * 3 + 55, 0);
  if (abortRequested) return false;
  Move4(1, 0, 0, Ycal * 2 + 38);
  return !abortRequested;
}

void homingFailure(const char* reason, const char* code) {
  loadingMotionActive = false;
  loadingParked = false;
  loadingReturnReady = false;
  loadingRecoveryRequired = true;
  atHomePosition = false;
  stopVacuum1();
  digitalWrite(Vacuum2, LOW);
  REPORT_ERROR(code, reason);
  PrintLCD("HOME FAILED", reason);
}

void Homemachine() {
  abortRequested = false;  // A deliberate HomeButton can follow StopMachine.
  loadingMotionActive = true;
  loadingReturnReady = false;
  atHomePosition = false;
  PrintLCD("Calibrating", " ");
  ReadEndstops();

  if (Z_ENDSTOP_MIN == 1) {
    unsigned long t0 = millis();
    while (Z_ENDSTOP_MIN == 1) {
      Move1(1, 3, zespeed, true);
      Z_ENDSTOP_MIN = digitalRead(Zmin);
      if (abortRequested) { homingFailure("Z interrupted", EC_LOADING_SEEK_FAIL); return; }
      if (millis() - t0 > 60000UL) {
        homingFailure("Z endstop", EC_HOME_Z_FAIL); return;
      }
    }
    delay(200);
  }

  if (Y_ENDSTOP_MIN == 1) {
    Move4(1, 0, 0, 50);
    if (abortRequested) { homingFailure("Y interrupted", EC_LOADING_SEEK_FAIL); return; }
    unsigned long t1 = millis();
    while (Y_ENDSTOP_MIN == 1) {
      Move4(0, 1, 0, 5);
      Y_ENDSTOP_MIN = digitalRead(Ymin);
      if (abortRequested) { homingFailure("Y interrupted", EC_LOADING_SEEK_FAIL); return; }
      if (millis() - t1 > 10000UL) {
        homingFailure("Y endstop", EC_HOME_Y_FAIL); return;
      }
    }
    delay(200);
  }

  if (X_ENDSTOP_MAX == 1) {
    Move4(1, 0, 50, 0);
    if (abortRequested) { homingFailure("X interrupted", EC_LOADING_SEEK_FAIL); return; }
    unsigned long t2 = millis();
    while (X_ENDSTOP_MAX == 1) {
      Move4(0, 1, 3, 0);
      X_ENDSTOP_MAX = digitalRead(Xmax);
      if (abortRequested) { homingFailure("X interrupted", EC_LOADING_SEEK_FAIL); return; }
      if (millis() - t2 > 10000UL) {
        homingFailure("X endstop", EC_HOME_X_FAIL); return;
      }
    }
    delay(200);
  }

  // Establish the physical Z reference, keep full clearance for XY homing,
  // then descend to the normal camera/travel plane only over the pickup.
  zPositionSteps = -PICKUP_Z_FROM_LIMIT_STEPS;
  if (!moveFromEndstopsToPickupXY()) {
    homingFailure("XY interrupted", EC_LOADING_SEEK_FAIL); return;
  }
  delay(200);
  Move1(0, PICKUP_Z_FROM_LIMIT_STEPS, zspeed, false);
  if (abortRequested || zPositionSteps != 0) {
    homingFailure("Z return fail", EC_LOADING_SEEK_FAIL); return;
  }
  delay(200);
  loadingMotionActive = false;
  abortRequested = false;
  atHomePosition = true;
  loadingRecoveryRequired = false;
  loadingParked = false;
  Serial.println("<OK,MachineHomed>");
}

// Dedicated load-park routine: never call Tray, pick, or any vacuum-on action.
void loadingSeekFailure(const char* reason) {
  loadingMotionActive = false;
  loadingParked = false;
  loadingReturnReady = false;
  loadingRecoveryRequired = true;
  atHomePosition = false;
  stopVacuum1();
  digitalWrite(Vacuum2, LOW);
  REPORT_ERROR(EC_LOADING_SEEK_FAIL, reason);
  PrintLCD("LOAD FAILED", reason);
}

void ParkForLoading() {
  if (machineStarted || loadingMotionActive) {
    REPORT_ERROR(EC_CMD_STARTED, "Stop first"); return;
  }
  if (loadingParked) { Serial.println("<OK,LoadingParked>"); return; }
  if (loadingRecoveryRequired || !atHomePosition || zPositionSteps != 0) {
    REPORT_ERROR(EC_LOADING_POSITION, "Empty hopper/Home"); return;
  }
  // At the normal pickup coordinate the head is offset AWAY from all three
  // switches. If any already reads pressed, report a wiring/position fault
  // instead of falsely claiming a park completed with no motor movement.
  ReadEndstops();
  if (Z_ENDSTOP_MIN == ENDSTOP_TRIGGERED ||
      X_ENDSTOP_MAX == ENDSTOP_TRIGGERED ||
      Y_ENDSTOP_MIN == ENDSTOP_TRIGGERED) {
    loadingSeekFailure("Switch active at home");
    return;
  }
  abortRequested = false;
  loadingMotionActive = true;
  stopVacuum1();
  digitalWrite(Vacuum2, LOW);
  MotorsOnOff(0);
  atHomePosition = false;
  loadingReturnReady = false;

  // Raise to the physical Zmin stop. Normal Z=0 travel height is below it.
  unsigned long zStart = millis();
  long zMoved = 0;
  while (digitalRead(Zmin) != ENDSTOP_TRIGGERED) {
    if (zMoved >= PICKUP_Z_FROM_LIMIT_STEPS + 750L) {
      loadingSeekFailure("Z limit not reached"); return;
    }
    Move1(1, 3, zespeed, true);  // Z UP ONLY
    zMoved += 3;
    if (abortRequested) { loadingSeekFailure("Z interrupted"); return; }
    if (millis() - zStart > LOADING_Z_SEEK_TIMEOUT_MS) {
      loadingSeekFailure("Z timeout"); return;
    }
  }
  zPositionSteps = -PICKUP_Z_FROM_LIMIT_STEPS;

  // Same seek directions used by Homemachine(), but no backoff, Z descent,
  // pickup, tray selection, vacuum action, or return move during parking.
  unsigned long yStart = millis();
  long yMoved = 0;
  while (digitalRead(Ymin) != ENDSTOP_TRIGGERED) {
    if (yMoved >= (long)Ycal * 2L + 38L + 750L) {
      loadingSeekFailure("Y limit not reached"); return;
    }
    Move4(0, 1, 0, 5);
    yMoved += 5;
    if (abortRequested) { loadingSeekFailure("Y interrupted"); return; }
    if (millis() - yStart > LOADING_XY_SEEK_TIMEOUT_MS) {
      loadingSeekFailure("Y timeout"); return;
    }
  }
  unsigned long xStart = millis();
  long xMoved = 0;
  while (digitalRead(Xmax) != ENDSTOP_TRIGGERED) {
    if (xMoved >= (long)Xcal * 3L + 55L + 750L) {
      loadingSeekFailure("X limit not reached"); return;
    }
    Move4(0, 1, 3, 0);
    xMoved += 3;
    if (abortRequested) { loadingSeekFailure("X interrupted"); return; }
    if (millis() - xStart > LOADING_XY_SEEK_TIMEOUT_MS) {
      loadingSeekFailure("X timeout"); return;
    }
  }

  ReadEndstops();
  if (Z_ENDSTOP_MIN != ENDSTOP_TRIGGERED ||
      X_ENDSTOP_MAX != ENDSTOP_TRIGGERED ||
      Y_ENDSTOP_MIN != ENDSTOP_TRIGGERED) {
    loadingSeekFailure("Limits not set"); return;
  }

  loadingMotionActive = false;
  loadingParked = true;
  Serial.println("<OK,LoadingParked>");
  PrintLCD("LOAD CARDS", "XY limits/Z up");
}

void ReturnFromLoading() {
  if (machineStarted || loadingMotionActive) {
    REPORT_ERROR(EC_CMD_STARTED, "Stop first"); return;
  }
  if (loadingRecoveryRequired || !loadingParked) {
    REPORT_ERROR(EC_LOADING_POSITION, "Not parked"); return;
  }
  ReadEndstops();
  if (Z_ENDSTOP_MIN != ENDSTOP_TRIGGERED ||
      X_ENDSTOP_MAX != ENDSTOP_TRIGGERED ||
      Y_ENDSTOP_MIN != ENDSTOP_TRIGGERED) {
    loadingSeekFailure("Park lost"); return;
  }

  abortRequested = false;
  loadingMotionActive = true;
  stopVacuum1();
  digitalWrite(Vacuum2, LOW);
  MotorsOnOff(0);

  // From physical Xmax/Ymin, use precisely the offset of Homemachine().
  // Move in XY at full Z clearance; lower to pickup travel height last.
  if (!moveFromEndstopsToPickupXY()) {
    loadingSeekFailure("XY interrupted"); return;
  }
  Move1(0, PICKUP_Z_FROM_LIMIT_STEPS, zspeed, false);
  if (abortRequested || zPositionSteps != 0) {
    loadingSeekFailure("Z return fail"); return;
  }
  loadingMotionActive = false;
  loadingParked = false;
  atHomePosition = true;
  loadingReturnReady = true;
  Serial.println("<OK,LoadingReady>");
  PrintLCD("READY TO SORT", "Press START");
}

void StopMachine() {
  abortRequested = true;
  machineStarted = false;
  stopVacuum1();
  digitalWrite(Vacuum2, LOW);
  // No I2C calls in this safety path: callers report the fault first.
}

void ReadEndstops() {
  X_ENDSTOP_MIN = digitalRead(Xmin);
  X_ENDSTOP_MAX = digitalRead(Xmax);
  Y_ENDSTOP_MIN = digitalRead(Ymin);
  Y_ENDSTOP_MAX = digitalRead(Ymax);
  Z_ENDSTOP_MIN = digitalRead(Zmin);
  Z_ENDSTOP_MAX = digitalRead(Zmax);
}

void MotorsOnOff(boolean OnOff) {
  digitalWrite(Xenable, OnOff);
  digitalWrite(E0enable, OnOff);
  digitalWrite(Yenable, OnOff);
  digitalWrite(E1enable, OnOff);
  digitalWrite(Zenable, OnOff);
}

boolean isReservedSortValue(const String &value) {
  return value == "StartMachine" ||
         value == "StopMachine" ||
         value == "HomeButton" ||
         value == "ParkForLoading" ||
         value == "ReturnFromLoading" ||
         value == "QueryFirmware" ||
         value == "QuerySensors" ||
         value == "QueryParams" ||
         value == "OverflowTray" ||
         value.startsWith("SetMotor,") ||
         value.startsWith("SetLight,") ||
         value.startsWith("SetParam,") ||
         value.startsWith("Calibrate");
}

void DetermineAction() {
  boolean sortCommand = false;
  if (Tempval1.startsWith("Sort,")) {
    Tempval1 = Tempval1.substring(5);
    Tempval1.trim();
    sortCommand = true;

    if (Tempval1.length() == 0) {
      REPORT_ERROR(EC_UNKNOWN_CMD, "Empty sort");
      return;
    }
  }

  if (sortCommand) {
    if (!machineStarted) {
      REPORT_ERROR(EC_CMD_NOT_STARTED, "Start machine");
      PrintLCD("E507 Stopped", "Start machine!");
      return;
    }

    abortRequested = false;

    for (int i = 0; i < sizeof(MatchingValues) / sizeof(MatchingValues[0]); ++i) {
      if (Tempval1 == MatchingValues[i]) {
        atHomePosition = false;
        ForLoop(loopStart[i], loopEnd[i]);
        if (!abortRequested) atHomePosition = true;
        return;
      }
    }

    // Generic sort values such as Blue, FDN, Creature, A, Common, etc.
    // are assigned to the next available physical tray. This is the original
    // sorter behavior and is required for all non-price sorting modes.
    //
    // Only explicit Sort,<value> commands may use this dynamic assignment,
    // and control-command names are rejected so a GUI framing bug can never
    // turn HOME/LOAD/STOP into a pickup cycle.
    if (isReservedSortValue(Tempval1)) {
      REPORT_ERROR(EC_UNKNOWN_CMD, "Reserved sort");
      return;
    }

    atHomePosition = false;
    ForLoop(1, 32);  // Keep tray 33 = reject and tray 34 = overflow reserved.
    if (!abortRequested) atHomePosition = true;
    return;
  }

  long manualSteps = 5;
  int commaIdx = Tempval1.indexOf(',');
  if (commaIdx > 0) {
    String commandName = Tempval1.substring(0, commaIdx);
    if (commandName == "CalibrateX1" || commandName == "CalibrateX2" ||
        commandName == "CalibrateY1" || commandName == "CalibrateY2" ||
        commandName == "CalibrateZ1" || commandName == "CalibrateZ2") {
      String stepStr = Tempval1.substring(commaIdx + 1);
      stepStr.trim();
      long parsed = stepStr.toInt();
      if (parsed > 0) manualSteps = parsed;
      Tempval1 = commandName;
    }
  }

  if (Tempval1 == "QueryFirmware") {
    Serial.println("<Firmware," + String(FIRMWARE_ID) + ">");
    return;
  }
  if (Tempval1 == "ParkForLoading") {
    ParkForLoading();
    return;
  } else if (Tempval1 == "ReturnFromLoading") {
    ReturnFromLoading();
    return;
  }

  if (Tempval1 == "StartMachine") {
    // START must NEVER reposition the head. The operator explicitly HOMEs
    // with an empty hopper or returns from park BEFORE inserting/sorting.
    if (loadingParked || loadingMotionActive || loadingRecoveryRequired) {
      REPORT_ERROR(EC_LOADING_POSITION, "Return/Home first");
      return;
    }
    if (!atHomePosition) {
      REPORT_ERROR(EC_NOT_AT_HOME, "Home first");
      PrintLCD("START BLOCKED", "HOME required");
      return;
    }
    if (zPositionSteps != 0) {
      REPORT_ERROR(EC_Z_TRAVEL_HEIGHT, "Z not at travel");
      PrintLCD("START BLOCKED", "Z not raised");
      return;
    }
    if (digitalRead(Zmin) == ENDSTOP_TRIGGERED) {
      stopAtUpperZLimit(false);
      return;
    }
    // Position already verified. Only arm sorting; do not issue motor steps.
    abortRequested = false;
    machineStarted = true;
    loadingReturnReady = false;
    Serial.println("<OK,MachineStarted>");
    PrintLCD("Machine STARTED", "Accepting cards");
    return;
  } else if (Tempval1 == "StopMachine") {
    applySerialStop();
    return;
  }

  for (int i = 0; i < sizeof(MatchingValues) / sizeof(MatchingValues[0]); ++i) {
    if (Tempval1 == MatchingValues[i]) {
      if (!machineStarted) {
        REPORT_ERROR(EC_CMD_NOT_STARTED, "Start machine");
        PrintLCD("E507 Stopped", "Start machine!");
        return;
      }
      match = 1;
      atHomePosition = false;
      ForLoop(loopStart[i], loopEnd[i]);
      if (!abortRequested) atHomePosition = true;
      break;
    }
  }

  if (Tempval1 == "CalibrateX1" || Tempval1 == "CalibrateX2" ||
      Tempval1 == "CalibrateY1" || Tempval1 == "CalibrateY2" ||
      Tempval1 == "CalibrateZ1" || Tempval1 == "CalibrateZ2" ||
      Tempval1 == "HomeButton") {
    if (loadingParked || loadingMotionActive) {
      REPORT_ERROR(EC_LOADING_POSITION, "Return first");
      return;
    }
    if (machineStarted) {
      REPORT_ERROR(EC_CMD_STARTED, "Stop machine");
      PrintLCD("E508 Started", "Stop machine!");
      return;
    }
  }

  if (Tempval1.startsWith("Calibrate")) {
    atHomePosition = false;  // Jogging invalidates calibrated XY/Z pickup origin.
    loadingReturnReady = false;
  }

  if (Tempval1 == "CalibrateX1") {Move4(0,1,(short)manualSteps,0);
  } else if (Tempval1 == "CalibrateX2") {Move4(1,1,(short)manualSteps,0);
  } else if (Tempval1 == "CalibrateY1") {Move4(0,0,0,(short)manualSteps);
  } else if (Tempval1 == "CalibrateY2") {Move4(0,1,0,(short)manualSteps);
  } else if (Tempval1 == "CalibrateZ1") {Move1CalibrationDown(manualSteps,zspeed);
  } else if (Tempval1 == "CalibrateZ2") {Move1(1,manualSteps,zespeed, false);
  } else if (Tempval1 == "HomeButton") {Homemachine();

  } else if (Tempval1 == "QuerySensors") {
    if (!ReadRange(1)) return;
    ReadEndstops();
    String response = "<Sensors,range=";
    response += String((range[0] + range[1]) / 2);
    response += ",xmin=" + String(X_ENDSTOP_MIN);
    response += ",xmax=" + String(X_ENDSTOP_MAX);
    response += ",ymin=" + String(Y_ENDSTOP_MIN);
    response += ",ymax=" + String(Y_ENDSTOP_MAX);
    response += ",zmin=" + String(Z_ENDSTOP_MIN);
    response += ",zmax=" + String(Z_ENDSTOP_MAX);
    response += ",zsteps=" + String(zPositionSteps);
    response += ",home=" + String(atHomePosition ? 1 : 0);
    response += ",parked=" + String(loadingParked ? 1 : 0);
    response += ",loadready=" + String(loadingReturnReady ? 1 : 0);
    response += ",parkmode=endstops3";
    response += ",recover=" + String(loadingRecoveryRequired ? 1 : 0);
    response += ",started=" + String(machineStarted ? 1 : 0);
    response += ">";
    Serial.println(response);

  } else if (Tempval1.startsWith("SetLight,")) {
    if (machineStarted || loadingMotionActive) {
      REPORT_ERROR(EC_CMD_STARTED, "Stop first");
      return;
    }
    String lightText = Tempval1.substring(9);
    lightText.trim();
    bool validLight = lightText.length() > 0;
    for (unsigned int i = 0; i < lightText.length(); ++i) {
      if (lightText[i] < '0' || lightText[i] > '9') validLight = false;
    }
    long brightness = validLight ? lightText.toInt() : -1;
    if (!validLight || brightness > 255) {
      REPORT_ERROR(EC_UNKNOWN_CMD, "Light 0-255");
      return;
    }
    analogWrite(Lights, (byte)brightness);
    Serial.println("<OK,Light=" + String(brightness) + ">");

  } else if (Tempval1.startsWith("SetMotor,")) {
    if (loadingParked || loadingMotionActive) {
      REPORT_ERROR(EC_LOADING_POSITION, "Return first");
      return;
    }
    if (machineStarted) {
      REPORT_ERROR(EC_CMD_STARTED, "Stop first");
      return;
    }

    int comma1 = Tempval1.indexOf(',');
    int comma2 = Tempval1.indexOf(',', comma1 + 1);
    String motor = Tempval1.substring(comma1 + 1, comma2);
    int state = Tempval1.substring(comma2 + 1).toInt();

    if (motor == "Xenable" || motor == "Yenable" || motor == "Zenable" ||
        motor == "E0enable" || motor == "E1enable") {
      atHomePosition = false;   // Motor release can lose physical position.
      loadingReturnReady = false;
    }

    if (motor == "Xenable") digitalWrite(Xenable, state);
    else if (motor == "Yenable") digitalWrite(Yenable, state);
    else if (motor == "Zenable") digitalWrite(Zenable, state);
    else if (motor == "E0enable") digitalWrite(E0enable, state);
    else if (motor == "E1enable") digitalWrite(E1enable, state);
    else if (motor == "Vacuum1") digitalWrite(Vacuum1, state);
    else if (motor == "Vacuum2") digitalWrite(Vacuum2, state);
    else if (motor == "Lights") digitalWrite(Lights, state);

    Serial.println("<OK,Motor=" + motor + ",State=" + String(state) + ">");

  } else if (Tempval1.startsWith("SetParam,")) {
    if (machineStarted) {
      REPORT_ERROR(EC_CMD_STARTED, "Stop first");
      return;
    }
    if (!atHomePosition) {
      REPORT_ERROR(EC_NOT_AT_HOME, "Home first");
      return;
    }

    int comma1 = Tempval1.indexOf(',');
    int comma2 = Tempval1.indexOf(',', comma1 + 1);
    String param = Tempval1.substring(comma1 + 1, comma2);
    int value = Tempval1.substring(comma2 + 1).toInt();

    if (param == "speed") speed = value;
    else if (param == "zspeed") zspeed = value;
    else if (param == "zespeed") zespeed = value;
    else if (param == "xcal") Xcal = value;
    else if (param == "ycal") Ycal = value;
    else if (param == "zcal") Zcal = value;
    else if (param == "pickup_thresh") pickup_threshold = value;
    else if (param == "release_thresh") release_threshold = value;
    else if (param == "hcc") HCC = value;
    else if (param == "ycc") YCourseCorrection = value;
    else if (param == "xcc") XCourseCorrection = value;

    Serial.println("<OK,Param=" + param + ",Value=" + String(value) + ">");

  } else if (Tempval1 == "QueryParams") {
    String response = "<Params";
    response += ",speed=" + String(speed);
    response += ",zspeed=" + String(zspeed);
    response += ",zespeed=" + String(zespeed);
    response += ",xcal=" + String(Xcal);
    response += ",ycal=" + String(Ycal);
    response += ",zcal=" + String(Zcal);
    response += ",pickup_thresh=" + String(pickup_threshold);
    response += ",release_thresh=" + String(release_threshold);
    response += ",hcc=" + String(HCC);
    response += ",ycc=" + String(YCourseCorrection);
    response += ",xcc=" + String(XCourseCorrection);
    response += ">";
    Serial.println(response);

  } else if (match == 1) {
    match = 0;
  } else {
    REPORT_ERROR(EC_UNKNOWN_CMD, Tempval1.substring(0,10));
  }
}

void ForLoop(byte first, byte last) {
  for (byte i = first; i <= last; i++) {
    if (abortRequested || !machineStarted) break;

    if (AssignedTrayValue[i] == "") {
      AssignedTrayValue[i] = Tempval1;
      PrintLCD("Tray assigned ", Tempval1);
      delay(10);
    }

    if (AssignedTrayValue[i] == Tempval1 && CountArray[i] <= 375) {
      Tray(i);
      if (!abortRequested && machineStarted) {
        Serial.println((String) "Went to tray" + i);
      }
      break;
    } else if (i == 34 && CountArray[34] < 375) {
      Tray(34);
      break;
    } else if (i == 34 && CountArray[34] >= 375) {
      REPORT_ERROR(EC_OVERFLOW_FULL, "Tray 34 full");
      StopMachine();
      Tempval1 = "";
      break;
    }
  }
}

void Tray(short var) {
  atHomePosition = false;
  Move1(0, initial_pickup_distance, zspeed, false);
  if (abortRequested) return;
  if (!ReadRange(1)) return;

  long pickupRangeMm = ((long)range[0] + (long)range[1]) / 2L;
  long remainingMm = pickupRangeMm - (long)PICKUP_CONTACT_MM;
  if (remainingMm < 0) remainingMm = 0;
  long pickupSteps = remainingMm * (long)Zcal;
  pickupSteps += PICKUP_COMPRESSION_STEPS;
  pickupRangeMmLast = pickupRangeMm;
  pickupStepsLast = pickupSteps;
  Serial.println("<Info,Tray,pickupRangeMm=" + String(pickupRangeMmLast) +
                 ",remainingMm=" + String(remainingMm) +
                 ",pickupSteps=" + String(pickupStepsLast) +
                 ",zcal=" + String(Zcal) +
                 ",compressionSteps=" + String(PICKUP_COMPRESSION_STEPS) + ">");

  long remainingSafeSteps = Z_SOFT_MAX_STEPS - zPositionSteps;
  if (remainingSafeSteps < 0) remainingSafeSteps = 0;
  if (pickupSteps > remainingSafeSteps) pickupSteps = remainingSafeSteps;

  // Preserve the original contact depth, but lift only to the lower plane.
  // Reject a tall stack or ambiguous sensor reading instead of moving XY
  // where the unpicked stack can be confused with a carried card.
  const long carryOffset = CARRY_DEPTH_STEPS - (long)initial_pickup_distance;
  if (Zcal <= 0 || carryOffset < 0 ||
      range[0] == 0 || range[1] == 0 || range[0] == 255 || range[1] == 255 ||
      abs((int)range[0] - (int)range[1]) > 6 ||
      (long)min(range[0], range[1]) * (long)Zcal - carryOffset <
          MIN_EMPTY_CARRY_RANGE_MM * (long)Zcal ||
      pickupSteps <= carryOffset ||
      pickupSteps < remainingMm * (long)Zcal + PICKUP_COMPRESSION_STEPS) {
    atHomePosition = false;
    loadingReturnReady = false;
    loadingRecoveryRequired = true;
    StopMachine();
    REPORT_ERROR(EC_Z_TRAVEL_HEIGHT, "Carry clearance unverified");
    return;
  }
  const long liftSteps = pickupSteps - carryOffset;
  Serial.println("<Info,Tray,carryDepthSteps=" + String(CARRY_DEPTH_STEPS) +
                 ",liftSteps=" + String(liftSteps) + ">");
  if (!pick(pickupSteps, liftSteps)) {
    // A normal pickup failure leaves Z at the initial 6000-step pickup height.
    // Return to home height. An emergency stop, however, stops immediately.
    if (!abortRequested) {
      Move1(1, initial_pickup_distance, zespeed, false);
      if (abortRequested) return;
      if (zPositionSteps != 0) {
        atHomePosition = false;
        loadingReturnReady = false;
        loadingRecoveryRequired = true;
        StopMachine();
        REPORT_ERROR(EC_Z_TRAVEL_HEIGHT, "Z recovery position invalid");
        return;
      }
      atHomePosition = true;
    }
    return;
  }

  // Successful pickup has already raised to the verified fixed carry plane.
  if (abortRequested) return;
  if (zPositionSteps != CARRY_DEPTH_STEPS) {
    atHomePosition = false;
    loadingReturnReady = false;
    loadingRecoveryRequired = true;
    StopMachine();
    REPORT_ERROR(EC_Z_TRAVEL_HEIGHT, "Z before XY");
    return;
  }

  upcount++;
  CountArray[var]++;

  short x = 0, y = 0;
  boolean xFound = false, yFound = false;

  for (byte row = 0; row < 6 && !xFound; row++) {
    for (byte col = 0; col < 5; col++) {
      if (X[row][col] == var) {
        x = xOffsets[row];
        xFound = true;
        break;
      }
    }
  }

  for (byte row = 0; row < 4 && !yFound; row++) {
    for (byte col = 0; col < 7; col++) {
      if (Y[row][col] == var) {
        y = yOffsets[row];
        yFound = true;
        break;
      }
    }
  }

  // Course correction is a destination trim. Include it in the outbound
  // target so the exact inverse return restores the pickup origin every cycle.
  long targetX = (long)Xcal * x + XCourseCorrection;
  long targetY = (long)Ycal * y + YCourseCorrection;
  if (var == REJECT_TRAY) {
    // Trim the back-right drop only. The same adjusted distance is used
    // for both legs so the pickup position does not accumulate any offset.
    targetX -= REJECT_X_INSET_STEPS;
    targetY -= REJECT_Y_INSET_STEPS;
  }
  if (var < 1 || var > 34 || targetX < -32767L || targetX > 32767L ||
      targetY < -32767L || targetY > 32767L) {
    atHomePosition = false;
    loadingReturnReady = false;
    loadingRecoveryRequired = true;
    StopMachine();
    REPORT_ERROR(EC_TRAY_X_LIMIT, "Invalid tray target");
    return;
  }
  short absX = (short)labs(targetX);
  short absY = (short)labs(targetY);
  Serial.println("<Info,Tray,target=" + String(var) +
                 ",xsteps=" + String(targetX) + ",ysteps=" + String(targetY) + ">");
  int moveToDirectionX = (targetX >= 0) ? 1 : 0;
  int moveToDirectionY = (targetY >= 0) ? 0 : 1;

  // Coordinated DDA moves both axes proportionally at the fixed carry plane.
  if (!MoveTrayXY(moveToDirectionX, moveToDirectionY, absX, absY, false)) return;

  // Release at the fixed lower carry plane; no downward drop stroke.
  if (!releaseCardAtTravelHeight()) return;
  if (abortRequested) return;

  int moveBackDirectionX = (targetX >= 0) ? 0 : 1;
  int moveBackDirectionY = (targetY >= 0) ? 1 : 0;
  // Reverse the outbound directions and DDA phase, not the calibrated offsets.
  if (!MoveTrayXY(moveBackDirectionX, moveBackDirectionY, absX, absY, true)) return;

  // The empty head returns horizontally at the same carry plane.
  // Restore the fixed camera plane only after reaching pickup XY.
  if (abortRequested) return;
  if (zPositionSteps != CARRY_DEPTH_STEPS) {
    atHomePosition = false;
    loadingRecoveryRequired = true;
    StopMachine();
    REPORT_ERROR(EC_Z_TRAVEL_HEIGHT, "Return carry Z invalid");
    return;
  }
  // Use the tracked coordinate, not an additional fixed homing stroke.
  const long returnSteps = zPositionSteps;
  Serial.println("<Info,Tray,returnFromZ=" + String(zPositionSteps) +
                 ",returnSteps=" + String(returnSteps) + ">");
  Move1(1, returnSteps, zespeed, false);
  if (abortRequested) return;
  Serial.println("<Info,Tray,returnToZ=" + String(zPositionSteps) + ">");
  if (zPositionSteps != 0) {
    atHomePosition = false;
    loadingRecoveryRequired = true;
    StopMachine();
    REPORT_ERROR(EC_Z_TRAVEL_HEIGHT, "Camera plane return invalid");
    return;
  }
  atHomePosition = true;
}

void Move4(boolean dir1, boolean dir3, short steps1, short steps2) {
  stepXY(dir1, dir3, steps1, steps2, false);
}

// Only automatic tray travel uses coordinated XY. Homing/manual movement
// retains Move4's existing timing and intentional endstop-seek behavior.
boolean stopAtTrayYLimit(byte switchPin) {
  if (digitalRead(switchPin) != ENDSTOP_TRIGGERED) return false;
  atHomePosition = false;
  loadingReturnReady = false;
  loadingRecoveryRequired = true;
  StopMachine();
  REPORT_ERROR(EC_TRAY_X_LIMIT, switchPin == Ymin ? "Tray Ymin" : "Tray Ymax");
  return true;
}

boolean MoveTrayXY(boolean dirX, boolean dirY, short stepsX, short stepsY, bool reverse) {
  if (abortRequested) return false;
  if (!machineStarted || zPositionSteps != CARRY_DEPTH_STEPS ||
      stepsX < 0 || stepsY < 0 || speed <= 0 || speed > 8000) {
    atHomePosition = false;
    loadingReturnReady = false;
    loadingRecoveryRequired = true;
    StopMachine();
    REPORT_ERROR(EC_Z_TRAVEL_HEIGHT, "Invalid XY travel");
    return false;
  }
  CoordinatedXY dda((uint32_t)stepsX, (uint32_t)stepsY, reverse);
  if (!dda.ticks) return true;
  // Homing establishes Xmax at dirX=0 and Ymin at dirY=1.
  const byte xLimit = dirX ? Xmin : Xmax;
  const byte yLimit = dirY ? Ymin : Ymax;
  const uint16_t cruise = speed > XY_RAMP_CRUISE_MIN_US ? speed : XY_RAMP_CRUISE_MIN_US;
  MotionRamp ramp;
  // Retain the proven initial/final pulse timing; extend the ramp for the
  // higher cruise speed so acceleration does not exceed the previous profile.
  const uint16_t start = cruise * 2U > 1400U ? cruise * 2U : 1400U;
  ramp.configure(start, cruise, XY_RAMP_STEPS);
  digitalWrite(Xdir, dirX);
  digitalWrite(E0dir, !dirX);
  digitalWrite(Ydir, dirY);
  digitalWrite(E1dir, dirY);
  delayMicroseconds(10);
  Serial.print(F("<Info,Tray,xyTicks="));
  Serial.print(dda.ticks);
  Serial.print(F(",xyReverse="));
  Serial.print(reverse ? 1 : 0);
  Serial.println(F(">"));
  for (uint32_t i = 0; i < dda.ticks; ++i) {
    if (abortRequested || ((i % 25U == 0) && checkEmergencyStop())) return false;
    if ((stepsX && stopAtTrayXLimit(xLimit)) ||
        (stepsY && stopAtTrayYLimit(yLimit))) return false;
    uint8_t mask = dda.next();
    uint16_t halfUs = ramp.delayAt(i, dda.ticks);
    if (mask & 1U) { digitalWrite(Xstep, HIGH); digitalWrite(E0step, HIGH); }
    if (mask & 2U) { digitalWrite(Ystep, HIGH); digitalWrite(E1step, HIGH); }
    delayMicroseconds(halfUs);
    digitalWrite(Xstep, LOW); digitalWrite(E0step, LOW);
    digitalWrite(Ystep, LOW); digitalWrite(E1step, LOW);
    delayMicroseconds(halfUs);
    // Check both moving axes after the final pulse as well.
    if ((stepsX && stopAtTrayXLimit(xLimit)) ||
        (stepsY && stopAtTrayYLimit(yLimit))) return false;
  }
  return !abortRequested;
}

boolean stopAtTrayXLimit(byte switchPin) {
  if (digitalRead(switchPin) != ENDSTOP_TRIGGERED) return false;

  atHomePosition = false;
  loadingReturnReady = false;
  loadingRecoveryRequired = true;
  StopMachine();
  REPORT_ERROR(EC_TRAY_X_LIMIT, switchPin == Xmax ? "Tray Xmax" : "Tray Xmin");
  return true;
}

void stepXY(boolean dir1, boolean dir3, short steps1, short steps2, boolean guardTrayX) {
  const byte xLimit = dir1 == 0 ? Xmax : Xmin;
  unsigned short pulseDelay = speed;
  if (guardTrayX && speed < TRAY_X_MIN_PULSE_DELAY_US) {
    pulseDelay = TRAY_X_MIN_PULSE_DELAY_US;
  }

  boolean dir2;
  if (dir1 == 0) {dir2 = 1;} else {dir2 = 0;}
  digitalWrite(Xdir, dir1);
  digitalWrite(E0dir, dir2);
  digitalWrite(Ydir, dir3);
  digitalWrite(E1dir, dir3);

  for (short i = 0; (i < steps1 || i < steps2); i++) {
    if (abortRequested) break;
    // Vacuum1 is intentionally off during gantry travel.
    if ((i % 25 == 0) && checkEmergencyStop()) break;
    if (guardTrayX && stopAtTrayXLimit(xLimit)) break;

    if (i < steps1) {
      digitalWrite(Xstep, HIGH);
      digitalWrite(E0step, HIGH);
    }
    if (i < steps2) {
      digitalWrite(Ystep, HIGH);
      digitalWrite(E1step, HIGH);
    }
    delayMicroseconds(pulseDelay);
    digitalWrite(Xstep, LOW);
    digitalWrite(E0step, LOW);
    digitalWrite(Ystep, LOW);
    digitalWrite(E1step, LOW);
    delayMicroseconds(pulseDelay);
  }
  if (guardTrayX && !abortRequested && steps1 > 0) stopAtTrayXLimit(xLimit);
}

void Move1CalibrationDown(long steps, short speed1) {
  if (abortRequested) return;

  long availableSteps = Z_MANUAL_CAL_MAX_STEPS - zPositionSteps;
  if (availableSteps <= 0) {
    Serial.println("Z manual calibration limit reached");
    return;
  }
  if (steps > availableSteps) steps = availableSteps;

  // Dedicated low-speed calibration jog; automatic timing is unchanged.
  if (speed1 < 100) speed1 = 100;
  digitalWrite(Zdir, 0);
  delayMicroseconds(10);
  for (long i = 0; i < steps; i++) {
    if (checkEmergencyStop()) break;

    digitalWrite(Zstep, HIGH);
    delayMicroseconds(speed1);
    digitalWrite(Zstep, LOW);
    delayMicroseconds(speed1);
    zPositionSteps++;
  }
}

// Check the physical upper switch independently of the software step counter.
boolean stopAtUpperZLimit(boolean seekingUpper) {
  if (digitalRead(Zmin) != ENDSTOP_TRIGGERED) return false;
  digitalWrite(Zstep, LOW);
  if (!seekingUpper) {
    atHomePosition = false;
    loadingReturnReady = false;
    loadingParked = false;
    loadingRecoveryRequired = true;
    StopMachine();
    Serial.print(F("<Info,Tray,upperLimitAtZ="));
    Serial.print(zPositionSteps);
    Serial.println(F(">"));
    REPORT_ERROR(EC_Z_TRAVEL_HEIGHT, "Unexpected Z upper limit");
  }
  return true;
}

void Move1(boolean dir, long steps, short speed1, boolean seekingUpper) {
  if (abortRequested) return;

  // Ramp automatic Z only. Homing and manual calibration remain unchanged.
  const bool ramped = machineStarted && !seekingUpper;
  if (!ramped && !seekingUpper && speed1 < 100) speed1 = 100;
  if (ramped && (speed1 <= 0 || speed1 > 8000)) {
    atHomePosition = false;
    loadingReturnReady = false;
    loadingRecoveryRequired = true;
    StopMachine();
    REPORT_ERROR(EC_Z_TRAVEL_HEIGHT, "Invalid Z timing");
    return;
  }
  if (machineStarted && !seekingUpper && dir == 1 &&
      (zPositionSteps < 0 || steps > zPositionSteps)) {
    atHomePosition = false;
    loadingReturnReady = false;
    loadingRecoveryRequired = true;
    StopMachine();
    REPORT_ERROR(EC_Z_TRAVEL_HEIGHT, "Z target above camera plane");
    return;
  }

  if (dir == 0) {
    long availableSteps = Z_SOFT_MAX_STEPS - zPositionSteps;
    if (availableSteps <= 0) {
      Serial.println("Z soft limit reached");
      return;
    }
    if (steps > availableSteps) steps = availableSteps;
  }

  MotionRamp ramp;
  if (ramped) {
    // Automatic lifts run faster; the downward contact profile is unchanged.
    const uint16_t cruiseMin = dir == 1 ? Z_UP_RAMP_CRUISE_MIN_US : Z_RAMP_CRUISE_MIN_US;
    const uint16_t cruise = speed1 > cruiseMin ? speed1 : cruiseMin;
    const uint16_t start = cruise * 2U > 150U ? cruise * 2U : 150U;
    ramp.configure(start, cruise, Z_RAMP_STEPS);
  }
  // Only the actual measured pickup descent starts at the sensing plane.
  // The initial approach to that plane uses its normal triangular ramp,
  // without a separate contact-speed tail.
  const bool pickupDescent = ramped && dir == 0 && zPositionSteps == initial_pickup_distance;
  const uint32_t slowTail = pickupDescent ? Z_DOWN_SLOW_TAIL_STEPS : 0;
  const bool traceReturn = machineStarted && !seekingUpper && dir == 1 &&
      zPositionSteps == CARRY_DEPTH_STEPS && steps == CARRY_DEPTH_STEPS;
  long nextTrace = 5000L;
  digitalWrite(Zdir, dir);
  delayMicroseconds(10);
  for (long i = 0; i < steps; i++) {
    if (traceReturn && i == nextTrace) {
      Serial.print(F("<Info,Tray,returnProgressZ="));
      Serial.print(zPositionSteps);
      Serial.println(F(">"));
      nextTrace += 5000L;
    }
    if (abortRequested) break;
    // Vacuum outputs stay off during manual calibration.
    if ((i % 200L == 0) && checkEmergencyStop()) break;
    // Stop before issuing any further upward step, even during a home seek.
    if (dir == 1 && stopAtUpperZLimit(seekingUpper)) return;

    const uint16_t halfUs = ramped ? ramp.delayAt(i, steps, slowTail) : speed1;
    digitalWrite(Zstep, HIGH);
    delayMicroseconds(halfUs);
    digitalWrite(Zstep, LOW);
    delayMicroseconds(halfUs);

    if (dir == 0) {
      zPositionSteps++;
    } else {
      zPositionSteps--;
      // Also catch the switch on the final pulse of the requested move.
      if (stopAtUpperZLimit(seekingUpper)) return;
    }
  }

}

void PrintLCD(String var1, String var2) {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(var1);
  lcd.setCursor(0, 1);
  lcd.print(var2);
}

// VL6180X single-shot sequence, equivalent to the installed driver's
// readRange(), but with checked I2C transactions and bounded status polling.
const char* tofFault = "none";
uint16_t tofFaultReg = 0;
int tofWireCode = 0;

bool tofFail(const char* reason, uint16_t reg, int code) {
  tofFault = reason;
  tofFaultReg = reg;
  tofWireCode = code;
  return false;
}

bool tofRead8(uint16_t reg, uint8_t &value) {
  Wire.clearWireTimeoutFlag();
  Wire.beginTransmission((uint8_t)0x29);
  Wire.write((uint8_t)(reg >> 8));
  Wire.write((uint8_t)reg);
  // Match the original Adafruit read8(): STOP after register address,
  // followed by a separate one-byte read. Do not use repeated START here.
  uint8_t rc = Wire.endTransmission(true);
  if (Wire.getWireTimeoutFlag()) return tofFail("I2C address timeout", reg, rc);
  if (rc != 0) return tofFail("I2C address error", reg, rc);
  uint8_t count = Wire.requestFrom((uint8_t)0x29, (uint8_t)1);
  if (Wire.getWireTimeoutFlag()) return tofFail("I2C read timeout", reg, count);
  if (count != 1) return tofFail("I2C short read", reg, count);
  int data = Wire.read();
  if (data < 0) return tofFail("I2C empty read", reg, data);
  value = (uint8_t)data;
  return true;
}

bool tofWrite8(uint16_t reg, uint8_t value) {
  Wire.clearWireTimeoutFlag();
  Wire.beginTransmission((uint8_t)0x29);
  Wire.write((uint8_t)(reg >> 8));
  Wire.write((uint8_t)reg);
  Wire.write(value);
  uint8_t rc = Wire.endTransmission();
  if (Wire.getWireTimeoutFlag()) return tofFail("I2C write timeout", reg, rc);
  if (rc != 0) return tofFail("I2C write error", reg, rc);
  return true;
}

bool tofWaitBit(uint16_t reg, uint8_t mask) {
  unsigned long start = millis();
  while (millis() - start < 500UL) {
    if (machineStarted && checkEmergencyStop()) return false;
    uint8_t value;
    if (!tofRead8(reg, value)) return false;
    if (value & mask) return true;
    delay(2);
  }
  return tofFail("sensor status timeout", reg, 0);
}

// Do not use a reading from an unconfigured/brownout-reset sensor.
bool tofCheckIdentity() {
  uint8_t id, fresh;
  if (!tofRead8(VL6180X_REG_IDENTIFICATION_MODEL_ID, id)) return false;
  if (id != 0xB4) return tofFail("unexpected model ID", VL6180X_REG_IDENTIFICATION_MODEL_ID, id);
  if (!tofRead8(VL6180X_REG_SYSTEM_FRESH_OUT_OF_RESET, fresh)) return false;
  if (fresh & 0x01) return tofFail("sensor reset; power cycle required", VL6180X_REG_SYSTEM_FRESH_OUT_OF_RESET, fresh);
  return true;
}

bool tofReadSingle(uint8_t &value, bool requireValid) {
  uint8_t irq, status;
  if (!tofCheckIdentity() ||
      !tofWaitBit(VL6180X_REG_RESULT_RANGE_STATUS, 0x01) ||
      !tofRead8(VL6180X_REG_RESULT_INTERRUPT_STATUS_GPIO, irq)) return false;

  // If a previous shot completed after a failed transaction, discard it.
  // Never treat its ready bit or result as a fresh measurement.
  if (irq & 0x04) {
    if (!tofWrite8(VL6180X_REG_SYSTEM_INTERRUPT_CLEAR, 0x07) ||
        !tofRead8(VL6180X_REG_RESULT_INTERRUPT_STATUS_GPIO, irq)) return false;
    if (irq & 0x04) return tofFail("stale range interrupt", VL6180X_REG_RESULT_INTERRUPT_STATUS_GPIO, irq);
  }
  if (!tofWrite8(VL6180X_REG_SYSRANGE_START, 0x01) ||
      !tofWaitBit(VL6180X_REG_RESULT_INTERRUPT_STATUS_GPIO, 0x04) ||
      !tofRead8(VL6180X_REG_RESULT_RANGE_STATUS, status) ||
      !tofRead8(VL6180X_REG_RESULT_RANGE_VAL, value) ||
      !tofWrite8(VL6180X_REG_SYSTEM_INTERRUPT_CLEAR, 0x07)) return false;
  if (!tofCheckIdentity()) return false;
  const uint8_t rangeStatus = status >> 4;
  if (rangeStatus != VL6180X_ERROR_NONE || value == 0 || value == 255) {
    if (requireValid) return tofFail("invalid optical range", VL6180X_REG_RESULT_RANGE_STATUS, rangeStatus);
    // QuerySensors may run with an empty hopper. An optical out-of-range
    // result is unknown distance, not a controller-position fault.
    value = 255;
  }
  return true;
}

void tofLogFault(const __FlashStringHelper* prefix) {
  Serial.print(prefix);
  Serial.print(tofFault);
  Serial.print(F(" reg=0x"));
  Serial.print(tofFaultReg, HEX);
  Serial.print(F(" code="));
  Serial.print(tofWireCode);
  Serial.print(F(" z="));
  Serial.print(zPositionSteps);
  Serial.println(F(">"));
}

bool ReadRange(byte var1) {
  const bool wasStarted = machineStarted;
  const bool requireValid = wasStarted && !atHomePosition;
  // One initial attempt plus one bounded recovery at the SAME Z position.
  // Both samples must come from the same successful attempt.
  for (uint8_t attempt = 0; attempt < 2; ++attempt) {
    uint8_t first, second;
    tofFault = "none";
    tofFaultReg = 0;
    tofWireCode = 0;
    if (wasStarted && checkEmergencyStop()) return false;
    if (tofReadSingle(first, requireValid)) {
      delay(10);
      if (wasStarted && checkEmergencyStop()) return false;
      if (tofReadSingle(second, requireValid)) {
        delay(10);
        if (wasStarted && checkEmergencyStop()) return false;
        // A status-only query with either unknown reading reports unknown,
        // rather than averaging a sentinel with a real distance.
        if (!requireValid && (first == 255 || second == 255)) first = second = 255;
        range[var1 - 1] = first;
        range[var1] = second;
        if (attempt) Serial.println(F("<Info,Tray,tofRecovered=1>"));
        return true;
      }
    }
    if (wasStarted && abortRequested) return false;
    if (attempt == 0) {
      tofLogFault(F("<Info,Tray,tofRetry="));
      // Reinitialize only the AVR bus peripheral, not the sensor settings.
      // A sensor reporting fresh reset still fails closed on the retry.
      Wire.begin();
      Wire.setWireTimeout(25000UL, true);
      if (!delayWithStop(50)) {
        // A stopped status query may have abortRequested already set.
        // It must still be allowed to report a stationary controller.
        if (wasStarted) return false;
        delay(50);
      }
    }
  }
  range[var1 - 1] = 255;
  range[var1] = 255;
  if (wasStarted && abortRequested) return false;
  atHomePosition = false;
  loadingReturnReady = false;
  loadingParked = false;
  loadingRecoveryRequired = true;
  StopMachine();
  tofLogFault(F("<Error,E502,ToF "));
  return false;
}
