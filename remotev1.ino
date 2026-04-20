// ============================================================
//  ARCEE REMOTE TRANSMITTER — ESP-NOW BROADCAST
//  Board: ESP32 DevKit V1 (30-pin)
//  Author: Manav Ahire
// ============================================================

#include <esp_now.h>
#include <WiFi.h>

// ─── BROADCAST ADDRESS (all FF = everyone receives) ──────────
uint8_t broadcastMAC[] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

// ─── JOYSTICK PINS ───────────────────────────────────────────
#define LX_PIN   32
#define LY_PIN   33
#define LSW_PIN  25   // Left click  → cycle JOYSTICK mode
#define RX_PIN   34
#define RY_PIN   35
#define RSW_PIN  26   // Right click → toggle BUTTON mode

// ─── LED PINS ────────────────────────────────────────────────
#define LED_RED    22
#define LED_GREEN  23
#define LED_BLUE    4

// ─── MATRIX PINS ─────────────────────────────────────────────
#define NUM_ROWS 4
#define NUM_COLS 4
int rowPins[NUM_ROWS] = {27, 14,  5, 13};
int colPins[NUM_COLS] = {19, 18, 21,  4};

// ─── BUTTON LAYOUT ───────────────────────────────────────────
//         COL0(19) COL1(18) COL2(21) COL3(4)
// ROW0(27)   A        D        L        N
// ROW1(14)   C        G        J        P
// ROW2(5)    B        H        K        M
// ROW3(13)   E        F        I        O

// ─── JOYSTICK CALIBRATION ────────────────────────────────────
#define LX_CENTER  1861
#define LY_CENTER  1918
#define RX_CENTER  1905
#define RY_CENTER  1897
#define DEADZONE    120

// ─── DATA PACKET ─────────────────────────────────────────────
typedef struct {
  int8_t  leftMotor;
  int8_t  rightMotor;
  bool    headlights;
  bool    taillights;
  bool    policeMode;
  bool    boxOpen;
  uint8_t speedLevel;
} ArceePacket;

ArceePacket pkt;

// ─── STATE ───────────────────────────────────────────────────
uint8_t joyMode    = 1;
uint8_t btnMode    = 1;
uint8_t speedLevel = 2;

bool headOn   = false;
bool tailOn   = false;
bool policeOn = false;
bool boxOpen  = false;

bool btnCurrent  [4][4];
bool btnPrev     [4][4];
bool btnPrevState[4][4];
unsigned long btnDebounce[4][4];
#define DEBOUNCE_MS 50

unsigned long lswLastPress  = 0;
unsigned long rswLastPress  = 0;
bool lswWasPressed = false;
bool rswWasPressed = false;
#define SW_DEBOUNCE 300

bool fwdLocked = false;
bool revLocked = false;

// ─── LED HELPERS ─────────────────────────────────────────────
void blinkLED(int pin, int times, int onMs = 120, int offMs = 100) {
  for (int i = 0; i < times; i++) {
    digitalWrite(pin, HIGH);
    delay(onMs);
    digitalWrite(pin, LOW);
    if (i < times - 1) delay(offMs);
  }
}

void showSpeedFeedback() {
  if (speedLevel == 5) {
    digitalWrite(LED_BLUE, HIGH);
    delay(600);
    digitalWrite(LED_BLUE, LOW);
  } else {
    blinkLED(LED_BLUE, speedLevel, 100, 80);
  }
}

void showJoyModeFeedback() { blinkLED(LED_RED,   joyMode, 120, 100); }
void showBtnModeFeedback() { blinkLED(LED_GREEN, btnMode, 120, 100); }

// ─── AXIS MAP ────────────────────────────────────────────────
int mapAxis(int raw, int center) {
  int disp = raw - center;
  if (abs(disp) < DEADZONE) return 0;
  if (disp > 0)
    return map(disp, DEADZONE, 4095 - center, 1, 100);
  else
    return map(disp, -DEADZONE, -center, -1, -100);
}

// ─── MATRIX SCAN ─────────────────────────────────────────────
void scanMatrix() {
  for (int r = 0; r < NUM_ROWS; r++) {
    pinMode(rowPins[r], OUTPUT);
    digitalWrite(rowPins[r], LOW);
    delayMicroseconds(10);

    for (int c = 0; c < NUM_COLS; c++) {
      bool pressed = (digitalRead(colPins[c]) == LOW);
      unsigned long now = millis();
      if (pressed != btnPrev[r][c]) {
        if (now - btnDebounce[r][c] > DEBOUNCE_MS) {
          btnCurrent[r][c] = pressed;
          btnDebounce[r][c] = now;
        }
      }
      btnPrev[r][c] = pressed;
    }
    pinMode(rowPins[r], INPUT_PULLUP);
  }
}

// ─── BUTTON ACCESSORS ────────────────────────────────────────
#define BTN_A  btnCurrent[0][0]
#define BTN_D  btnCurrent[0][1]
#define BTN_L  btnCurrent[0][2]
#define BTN_N  btnCurrent[0][3]
#define BTN_C  btnCurrent[1][0]
#define BTN_G  btnCurrent[1][1]
#define BTN_J  btnCurrent[1][2]
#define BTN_P  btnCurrent[1][3]
#define BTN_B  btnCurrent[2][0]
#define BTN_H  btnCurrent[2][1]
#define BTN_K  btnCurrent[2][2]
#define BTN_M  btnCurrent[2][3]
#define BTN_E  btnCurrent[3][0]
#define BTN_F  btnCurrent[3][1]
#define BTN_I  btnCurrent[3][2]
#define BTN_O  btnCurrent[3][3]

bool justPressed(int r, int c) {
  return btnCurrent[r][c] && !btnPrevState[r][c];
}

// ─── SEND ────────────────────────────────────────────────────
void sendPacket() {
  esp_now_send(broadcastMAC, (uint8_t*)&pkt, sizeof(pkt));
}

// ─── SETUP ───────────────────────────────────────────────────
void setup() {
  Serial.begin(115200);
  delay(1000);

  pinMode(LED_RED,   OUTPUT);
  pinMode(LED_GREEN, OUTPUT);
  pinMode(LED_BLUE,  OUTPUT);
  digitalWrite(LED_RED,   LOW);
  digitalWrite(LED_GREEN, LOW);
  digitalWrite(LED_BLUE,  LOW);

  // all 3 flash = booted clean
  digitalWrite(LED_RED,   HIGH);
  digitalWrite(LED_GREEN, HIGH);
  digitalWrite(LED_BLUE,  HIGH);
  delay(500);
  digitalWrite(LED_RED,   LOW);
  digitalWrite(LED_GREEN, LOW);
  digitalWrite(LED_BLUE,  LOW);
  delay(200);

  pinMode(LSW_PIN, INPUT_PULLUP);
  pinMode(RSW_PIN, INPUT_PULLUP);

  for (int c = 0; c < NUM_COLS; c++) pinMode(colPins[c], INPUT_PULLUP);
  for (int r = 0; r < NUM_ROWS; r++) pinMode(rowPins[r], INPUT_PULLUP);

  memset(btnCurrent,    false, sizeof(btnCurrent));
  memset(btnPrev,       false, sizeof(btnPrev));
  memset(btnPrevState,  false, sizeof(btnPrevState));
  memset(btnDebounce,   0,     sizeof(btnDebounce));

  WiFi.mode(WIFI_STA);
  WiFi.disconnect();

  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW INIT FAILED");
    while (true) { blinkLED(LED_RED, 1, 50, 50); }
  }

  // register broadcast peer
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, broadcastMAC, 6);
  peer.channel = 0;
  peer.encrypt = false;
  esp_now_add_peer(&peer);

  Serial.println("ARCEE Remote Online — broadcasting.");
  delay(200);
  showJoyModeFeedback();
  delay(300);
  showBtnModeFeedback();
  delay(300);
  showSpeedFeedback();
}

// ─── LOOP ────────────────────────────────────────────────────
void loop() {
  memcpy(btnPrevState, btnCurrent, sizeof(btnCurrent));
  scanMatrix();

  unsigned long now = millis();

  // ── JOYSTICK CLICKS ──────────────────────────────────────
  bool lswNow = (digitalRead(LSW_PIN) == LOW);
  bool rswNow = (digitalRead(RSW_PIN) == LOW);

  // only act if EXACTLY ONE is pressed
  bool onlyLeft  = lswNow && !rswNow;
  bool onlyRight = rswNow && !lswNow;

  // Left click → cycle JOYSTICK mode (1→2→3→1)
  if (onlyLeft && !lswWasPressed && now - lswLastPress > SW_DEBOUNCE) {
    lswLastPress = now;
    joyMode++;
    if (joyMode > 3) joyMode = 1;
    Serial.print("Joystick Mode: ");
    Serial.println(joyMode);
    showJoyModeFeedback();
  }
  lswWasPressed = lswNow;

  // Right click → toggle BUTTON mode (1↔2)
  if (onlyRight && !rswWasPressed && now - rswLastPress > SW_DEBOUNCE) {
    rswLastPress = now;
    btnMode = (btnMode == 1) ? 2 : 1;
    Serial.print("Button Mode: ");
    Serial.println(btnMode);
    showBtnModeFeedback();
  }
  rswWasPressed = rswNow;

  // ── SPEED ────────────────────────────────────────────────
  if (justPressed(0, 0)) {        // A = speed down
    if (speedLevel > 1) {
      speedLevel--;
      Serial.print("Speed level: "); Serial.println(speedLevel);
      showSpeedFeedback();
    }
  }
  if (justPressed(1, 3)) {        // P = speed up
    if (speedLevel < 5) {
      speedLevel++;
      Serial.print("Speed level: "); Serial.println(speedLevel);
      showSpeedFeedback();
    }
  }

  // ── LIGHTS ───────────────────────────────────────────────
  if (justPressed(3, 1)) { headOn   = !headOn;   Serial.print("Head: ");   Serial.println(headOn);   }
  if (justPressed(2, 2)) { tailOn   = !tailOn;   Serial.print("Tail: ");   Serial.println(tailOn);   }
  if (justPressed(2, 1)) { policeOn = !policeOn; Serial.print("Police: "); Serial.println(policeOn); }
  if (justPressed(3, 2)) { boxOpen  = !boxOpen;  Serial.print("Box: ");    Serial.println(boxOpen);  }

  // ── READ JOYSTICKS ───────────────────────────────────────
  int lx = mapAxis(analogRead(LX_PIN), LX_CENTER);
  int ly = mapAxis(analogRead(LY_PIN), LY_CENTER);
  int rx = mapAxis(analogRead(RX_PIN), RX_CENTER);
  int ry = mapAxis(analogRead(RY_PIN), RY_CENTER);

  // ── JOYSTICK → MOTORS ────────────────────────────────────
  int joyLeft = 0, joyRight = 0;

  if (joyMode == 1) {
    // RC: LY = throttle, LX = steer
    joyLeft  = constrain(ly - lx, -100, 100);
    joyRight = constrain(ly + lx, -100, 100);
  }
  else if (joyMode == 2) {
    // Tank: LX = left motor, RX = right motor
    joyLeft  = lx;
    joyRight = rx;
  }
  else {
    // Single stick: RY = throttle, RX = steer
    joyLeft  = constrain(ry - rx, -100, 100);
    joyRight = constrain(ry + rx, -100, 100);
  }

  // ── BUTTONS → MOTORS ─────────────────────────────────────
  int btnLeft = 0, btnRight = 0;

  if (btnMode == 1) {
    // UNIFIED SAFE
    bool anyFwd = BTN_B || BTN_M;
    bool anyRev = BTN_E || BTN_O;
    bool anyL   = BTN_C;
    bool anyR   = BTN_D || BTN_L || BTN_N;

    if (anyFwd && !revLocked) { fwdLocked = true;  revLocked = false; }
    if (anyRev && !fwdLocked) { revLocked = true;  fwdLocked = false; }
    if (!anyFwd && !anyRev)   { fwdLocked = false; revLocked = false; }

    int base = 0;
    if (fwdLocked) base =  100;
    if (revLocked) base = -100;

    if      (anyL && !anyR) { btnLeft = base - 100; btnRight = base + 100; }
    else if (anyR && !anyL) { btnLeft = base + 100; btnRight = base - 100; }
    else                    { btnLeft = base;        btnRight = base;       }
  }
  else {
    // INDEPENDENT
    if      (BTN_B)                     btnLeft =  100;
    else if (BTN_E)                     btnLeft = -100;
    else if (BTN_C && !BTN_B && !BTN_E) btnLeft = -100;

    if      (BTN_M)                     btnRight =  100;
    else if (BTN_O)                     btnRight = -100;
    else if (BTN_N && !BTN_M && !BTN_O) btnRight = -100;
  }

  // ── BLEND + SPEED ────────────────────────────────────────
  int finalLeft  = constrain(joyLeft  + btnLeft,  -100, 100);
  int finalRight = constrain(joyRight + btnRight, -100, 100);

  int speedPct  = speedLevel * 20;
  finalLeft     = (finalLeft  * speedPct) / 100;
  finalRight    = (finalRight * speedPct) / 100;

  // ── PACK AND SEND ────────────────────────────────────────
  pkt.leftMotor  = (int8_t)finalLeft;
  pkt.rightMotor = (int8_t)finalRight;
  pkt.headlights = headOn;
  pkt.taillights = tailOn;
  pkt.policeMode = policeOn;
  pkt.boxOpen    = boxOpen;
  pkt.speedLevel = speedLevel;

  sendPacket();
  delay(20);
}
