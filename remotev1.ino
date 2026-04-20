// ============================================================
//  ARCEE ROBOT RECEIVER — ESP-NOW BROADCAST + WebServer
//  Board: ESP32 DevKit V1 (30-pin)
//  Author: Manav Ahire
// ============================================================

#include <esp_now.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ESP32Servo.h>

// ─── MOTORS (BTS7960) ────────────────────────────────────────
#define L_FWD  32
#define L_REV  33
#define R_FWD  27
#define R_REV  14

// ─── LIGHTS ──────────────────────────────────────────────────
#define HEADLIGHTS  18
#define TAILLIGHTS  19

// ─── STATUS LEDs ─────────────────────────────────────────────
#define LED_ESPNOW  16
#define LED_WIFI    17

// ─── MODE BUTTON ─────────────────────────────────────────────
#define MODE_BTN  13

// ─── SERVO ───────────────────────────────────────────────────
#define SERVO_PIN   23
#define BOX_CLOSED  10
#define BOX_OPEN   170
Servo boxServo;

// ─── WIFI ────────────────────────────────────────────────────
const char* AP_SSID = "ARCEE";
const char* AP_PASS = "transform";
WebServer webServer(80);

// ─── PACKET ──────────────────────────────────────────────────
typedef struct {
  int8_t  leftMotor;
  int8_t  rightMotor;
  bool    headlights;
  bool    taillights;
  bool    policeMode;
  bool    boxOpen;
  uint8_t speedLevel;
} ArceePacket;

volatile ArceePacket latestPkt;
volatile bool newData   = false;
volatile bool connected = false;

bool espnowMode = true;

unsigned long lastPacketTime  = 0;
unsigned long lastStatusBlink = 0;
unsigned long lastPoliceTick  = 0;
unsigned long modeBtnLast     = 0;
bool modeBtnWasPressed        = false;
bool statusLedState           = false;
int  policeStep               = 0;

#define MODE_DEBOUNCE  500
#define SIGNAL_TIMEOUT 500

// ─── MOTORS ──────────────────────────────────────────────────
void setMotors(int l, int r) {
  l = constrain(l, -255, 255);
  r = constrain(r, -255, 255);
  
  // Write directly to t' pins now
  ledcWrite(L_FWD, l >= 0 ? l  : 0);
  ledcWrite(L_REV, l <  0 ? -l : 0);
  ledcWrite(R_FWD, r >= 0 ? r  : 0);
  ledcWrite(R_REV, r <  0 ? -r : 0);
}

void stopMotors() { setMotors(0, 0); }

// ─── ESP-NOW CALLBACK ────────────────────────────────────────
void onDataRecv(const esp_now_recv_info_t* info,
                const uint8_t* data, int len) {
  if (len == sizeof(ArceePacket)) {
    memcpy((void*)&latestPkt, data, sizeof(ArceePacket));
    newData        = true;
    connected      = true;
    lastPacketTime = millis();
  }
}

// ─── APPLY PACKET ────────────────────────────────────────────
void applyPacket() {
  int l = map(latestPkt.leftMotor,  -100, 100, -255, 255);
  int r = map(latestPkt.rightMotor, -100, 100, -255, 255);
  setMotors(l, r);

  if (!latestPkt.policeMode) {
    digitalWrite(HEADLIGHTS, latestPkt.headlights ? HIGH : LOW);
    digitalWrite(TAILLIGHTS, latestPkt.taillights ? HIGH : LOW);
  }

  boxServo.write(latestPkt.boxOpen ? BOX_OPEN : BOX_CLOSED);
}

// ─── POLICE LED ──────────────────────────────────────────────
void updatePolice() {
  unsigned long now = millis();
  if (now - lastPoliceTick < 110) return;
  lastPoliceTick = now;

  if (policeStep < 6) {
    digitalWrite(HEADLIGHTS, (policeStep % 2 == 0) ? HIGH : LOW);
    digitalWrite(TAILLIGHTS, LOW);
  } else {
    digitalWrite(HEADLIGHTS, LOW);
    digitalWrite(TAILLIGHTS, (policeStep % 2 == 0) ? HIGH : LOW);
  }
  policeStep++;
  if (policeStep >= 12) policeStep = 0;
}

// ─── STATUS LED ──────────────────────────────────────────────
void updateStatusLED() {
  unsigned long now = millis();
  if (espnowMode) {
    digitalWrite(LED_WIFI, LOW);
    if (connected) {
      digitalWrite(LED_ESPNOW, HIGH);      // solid = linked
    } else {
      if (now - lastStatusBlink > 400) {   // blink = waiting
        lastStatusBlink = now;
        statusLedState  = !statusLedState;
        digitalWrite(LED_ESPNOW, statusLedState);
      }
    }
  } else {
    digitalWrite(LED_ESPNOW, LOW);
    digitalWrite(LED_WIFI, HIGH);
  }
}

// ─── SIGNAL WATCHDOG ─────────────────────────────────────────
void checkSignalLoss() {
  if (!espnowMode) return;
  if (connected && millis() - lastPacketTime > SIGNAL_TIMEOUT) {
    connected = false;
    stopMotors();
    digitalWrite(HEADLIGHTS, LOW);
    digitalWrite(TAILLIGHTS, LOW);
    Serial.println("Signal lost — stopped.");
  }
}

// ─── WEBSERVER UI ────────────────────────────────────────────
bool wsHeadOn   = false;
bool wsTailOn   = false;
bool wsPoliceOn = false;
bool wsBoxOpen  = false;

const char* webUI = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
  <meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1,user-scalable=no">
  <title>Arcee</title>
  <style>
    *{box-sizing:border-box;margin:0;padding:0;
      -webkit-tap-highlight-color:transparent;
      -webkit-touch-callout:none;
      user-select:none;-webkit-user-select:none;
      touch-action:none;}
    body{background:#f4f4f4;font-family:system-ui,sans-serif;color:#111;}
    header{background:#fff;border-bottom:1px solid #e8e8e8;
      padding:14px 20px;display:flex;
      justify-content:space-between;align-items:center;}
    h1{font-size:15px;font-weight:600;letter-spacing:2px;}
    .dot{width:7px;height:7px;border-radius:50%;
      background:#4caf50;display:inline-block;margin-right:5px;}
    #wstat{font-size:12px;color:#888;}
    .panel{background:#fff;margin:10px;border-radius:14px;
      padding:16px;border:1px solid #ebebeb;}
    .lbl{font-size:10px;letter-spacing:1.5px;color:#bbb;margin-bottom:12px;}
    .dpad{display:grid;
      grid-template-columns:64px 64px 64px;
      grid-template-rows:64px 64px 64px;
      gap:6px;margin:0 auto;width:fit-content;}
    .d{background:#fafafa;border:1px solid #e8e8e8;
      border-radius:12px;display:flex;align-items:center;
      justify-content:center;font-size:22px;cursor:pointer;}
    .d:active{background:#111;color:#fff;border-color:#111;}
    .empty{background:transparent!important;
      border:none!important;pointer-events:none;}
    .spd-wrap{text-align:center;margin-top:14px;}
    .spd-num{font-size:28px;font-weight:700;}
    .spd-lbl{font-size:10px;color:#bbb;letter-spacing:1px;}
    input[type=range]{width:100%;accent-color:#111;margin-top:8px;}
    .joy-zone{height:140px;background:#fafafa;
      border:1px solid #ebebeb;border-radius:12px;
      position:relative;overflow:hidden;}
    #thumb{width:44px;height:44px;border-radius:50%;
      background:#111;position:absolute;pointer-events:none;
      display:none;transform:translate(-50%,-50%);}
    .hint{position:absolute;top:50%;left:50%;
      transform:translate(-50%,-50%);
      font-size:11px;color:#ccc;letter-spacing:1px;
      pointer-events:none;}
    .btn-grid{display:grid;
      grid-template-columns:1fr 1fr;gap:8px;}
    .sys{padding:14px 8px;border-radius:10px;
      border:1px solid #e8e8e8;background:#fafafa;
      font-size:12px;font-weight:500;color:#555;
      cursor:pointer;text-align:center;letter-spacing:0.5px;}
    .sys:active{background:#f0f0f0;}
    .sys.on{background:#111;color:#fff;border-color:#111;}
  </style>
</head>
<body oncontextmenu="return false;">

<header>
  <h1>ARCEE</h1>
  <div id="wstat"><span class="dot"></span>WIFI MODE</div>
</header>

<div class="panel">
  <div class="lbl">DRIVE</div>
  <div class="dpad">
    <div class="empty"></div>
    <div class="d" id="dF">&#9650;</div>
    <div class="empty"></div>
    <div class="d" id="dL">&#9664;</div>
    <div class="d empty"
      style="border:1px solid #f0f0f0!important;
             border-radius:12px!important;"></div>
    <div class="d" id="dR">&#9654;</div>
    <div class="empty"></div>
    <div class="d" id="dB">&#9660;</div>
    <div class="empty"></div>
  </div>
  <div class="spd-wrap">
    <div class="spd-num" id="spd-val">60%</div>
    <div class="spd-lbl">SPEED</div>
    <input type="range" id="slider"
      min="20" max="100" step="20" value="60"
      oninput="document.getElementById('spd-val').innerText=
               this.value+'%'">
  </div>
</div>

<div class="panel">
  <div class="lbl">JOYSTICK</div>
  <div class="joy-zone" id="joy">
    <div class="hint" id="hint">TOUCH TO DRIVE</div>
    <div id="thumb"></div>
  </div>
</div>

<div class="panel">
  <div class="lbl">SYSTEMS</div>
  <div class="btn-grid">
    <div class="sys" id="bH" onclick="tog('head','bH')">HEADLIGHTS</div>
    <div class="sys" id="bT" onclick="tog('tail','bT')">TAILLIGHTS</div>
    <div class="sys" id="bP" onclick="tog('police','bP')">POLICE LEDs</div>
    <div class="sys" id="bB" onclick="tog('box','bB')">PAYLOAD BOX</div>
  </div>
</div>

<script>
function f(u){fetch(u).catch(function(){});}
function tog(cmd,id){
  document.getElementById(id).classList.toggle('on');
  f('/toggle?cmd='+cmd);
}
var dmap={dF:'fwd',dB:'rev',dL:'left',dR:'right'};
Object.keys(dmap).forEach(function(id){
  var el=document.getElementById(id);
  el.addEventListener('touchstart',function(e){
    e.preventDefault();
    var s=Math.floor(
      parseInt(document.getElementById('slider').value)/100*255);
    f('/drive?cmd='+dmap[id]+'&spd='+s);
  });
  el.addEventListener('touchend',function(e){
    e.preventDefault();f('/stop');});
  el.addEventListener('touchcancel',function(e){
    e.preventDefault();f('/stop');});
});

var joy=document.getElementById('joy');
var thumb=document.getElementById('thumb');
var hint=document.getElementById('hint');
var jActive=false,sX=0,sY=0,maxR=58;

joy.addEventListener('touchstart',function(e){
  e.preventDefault();jActive=true;
  var r=joy.getBoundingClientRect();
  sX=e.touches[0].clientX-r.left;
  sY=e.touches[0].clientY-r.top;
  thumb.style.left=sX+'px';
  thumb.style.top=sY+'px';
  thumb.style.display='block';
  hint.style.display='none';
});

joy.addEventListener('touchmove',function(e){
  if(!jActive)return;e.preventDefault();
  var r=joy.getBoundingClientRect();
  var cx=e.touches[0].clientX-r.left;
  var cy=e.touches[0].clientY-r.top;
  var dx=cx-sX,dy=cy-sY;
  var dist=Math.sqrt(dx*dx+dy*dy);
  if(dist>maxR){dx=dx/dist*maxR;dy=dy/dist*maxR;}
  thumb.style.left=(sX+dx)+'px';
  thumb.style.top=(sY+dy)+'px';
  var jx=Math.round(dx/maxR*255);
  var jy=Math.round(-dy/maxR*255);
  var l=Math.max(-255,Math.min(255,jy-jx));
  var rv=Math.max(-255,Math.min(255,jy+jx));
  f('/joy?l='+l+'&r='+rv);
});

function jStop(e){
  if(!jActive)return;
  e.preventDefault();jActive=false;
  thumb.style.display='none';
  hint.style.display='block';
  f('/stop');
}
joy.addEventListener('touchend',jStop);
joy.addEventListener('touchcancel',jStop);
</script>
</body>
</html>
)rawliteral";

// ─── WEBSERVER HANDLERS ──────────────────────────────────────
void wsHandleRoot()  { webServer.send(200,"text/html",webUI); }
void wsHandleStop()  { stopMotors(); webServer.send(200,"text/plain","OK"); }

void wsHandleDrive() {
  String cmd = webServer.arg("cmd");
  int    spd = webServer.arg("spd").toInt();
  if      (cmd=="fwd")   setMotors( spd,  spd);
  else if (cmd=="rev")   setMotors(-spd, -spd);
  else if (cmd=="left")  setMotors(-spd,  spd);
  else if (cmd=="right") setMotors( spd, -spd);
  webServer.send(200,"text/plain","OK");
}

void wsHandleJoy() {
  int l = webServer.arg("l").toInt();
  int r = webServer.arg("r").toInt();
  setMotors(l, r);
  webServer.send(200,"text/plain","OK");
}

void wsHandleToggle() {
  String cmd = webServer.arg("cmd");
  if (cmd=="head")  { wsHeadOn   = !wsHeadOn;
                      digitalWrite(HEADLIGHTS, wsHeadOn);   }
  if (cmd=="tail")  { wsTailOn   = !wsTailOn;
                      digitalWrite(TAILLIGHTS, wsTailOn);   }
  if (cmd=="police"){ wsPoliceOn = !wsPoliceOn;              }
  if (cmd=="box")   { wsBoxOpen  = !wsBoxOpen;
                      boxServo.write(wsBoxOpen?BOX_OPEN:BOX_CLOSED); }
  webServer.send(200,"text/plain","OK");
}

// ─── MODE SWITCHING ──────────────────────────────────────────
void switchToWebServer() {
  espnowMode = false;
  stopMotors();
  esp_now_deinit();
  delay(100);
  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASS);
  webServer.on("/",       wsHandleRoot);
  webServer.on("/drive",  wsHandleDrive);
  webServer.on("/joy",    wsHandleJoy);
  webServer.on("/stop",   wsHandleStop);
  webServer.on("/toggle", wsHandleToggle);
  webServer.begin();
  Serial.println("WebServer mode — connect to ARCEE wifi.");
  Serial.print("IP: "); Serial.println(WiFi.softAPIP());
}

void switchToESPNow() {
  webServer.stop();
  delay(100);
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  delay(100);
  if (esp_now_init() == ESP_OK) {
    esp_now_register_recv_cb(onDataRecv);
  }
  espnowMode = true;
  connected  = false;
  stopMotors();
  Serial.println("ESP-NOW mode — listening.");
}

// ─── SETUP ───────────────────────────────────────────────────
void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println("ARCEE Robot booting...");

  pinMode(HEADLIGHTS, OUTPUT); digitalWrite(HEADLIGHTS, LOW);
  pinMode(TAILLIGHTS, OUTPUT); digitalWrite(TAILLIGHTS, LOW);
  pinMode(LED_ESPNOW, OUTPUT); digitalWrite(LED_ESPNOW, LOW);
  pinMode(LED_WIFI,   OUTPUT); digitalWrite(LED_WIFI,   LOW);
  pinMode(MODE_BTN, INPUT_PULLUP);

  // startup blink on LED 16
  for (int i = 0; i < 3; i++) {
    digitalWrite(LED_ESPNOW, HIGH); delay(150);
    digitalWrite(LED_ESPNOW, LOW);  delay(150);
  }
  Serial.println("LEDs OK");

  // servo
  ESP32PWM::allocateTimer(0);
  ESP32PWM::allocateTimer(1);
  ESP32PWM::allocateTimer(2);
  ESP32PWM::allocateTimer(3);
  boxServo.setPeriodHertz(50);
  boxServo.attach(SERVO_PIN, 500, 2400);
  boxServo.write(BOX_CLOSED);
  Serial.println("Servo OK");

  // motors - The new ESP32 Core v3 way
  ledcAttach(L_FWD, 2000, 8);
  ledcAttach(L_REV, 2000, 8);
  ledcAttach(R_FWD, 2000, 8);
  ledcAttach(R_REV, 2000, 8);
  
  stopMotors();
  Serial.println("Motors OK");

  // ESP-NOW
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW FAILED");
    while (true) {
      digitalWrite(LED_ESPNOW, HIGH); delay(80);
      digitalWrite(LED_ESPNOW, LOW);  delay(80);
    }
  }
  esp_now_register_recv_cb(onDataRecv);
  Serial.println("ESP-NOW OK — listening for remote...");
}

// ─── LOOP ────────────────────────────────────────────────────
void loop() {

  // ── MODE BUTTON (edge detect, no repeat) ─────────────────
  bool modeBtnNow = (digitalRead(MODE_BTN) == LOW);
  if (modeBtnNow && !modeBtnWasPressed &&
      millis() - modeBtnLast > MODE_DEBOUNCE) {
    modeBtnLast = millis();
    if (espnowMode) switchToWebServer();
    else            switchToESPNow();
  }
  modeBtnWasPressed = modeBtnNow;

  // ── STATUS LED ───────────────────────────────────────────
  updateStatusLED();

  // ── ESP-NOW MODE ─────────────────────────────────────────
  if (espnowMode) {
    checkSignalLoss();
    if (newData) {
      newData = false;
      applyPacket();
      if (!latestPkt.policeMode) policeStep = 0;
    }
    if (latestPkt.policeMode) updatePolice();
  }

  // ── WEBSERVER MODE ───────────────────────────────────────
  else {
    webServer.handleClient();
    if (wsPoliceOn) updatePolice();
    else            policeStep = 0;
  }
}
