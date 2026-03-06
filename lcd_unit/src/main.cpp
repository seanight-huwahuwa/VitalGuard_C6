#include <Arduino.h>
#include <WiFi.h>
#include <WiFiManager.h>
#include <esp_now.h>
#include <LovyanGFX.hpp>
#include <WebServer.h>
#include <FastLED.h>

#define NUM_LEDS 1
#define LED_PIN 8 // ESP32-C6-LCD-1.47의 RGB LED 핀
CRGB leds[NUM_LEDS];

WebServer server(80);

// 웹 서버에서 호스팅할 HTML 문서 (스마트폰에 보일 화면)
const char* htmlPage = R"rawliteral(
<!DOCTYPE html>
<html lang="ko">
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0">
  <title>VitalGuard C6 Dashboard</title>
  <style>
    body { font-family: 'Segoe UI', sans-serif; background-color: #121212; color: #fff; text-align: center; margin: 0; padding: 20px; }
    h1 { color: #4CAF50; font-size: 24px; margin-bottom: 5px; }
    .subtitle { color: #888; font-size: 14px; margin-bottom: 25px; }
    .card { background-color: #1e1e1e; padding: 20px; margin: 15px auto; border-radius: 12px; box-shadow: 0 4px 8px rgba(0,0,0,0.3); max-width: 350px; }
    .value { font-size: 48px; font-weight: bold; margin: 5px 0; display: inline-block; }
    .unit { font-size: 20px; color: #aaa; margin-left: 5px; }
    .label { font-size: 16px; color: #bbb; }
    .heart { color: #f44336; }
    .breath { color: #00bcd4; }
    .distance { color: #ffeb3b; }
    .status { font-size: 14px; margin-top: 20px; padding: 10px; border-radius: 8px; }
    .status.ok { background-color: rgba(76, 175, 80, 0.2); color: #4CAF50; }
    .status.error { background-color: rgba(244, 67, 54, 0.2); color: #f44336; }
  </style>
</head>
<body>
  <h1>VitalGuard C6</h1>
  <div class="subtitle">실시간 건강 모니터링</div>
  
  <div class="card">
    <div class="label">심박수 (Heart Rate) <span class="heart">❤</span></div>
    <div class="value heart" id="bpm">--</div><span class="unit">BPM</span>
  </div>

  <div class="card">
    <div class="label">호흡수 (Breath Rate) <span>💨</span></div>
    <div class="value breath" id="rpm">--</div><span class="unit">RPM</span>
  </div>

  <div class="card">
    <div class="label">감지 거리 (Distance) <span>📍</span></div>
    <div class="value distance" id="dist">--</div><span class="unit">cm</span>
    <div style="margin-top: 10px; font-size: 14px; color: #888;">
      조도 (Light): <span id="lux" style="color: #fff; font-weight: bold;">--</span> Lux
    </div>
  </div>

  <div id="statusBox" class="status ok">데이터 수신 대기 중...</div>

  <script>
    function fetchData() {
      fetch('/api/data')
        .then(response => response.json())
        .then(data => {
          document.getElementById('bpm').innerText = data.bpm > 0 ? data.bpm : '--';
          document.getElementById('rpm').innerText = data.rpm > 0 ? data.rpm : '--';
          document.getElementById('dist').innerText = data.dist > 0 ? data.dist.toFixed(1) : '--';
          document.getElementById('lux').innerText = data.lux >= 0 ? data.lux.toFixed(0) : '--';
          
          let statusBox = document.getElementById('statusBox');
          if(data.status === "ok") {
            statusBox.className = "status ok";
            statusBox.innerText = "정상 수신 중 (마지막 업데이트: " + new Date().toLocaleTimeString() + ")";
          } else {
            statusBox.className = "status error";
            statusBox.innerText = "통신 신호 없음 (로컬 기기 확인 필요)";
          }
        })
        .catch(err => console.error(err));
    }
    // 1초마다 데이터 갱신
    setInterval(fetchData, 1000);
    fetchData();
  </script>
</body>
</html>
)rawliteral";

// ESP32-C6 LCD 전용 LovyanGFX 커스텀 설정 클래스 선언
class LGFX : public lgfx::LGFX_Device
{
  lgfx::Panel_ST7789 _panel_instance;
  lgfx::Bus_SPI      _bus_instance;
  lgfx::Light_PWM    _light_instance;

public:
  LGFX(void)
  {
    {
      auto cfg = _bus_instance.config();
      cfg.spi_host = SPI2_HOST;
      cfg.spi_mode = 0;
      cfg.freq_write = 40000000;
      cfg.freq_read  = 16000000;
      cfg.spi_3wire  = true;
      cfg.use_lock   = true;
      cfg.dma_channel = SPI_DMA_CH_AUTO;
      cfg.pin_sclk = 7;
      cfg.pin_mosi = 6;
      cfg.pin_miso = -1;
      cfg.pin_dc   = 15;
      _bus_instance.config(cfg);
      _panel_instance.setBus(&_bus_instance);
    }
    {
      auto cfg = _panel_instance.config();
      cfg.pin_cs           = 14;
      cfg.pin_rst          = 21;
      cfg.pin_busy         = -1;
      cfg.panel_width      = 172;
      cfg.panel_height     = 320;
      cfg.offset_x         = 34; // ST7789 1.47인치 오프셋 보정
      cfg.offset_y         = 0;
      cfg.offset_rotation  = 0;
      cfg.dummy_read_pixel = 8;
      cfg.dummy_read_bits  = 1;
      cfg.readable         = true;
      cfg.invert           = true;
      cfg.rgb_order        = false;
      cfg.dlen_16bit       = false;
      cfg.bus_shared       = true;
      _panel_instance.config(cfg);
    }
    {
      auto cfg = _light_instance.config();
      cfg.pin_bl = 22;
      cfg.invert = false;
      cfg.freq   = 44100;
      cfg.pwm_channel = 7;
      _light_instance.config(cfg);
      _panel_instance.setLight(&_light_instance);
    }
    setPanel(&_panel_instance);
  }
};

LGFX lcd;

// 센서 보드와 동일한 구조체 정의
typedef struct struct_message {
  float breath_rate;
  float heart_rate;
  float distance;
  float lux;
} struct_message;

struct_message incomingData;
unsigned long lastRecvTime = 0;
bool newDataReceived = false;
bool firstDisplay = true;

// 유효한 측정값을 일정 시간 유지하기 위한 변수
float lastValidHR = 0;
float lastValidBR = 0;
float lastValidDist = 0;
float lastValidLux = 0;
unsigned long lastValidHRTime = 0;
unsigned long lastValidBRTime = 0;
unsigned long lastValidDistTime = 0;
unsigned long lastValidLuxTime = 0;

// LCD 화면 업데이트 함수
void updateDisplay() {
  if (firstDisplay) {
    // 첫 데이터 수신 시 "Waiting for Data..." 잔상을 지우기 위해 화면 중간 영역 초기화
    lcd.fillRect(0, 30, 172, 240, TFT_BLACK);
    firstDisplay = false;
  }

  // 0보다 큰 유효한 값이 들어오면 캐시(저장)해 둡니다.
  if (incomingData.heart_rate > 0) {
    lastValidHR = incomingData.heart_rate;
    lastValidHRTime = millis();
  }
  if (incomingData.breath_rate > 0) {
    lastValidBR = incomingData.breath_rate;
    lastValidBRTime = millis();
  }
  if (incomingData.distance > 0) {
    lastValidDist = incomingData.distance;
    lastValidDistTime = millis();
  }
  if (incomingData.lux >= 0) { // 조도는 0도 유효한 값이지만 초기화 구분을 위해
    // 조도 값은 너무 자주 변경되지 않도록 2초(2000ms)에 한 번씩만 갱신 및 밝기 적용
    if (millis() - lastValidLuxTime > 2000 || lastValidLux == 0) {
      lastValidLux = incomingData.lux;
      lastValidLuxTime = millis();
      
      // 조도 값(Lux)에 따라 LCD 백라이트 자동 조절
      int targetBrightness;
      if (lastValidLux <= 5) {
        // 완전 취침 시: 5 이하일 경우 수면에 방해되지 않도록 매우 은은한 밝기 적용
        targetBrightness = 5; 
      } else if (lastValidLux <= 50) {
        // 어스름한 상황 (15~50 Lux): 어느 정도 선명하게 보이도록 최소 밝기를 보장
        targetBrightness = map((int)lastValidLux, 5, 50, 40, 100);
      } else {
        // 일상적인 실내 밝기 (50 Lux 이상): 빠르게 밝아지도록 설정 (Max 255)
        targetBrightness = map((int)lastValidLux, 50, 200, 100, 255);
      }
      
      targetBrightness = constrain(targetBrightness, 5, 255);
      lcd.setBrightness(targetBrightness);
      
      // LCD 뒷면 RGB LED 밝기 자동 조절 (소등 시 LED도 끄기)
      int ledBrightness;
      if (lastValidLux <= 5) {
        ledBrightness = 0; // 취침 시 LED 완전 소등
      } else if (lastValidLux <= 50) {
        ledBrightness = map((int)lastValidLux, 5, 50, 10, 50); // 어스름할 때 은은하게
      } else {
        ledBrightness = map((int)lastValidLux, 50, 500, 50, 255); // 밝을 때 더 밝게
      }
      
      ledBrightness = constrain(ledBrightness, 0, 255);
      FastLED.setBrightness(ledBrightness);
      
      // LED 색상도 조도에 따라 부드러운 분위기로 변경 (선택 사항)
      // 예: 어두울 때는 눈이 편안한 파란빛/보라빛, 밝을 때는 원래의 핑크/주황빛
      if (lastValidLux > 5) {
          if (lastValidLux <= 50) {
              leds[0] = CRGB::DarkBlue; // 어수름할 때
          } else {
              leds[0] = CRGB::HotPink; // 밝을 때 기본 핑크색 유지
          }
      } else {
          leds[0] = CRGB::Black; // 꺼짐
      }
      FastLED.show();
    }
  }

  // 화면 깜빡임 없이 깔끔하게 이전 글자를 덮어쓰기 위해 고정 너비 패딩 활성화
  lcd.setTextPadding(172);

  // 심박수 렌더링
  lcd.setTextColor(TFT_RED, TFT_BLACK); 
  lcd.drawCenterString("BPM", 86, 40, &fonts::Font4);
  
  // 마지막 유효한 측정 시간이 5초 이내라면 이전 데이터를 계속 표시하고, 아니면 -- 처리합니다.
  String hrStr = "--";
  if (lastValidHR > 0 && (millis() - lastValidHRTime < 5000) && (millis() - lastRecvTime < 3000)) {
    hrStr = String((int)lastValidHR);
  }
  lcd.drawCenterString(hrStr.c_str(), 86, 70, &fonts::Font7);

  // 호흡수 렌더링
  lcd.setTextColor(TFT_CYAN, TFT_BLACK);
  lcd.drawCenterString("RPM", 86, 140, &fonts::Font4);
  
  String brStr = "--";
  if (lastValidBR > 0 && (millis() - lastValidBRTime < 5000) && (millis() - lastRecvTime < 3000)) {
    brStr = String((int)lastValidBR);
  }
  lcd.drawCenterString(brStr.c_str(), 86, 170, &fonts::Font7);

  // 거리 및 조도 표시 (타 데이터와 동일하게 유효값 5초 유지. 3초 경과시 No Signal)
  if (millis() - lastRecvTime > 3000 && lastRecvTime != 0) {
    lcd.setTextColor(TFT_DARKGRAY, TFT_BLACK);
    lcd.drawCenterString("No Signal", 86, 250, &fonts::Font4);
    lcd.drawCenterString("", 86, 275, &fonts::Font2); // 빈 문자로 패딩 영역을 지움
  } else {
    lcd.setTextColor(TFT_YELLOW, TFT_BLACK);
    String distStr = "Dist: -- cm";
    if (lastValidDist > 0 && (millis() - lastValidDistTime < 5000)) {
      distStr = "Dist: " + String(lastValidDist, 1) + " cm";
    }
    lcd.drawCenterString(distStr.c_str(), 86, 250, &fonts::Font4);
    
    // 거리 정보 밑에 조도(Lux) 정보 표시
    lcd.setTextColor(TFT_GREENYELLOW, TFT_BLACK);
    String luxStr = "Lux: --";
    if (millis() - lastValidLuxTime < 5000) {
      luxStr = "Lux: " + String((int)lastValidLux);
    }
    lcd.drawCenterString(luxStr.c_str(), 86, 275, &fonts::Font2);
  }
  
  // IP 주소를 하단에 지속적으로 표시 (잔상 방지)
  lcd.setTextColor(TFT_SKYBLUE, TFT_BLACK);
  String ipStr = (WiFi.status() == WL_CONNECTED) ? WiFi.localIP().toString() : "Wi-Fi Disconnected";
  lcd.drawCenterString(ipStr.c_str(), 86, 300, &fonts::Font2);
  
  // 패딩 비활성화
  lcd.setTextPadding(0);
}

// ESP-NOW 데이터 수신 콜백 함수
void OnDataRecv(const esp_now_recv_info *recv_info, const uint8_t *incomingDataPtr, int len) {
  memcpy(&incomingData, incomingDataPtr, sizeof(incomingData));
  lastRecvTime = millis();
  newDataReceived = true;
}

// 웹 서버 라우팅 핸들러
void handleRoot() {
  server.send(200, "text/html", htmlPage);
}

void handleData() {
  unsigned long now = millis();
  bool isConnected = (now - lastRecvTime <= 3000 && lastRecvTime != 0);
  
  float outBpm = (lastValidHR > 0 && (now - lastValidHRTime < 5000) && isConnected) ? lastValidHR : 0;
  float outRpm = (lastValidBR > 0 && (now - lastValidBRTime < 5000) && isConnected) ? lastValidBR : 0;
  float outDist = (lastValidDist > 0 && (now - lastValidDistTime < 5000) && isConnected) ? lastValidDist : 0;
  float outLux = (lastValidLux >= 0 && (now - lastValidLuxTime < 5000) && isConnected) ? lastValidLux : -1;

  String json = "{";
  json += "\"bpm\":" + String((int)outBpm) + ",";
  json += "\"rpm\":" + String((int)outRpm) + ",";
  json += "\"dist\":" + String(outDist, 1) + ",";
  json += "\"lux\":" + String(outLux, 0) + ",";
  json += "\"status\":\"" + String(isConnected ? "ok" : "offline") + "\"";
  json += "}";
  
  server.send(200, "application/json", json);
}

void setup() {
  Serial.begin(115200);
  delay(1000);
  
  // RGB LED 초기화
  FastLED.addLeds<WS2812, LED_PIN, GRB>(leds, NUM_LEDS);
  FastLED.setBrightness(50); // 초기 밝기 설정
  leds[0] = CRGB::Black; // 시작 시 끄기 (또는 원하는 색상)
  FastLED.show();
  
  // LCD 초기화
  lcd.init();
  lcd.setRotation(0); 
  lcd.fillScreen(TFT_BLACK);
  
  // 초기 텍스트 출력
  lcd.setTextColor(TFT_WHITE, TFT_BLACK);
  lcd.drawCenterString("VitalGuard C6", 86, 10, &fonts::Font4);
  lcd.drawCenterString("Waiting for Data...", 86, 150, &fonts::Font2);
  
  // IP 주소 표시 여백 (추후 할당 시 덮어쓰기 위해)
  lcd.setTextColor(TFT_SKYBLUE, TFT_BLACK);
  lcd.drawCenterString("Connecting Wi-Fi... ", 86, 300, &fonts::Font2);

  // WiFi 연결 이벤트 리스너 등록
  WiFi.onEvent([](WiFiEvent_t event, WiFiEventInfo_t info) {
    if (event == ARDUINO_EVENT_WIFI_STA_GOT_IP) {
      Serial.printf("[WiFi] Got IP: %s\n", IPAddress(info.got_ip.ip_info.ip.addr).toString().c_str());
    } else if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
      Serial.printf("[WiFi] Disconnected. Reason: %d\n", info.wifi_sta_disconnected.reason);
    }
  });

  // WiFiManager 초기화
  WiFiManager wm;
  //wm.resetSettings(); // 디버깅용: 저장된 WiFi 기억 지우기 (테스트 후 다시 주석 처리할 것)
  
  // Captive Portal이 열렸을 때 화면에 안내 문구 출력
  wm.setAPCallback([](WiFiManager *myWiFiManager) {
    lcd.fillRect(0, 290, 172, 30, TFT_BLACK);
    lcd.setTextColor(TFT_YELLOW, TFT_BLACK);
    lcd.drawCenterString("AP: " + myWiFiManager->getConfigPortalSSID(), 86, 290, &fonts::Font2);
    lcd.drawCenterString("192.168.4.1", 86, 310, &fonts::Font2);
  });
  
  // WiFi가 없더라도 3분 후 무조건 빠져나가게 해서 ESP-NOW가 작동하게 함
  wm.setConfigPortalTimeout(180); 

  // 기존 설정이 없으면 "VitalGuard_Setup" AP 생성
  bool res = wm.autoConnect("VitalGuard_Setup");

  String ipStr;
  if (!res) {
    ipStr = "Wi-Fi: Timeout/Fail";
    Serial.println("\nFailed to connect or hit timeout. The code will continue.");
  } else {
    ipStr = WiFi.localIP().toString();
    Serial.println("\nConnected to Wi-Fi. IP: " + ipStr);
    int wifiChannel = WiFi.channel();
    Serial.printf("Connected to Channel: %d\n", wifiChannel);
  }

  // CCMP replay 방지: AP_STA 모드로 변경하여 SoftAP MAC으로 패킷을 수신하도록 함
  WiFi.mode(WIFI_AP_STA);
  WiFi.setSleep(false); // ESP-NOW 동시 사용 시 발생하는 CCMP replay 에러 및 패킷 드랍 방지

  if (WiFi.status() == WL_CONNECTED) {
    // STA가 붙은 채널과 동일하게 SoftAP를 구동해 채널을 강제 고정 (1번 매개변수는 무시, 숨김 옵션 등 사용 가능)
    // WiFiManager로 인해 SoftAP가 닫혀있으므로 다시 열어줘야 ESP-NOW 데이터 수신이 원활함
    WiFi.softAP("VitalGuard_Hidden", NULL, WiFi.channel(), 1); 
  }

  // ESP-NOW 패킷 수신을 위한 SoftAP의 MAC 주소 확인 (STA MAC의 마지막 자리 + 1)
  Serial.print("STA MAC: "); Serial.println(WiFi.macAddress());
  Serial.print("SoftAP MAC (This is for ESP-NOW): "); Serial.println(WiFi.softAPmacAddress());

  // 기존 Connecting 텍스트 잔상을 지우기 위해 해당 영역을 검은색으로 칠함
  lcd.fillRect(0, 290, 172, 30, TFT_BLACK);
  lcd.setTextColor(TFT_SKYBLUE, TFT_BLACK);
  lcd.drawCenterString(ipStr.c_str(), 86, 300, &fonts::Font2);

  // WiFi가 안 붙었어도 무조건 ESP-NOW는 실행되게 합니다.
  if (esp_now_init() != ESP_OK) {
    Serial.println("Error initializing ESP-NOW");
    lcd.fillScreen(TFT_RED);
    lcd.drawCenterString("ESP-NOW Error!", 86, 150, &fonts::Font4);
    return;
  }
  esp_now_register_recv_cb(OnDataRecv);

  // 웹 서버 라우트 등록 및 시작
  server.on("/", handleRoot);
  server.on("/api/data", handleData);
  server.begin();
  Serial.println("HTTP server started");
}

void loop() {
  // 웹 서버 클라이언트 요청 처리
  server.handleClient();

  // 1. 새로운 데이터가 도착했거나, 특정 시간 (3초/5초)이 경과했다면 화면을 갱신합니다.
  static unsigned long lastUptime = 0;
  
  if (newDataReceived) {
    updateDisplay();
    newDataReceived = false;
    lastUptime = millis();
  } 
  // 새 데이터가 안오더라도 1초에 한 번씩 화면을 갱신하여 
  // 'No Signal'이나 '--' 처리가 자연스럽게 되도록 합니다.
  else if (millis() - lastUptime > 1000) {
    updateDisplay();
    lastUptime = millis();
  }
  
  delay(10); 
}
