/* =====================================================================
   focus_tracker.ino   —  ESP32 DevKit V1 (30핀) / Arduino IDE 2.x
   「집중 세션 트래커」 : 착석·조도로 자동 일시정지되는 스톱워치

   [배선]  (모두 브레드보드 기준. 모듈 VCC 주의)
     OLED  VCC→3.3V  GND→GND   SDA→GPIO21  SCL→GPIO22
     IR-A(좌석)  VCC→3.3V  GND→GND  OUT→GPIO25    (감지 시 LOW)
     LDR-A(책상) VCC→3.3V GND→GND  AO→GPIO34   (ADC1 전용)
     LED 빨강 → GPIO18 + 220Ω~1kΩ → GND
     LED 파랑 → GPIO19 + 220Ω~1kΩ → GND
     LED 노랑 → GPIO23 + 220Ω~1kΩ → GND
     START/STOP 버튼 다리1→GPIO32, 대각 다리→GND   (내부 풀업)
     대기 중 누름=새 세션 시작, 공부/자동 일시정지 중 누름=세션 종료
     Wokwi 피에조 부저 2(+) → GPIO27, 1(−) → GND
       ※ 실물 부저/스피커는 종류와 정격 확인 후 구동 회로를 결정합니다.

   [라이브러리]
     Adafruit SSD1306, Adafruit GFX Library (PubSubClient는 USE_MQTT=1일 때)

   [상태]
     IDLE        세션 없음            LED 꺼짐
     STUDY       가산 중              LED 빨강
     PAUSE_LIGHT 불 꺼짐(어두움)      LED 파랑
     PAUSE_AWAY  자리 비움            LED 노랑
   ===================================================================== */

#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

/* ---------------- 사용자 설정 ---------------- */
#define USE_MQTT      0              // 0이면 WiFi/MQTT 완전히 끔(시리얼만)
#define WIFI_SSID     "YOUR_SSID"
#define WIFI_PASS     "YOUR_PASS"
#define MQTT_HOST     "192.168.0.10" // Mosquitto가 도는 PC의 IP
#define MQTT_PORT     1883
#define DEVICE_ID     "focus01"

#define SCREEN_W      128
#define SCREEN_H      64             // 128x32 패널이면 32로 수정

// 조도 임계값(mV). LDR 모듈은 "밝을수록 mV가 낮음"
// → 시리얼로 실측한 뒤 반드시 수정 (불 켬 / 불 끔 두 값을 재서 그 사이)
#define LIGHT_BRIGHT_MV  1200        // 이보다 낮으면 '불 켜짐'
#define LIGHT_DARK_MV    1600        // 이보다 높으면 '불 꺼짐' (히스테리시스)

#define AWAY_MS       5000           // 5초 미착석 → PAUSE_AWAY
#define RETURN_MS      400           // 0.4초 착석 → 재개
#define DARK_MS       2000           // 2초 어두움 → PAUSE_LIGHT
#define BRIGHT_MS      500           // 0.5초 밝음 → 재개
#define DEBOUNCE_MS     30
#define USE_BUZZER      1            // 0이면 부저 코드 전부 무효화
#define PUB_MS       10000           // 텔레메트리 주기
#define SUMMARY_MS    4000           // 종료 후 요약 표시 시간

/* ---------------- 핀 ---------------- */
static const uint8_t PIN_SDA = 21, PIN_SCL = 22;
static const uint8_t PIN_IR_SEAT = 25;
static const uint8_t PIN_LDR_DESK = 34;
static const uint8_t PIN_LED_STUDY = 18, PIN_LED_PAUSE_LIGHT = 19, PIN_LED_PAUSE_AWAY = 23;
static const uint8_t PIN_BTN_TOGGLE = 32;
static const uint8_t PIN_BUZZER = 27;

Adafruit_SSD1306 d(SCREEN_W, SCREEN_H, &Wire, -1);

#if USE_MQTT
#include <WiFi.h>
#include <PubSubClient.h>
WiFiClient net;
PubSubClient mqtt(net);
uint32_t tWifiTry = 0, tMqttTry = 0, tPub = 0;
#endif

/* ---------------- 상태 ---------------- */
enum St : uint8_t { IDLE, STUDY, PAUSE_LIGHT, PAUSE_AWAY };
St st = IDLE;

uint32_t studyMs   = 0;   // 현재 세션 가산 시간
uint32_t todayMs   = 0;   // 오늘 누적(RAM, 재부팅 시 초기화)
uint16_t sessions  = 0;
uint16_t pLight    = 0, pAway = 0;
uint32_t tLast     = 0;   // loop dt 계산
uint32_t tAwaySince = 0, tSeatSince = 0, tDarkSince = 0, tBrightSince = 0;
uint32_t tSummary  = 0;   // 0이 아니면 요약 표시 중
bool     isDark    = false;
int      mvDesk = 0;
bool     seat = false;

/* ---------------- 버튼(디바운스) ---------------- */
struct Btn {
  uint8_t pin; bool raw, stable; uint32_t tChange;
  void begin(uint8_t p) {
    pin = p; pinMode(p, INPUT_PULLUP);
    raw = stable = (digitalRead(p) == LOW); tChange = millis();
  }
  // 눌리는 순간 1회 true
  bool pressed() {
    bool v = (digitalRead(pin) == LOW);
    if (v != raw) { raw = v; tChange = millis(); }
    if ((millis() - tChange) > DEBOUNCE_MS && v != stable) {
      stable = v;
      return stable;              // 상승(누름) 시 true, 뗄 때 false
    }
    return false;
  }
} btnToggle;

/* ---------------- 유틸 ---------------- */
// ADC 원시값 → mV. Wokwi 시뮬레이터와 실제 보드에서 동일하게 동작하도록
// analogReadMilliVolts()(eFuse 캘리브레이션 의존) 대신 선형 환산 + 8회 평균 사용.
static int readMv(uint8_t pin) {
  uint32_t sum = 0;
  for (int i = 0; i < 8; i++) sum += analogRead(pin);
  return (int)((sum / 8) * 3300UL / 4095UL);
}
static void leds(bool g, bool r, bool b) {
  digitalWrite(PIN_LED_STUDY, g); digitalWrite(PIN_LED_PAUSE_LIGHT, r); digitalWrite(PIN_LED_PAUSE_AWAY, b);
}
static void fmtHMS(char *out, size_t n, uint32_t ms) {
  uint32_t s = ms / 1000;
  snprintf(out, n, "%lu:%02lu:%02lu", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60), (unsigned long)(s % 60));
}
static void fmtMM(char *out, size_t n, uint32_t ms) {
  uint32_t s = ms / 1000;
  snprintf(out, n, "%luh%02lum", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60));
}
static const char *stateStr() {
  switch (st) {
    case STUDY:       return "STUDY";
    case PAUSE_LIGHT: return "PAUSED LIGHT";
    case PAUSE_AWAY:  return "PAUSED AWAY";
    default:          return "READY";
  }
}

/* ---------------- 부저 (비블로킹 패턴) ---------------- */
// 주의: Arduino IDE는 .ino 맨 위에 함수 원형(prototype)을 자동 삽입합니다.
// 사용자 정의 struct를 매개변수로 쓰면 원형이 struct보다 먼저 생성되어
// "'Note' does not name a type" 오류가 납니다.
// → 기본 타입만 쓰는 "배열 포인터" 형태로 구현합니다.
#if USE_BUZZER
//                     {주파수Hz, 길이ms}
static const uint16_t PAT_START[][2]  = {{880, 70}, {0, 50}, {1320, 110}};
static const uint16_t PAT_AWAY[][2]   = {{440, 160}, {0, 40}, {330, 160}};
static const uint16_t PAT_LIGHT[][2]  = {{330, 200}};
static const uint16_t PAT_RESUME[][2] = {{1320, 90}};
static const uint16_t PAT_END[][2]    = {{1046, 110}, {0, 60}, {784, 110}, {0, 60}, {523, 220}};

static const uint16_t (*pat)[2] = nullptr;
static uint8_t  nPat = 0, iPat = 0;
static uint32_t tSeg = 0;

static void playNotes(const uint16_t (*p)[2], uint8_t n) {
  pat = p; nPat = n; iPat = 0; tSeg = millis();
  noTone(PIN_BUZZER);
  if (p[0][0]) tone(PIN_BUZZER, p[0][0]);
}
static void buzzTick() {
  if (!pat) return;
  uint32_t now = millis();
  if (now - tSeg < pat[iPat][1]) return;
  noTone(PIN_BUZZER);
  iPat++;
  if (iPat >= nPat) { pat = nullptr; return; }
  if (pat[iPat][0]) tone(PIN_BUZZER, pat[iPat][0]);
  tSeg = now;
}
#else
#define playNotes(p, n) ((void)0)
#define buzzTick()      ((void)0)
#endif

/* ---------------- OLED ---------------- */
static void draw(uint32_t now) {
  char big[12], line[24];
  d.clearDisplay();
  d.setTextColor(SSD1306_WHITE);

  // 요약 표시 중이면 요약 화면
  if (tSummary) {
    fmtMM(line, sizeof(line), todayMs);
    d.setTextSize(1); d.setCursor(0, 0);  d.print("SESSION END");
    d.setTextSize(2); d.setCursor(0, 14); fmtHMS(big, sizeof(big), studyMs);
    d.print(big);
    d.setTextSize(1); d.setCursor(0, 38); d.printf("pause L%u / A%u", pLight, pAway);
    d.setCursor(0, 50);                   d.printf("TODAY %s x%u", line, sessions);
    d.display();
    return;
  }

  // 상태바
  d.setTextSize(1); d.setCursor(0, 0); d.print(stateStr());
#if USE_MQTT
  d.setCursor(88, 0);
  d.print(mqtt.connected() ? "MQTT*" : (WiFi.status() == WL_CONNECTED ? "wifi-" : "-----"));
#endif

  // 타이머
  d.setTextSize(2); d.setCursor(0, 12);
  fmtHMS(big, sizeof(big), studyMs); d.print(big);

  // 조도 / 상태
  d.setTextSize(1); d.setCursor(0, 34);
  d.printf("LIGHT %4dmV", mvDesk);
  fmtMM(line, sizeof(line), todayMs);
  d.setCursor(0, 44); d.printf("TODAY %s x%u", line, sessions);
  d.setCursor(0, 56);
  if (st == PAUSE_AWAY)       d.printf("AWAY %lus", (unsigned long)((now - tAwaySince) / 1000));
  else if (st == PAUSE_LIGHT) d.printf("DARK %lus", (unsigned long)((now - tDarkSince) / 1000));
  else                        d.printf("%s  %s", seat ? "SEAT" : "AWAY", isDark ? "DARK" : "LIGHT");
  d.display();
}

/* ---------------- MQTT ---------------- */
#if USE_MQTT
static void mqttEnsure(uint32_t now) {
  if (WiFi.status() != WL_CONNECTED) {
    if (now - tWifiTry > 15000) { tWifiTry = now; WiFi.reconnect(); }
    return;
  }
  if (mqtt.connected() || now - tMqttTry < 5000) return;
  tMqttTry = now;
  char cid[32]; snprintf(cid, sizeof(cid), "%s-%04X", DEVICE_ID, (unsigned)(ESP.getEfuseMac() & 0xFFFF));
  // LWT: 오프라인이면 브로커가 status 토픽에 남김
  if (mqtt.connect(cid, nullptr, nullptr,
                   "aiot/" DEVICE_ID "/status", 1, true, "{\"online\":false}")) {
    mqtt.publish("aiot/" DEVICE_ID "/status", "{\"online\":true}", true);
  }
}
static void mqttPublish(bool force) {
  uint32_t now = millis();
  if (!mqtt.connected() || (!force && now - tPub < PUB_MS)) return;
  tPub = now;
  char p[240];
  snprintf(p, sizeof(p),
           "{\"dev\":\"%s\",\"ts\":%lu,\"st\":%u,\"study\":%lu,\"today\":%lu,"
           "\"seat\":%d,\"dark\":%d,\"mvDesk\":%d,\"sess\":%u}",
           DEVICE_ID, (unsigned long)(now / 1000), (unsigned)st,
           (unsigned long)(studyMs / 1000), (unsigned long)(todayMs / 1000),
           seat ? 1 : 0, isDark ? 1 : 0, mvDesk, sessions);
  mqtt.publish("aiot/" DEVICE_ID "/telemetry", p);
}
static void mqttEvent(uint32_t durS, uint16_t l, uint16_t a) {
  if (!mqtt.connected()) return;
  char p[160];
  snprintf(p, sizeof(p),
           "{\"dev\":\"%s\",\"ev\":\"session_end\",\"dur\":%lu,\"pauseLight\":%u,\"pauseAway\":%u}",
           DEVICE_ID, (unsigned long)durS, l, a);
  mqtt.publish("aiot/" DEVICE_ID "/event", p);
}
#endif

/* ---------------- setup ---------------- */
void setup() {
  Serial.begin(115200);
  pinMode(PIN_IR_SEAT, INPUT_PULLUP);
  pinMode(PIN_LED_STUDY, OUTPUT); pinMode(PIN_LED_PAUSE_LIGHT, OUTPUT); pinMode(PIN_LED_PAUSE_AWAY, OUTPUT);
  leds(0, 0, 0);
  analogReadResolution(12);
  analogSetPinAttenuation(PIN_LDR_DESK, ADC_11db);
  btnToggle.begin(PIN_BTN_TOGGLE);

  Wire.begin(PIN_SDA, PIN_SCL);
  Wire.setClock(400000);
  if (!d.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    Serial.println("OLED init fail (0x3D 시도)");
    d.begin(SSD1306_SWITCHCAPVCC, 0x3D);
  }
  d.clearDisplay(); d.display();

  leds(1, 1, 1); delay(300); leds(0, 0, 0);   // 자가 점검

#if USE_MQTT
  WiFi.mode(WIFI_STA); WiFi.setSleep(false);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setKeepAlive(30);
  mqtt.setBufferSize(384);
  tPub = millis();
#endif
  tLast = millis();
}

/* ---------------- loop ---------------- */
void loop() {
  uint32_t now = millis();
  uint32_t dt = now - tLast; tLast = now;
  if (dt > 200) dt = 200;                 // 화면 갱신 등으로 인한 dt 튐 보정

  /* --- 입력 --- */
  seat = (digitalRead(PIN_IR_SEAT) == LOW);
  mvDesk = readMv(PIN_LDR_DESK);

  if (mvDesk > LIGHT_DARK_MV)   isDark = true;
  if (mvDesk < LIGHT_BRIGHT_MV) isDark = false;

  // 체류 타이머: 이탈 지속시간 / 착석 지속시간
  if (seat) { tAwaySince = 0; if (!tSeatSince) tSeatSince = now; }
  else      { tSeatSince = 0; if (!tAwaySince) tAwaySince = now; }
  // 조도 지속시간
  if (isDark) { tBrightSince = 0; if (!tDarkSince) tDarkSince = now; }
  else        { tDarkSince = 0;   if (!tBrightSince) tBrightSince = now; }

  const bool togglePressed = btnToggle.pressed();
  // 상태 전이 전의 상태로 종료 여부를 결정합니다.
  // 시작한 바로 그 클릭이 아래 종료 처리까지 실행되지 않게 합니다.
  const bool stopRequested = togglePressed && (st != IDLE);

  /* --- 상태 전이 --- */
  switch (st) {
    case IDLE:
      if (togglePressed) {
        st = STUDY; studyMs = 0; tSummary = 0;
        pLight = 0; pAway = 0;
        playNotes(PAT_START, 3);
        Serial.println("[START]");
      }
      break;

    case STUDY:
      studyMs += dt;
      if (!seat && now - tAwaySince > AWAY_MS) {
        st = PAUSE_AWAY; pAway++;
        playNotes(PAT_AWAY, 3);
        Serial.println("[PAUSE] away");
      } else if (isDark && now - tDarkSince > DARK_MS) {
        st = PAUSE_LIGHT; pLight++;
        playNotes(PAT_LIGHT, 1);
        Serial.println("[PAUSE] light");
      }
      break;

    case PAUSE_AWAY:
      if (seat && now - tSeatSince > RETURN_MS) { st = STUDY; playNotes(PAT_RESUME, 1); Serial.println("[RESUME] seat"); }
      break;

    case PAUSE_LIGHT:
      if (!isDark && now - tBrightSince > BRIGHT_MS) { st = STUDY; playNotes(PAT_RESUME, 1); Serial.println("[RESUME] light"); }
      break;
  }

  /* --- 종료 --- */
  if (stopRequested) {
    todayMs += studyMs;
    sessions++;
    playNotes(PAT_END, 5);
#if USE_MQTT
    mqttEvent(studyMs / 1000, pLight, pAway);
#endif
    Serial.printf("[END] %lus  L:%u A:%u  today=%lus\n",
                  (unsigned long)(studyMs / 1000), pLight, pAway, (unsigned long)(todayMs / 1000));
    st = IDLE;
    tSummary = now;                       // 요약 화면 4초
    tAwaySince = tSeatSince = tDarkSince = tBrightSince = 0;
  }
  if (tSummary && now - tSummary > SUMMARY_MS) { tSummary = 0; studyMs = 0; }

  /* --- 출력 --- */
  switch (st) {
    case STUDY:       leds(1, 0, 0); break;
    case PAUSE_LIGHT: leds(0, 1, 0); break;
    case PAUSE_AWAY:  leds(0, 0, 1); break;
    default:          leds(0, 0, 0); break;
  }

  static uint32_t tDraw = 0;
  if (now - tDraw > 200) { tDraw = now; draw(now); }
  buzzTick();

#if USE_MQTT
  mqttEnsure(now);
  if (mqtt.connected()) mqtt.loop();
  mqttPublish(false);
#endif

  static uint32_t tLog = 0;
  if (now - tLog > 1000) {
    tLog = now;
    Serial.printf("st=%s seat=%d dark=%d mV=%d study=%lus\n",
                  stateStr(), seat, isDark, mvDesk, (unsigned long)(studyMs / 1000));
  }
}
