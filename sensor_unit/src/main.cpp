#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <Wire.h>
#include <BH1750.h>
#include "Seeed_Arduino_mmWave.h"

// XIAO ESP32C6의 HardwareSerial을 사용하여 통신 (보통 TX/RX 핀 사용)
HardwareSerial mmWaveSerial(0); 
SEEED_MR60BHA2 mmWave;

// BH1750 조도 센서 객체
BH1750 lightMeter;

// LCD 보드의 MAC 주소 (ESP-NOW 타겟) - AP MAC (STA MAC의 마지막 자리 + 1)
// CCMP Replay 에러 우회를 위해 수신기의 SoftAP MAC 주소를 사용합니다.
uint8_t lcdAddress[] = {0x98, 0x88, 0xE0, 0x6C, 0x00, 0x6D};
uint8_t currentChannel = 1; // 채널 호핑용 변수

// 전송할 데이터 구조체 정의 (패킷 구조)
typedef struct struct_message {
  float breath_rate;
  float heart_rate;
  float distance;
  float lux;
} struct_message;

struct_message myData;
esp_now_peer_info_t peerInfo;

// ESP-NOW 전송 완료 콜백 (전송 성공/실패 여부를 시리얼로 출력)
volatile bool lastSendSuccess = false;
volatile int failCount = 0;

void OnDataSent(const uint8_t *mac_addr, esp_now_send_status_t status) {
  if (status == ESP_NOW_SEND_SUCCESS) {
    lastSendSuccess = true;
    failCount = 0;
    // Serial.println("Delivery Success");
  } else {
    lastSendSuccess = false;
    failCount++;
    // Serial.println("Delivery Fail");
  }
}

void setup() {
  Serial.begin(115200);
  delay(2000);
  Serial.println("Sensor Unit (XIAO ESP32C6) Initialized.");

  // 1. ESP-NOW를 위해 Wi-Fi 모드 설정
  WiFi.mode(WIFI_STA);

  // 2. ESP-NOW 초기화
  if (esp_now_init() != ESP_OK) {
    Serial.println("Error initializing ESP-NOW");
    return;
  }

  // 3. 콜백 등록 및 상대방(LCD 보드) 등록
  esp_now_register_send_cb(OnDataSent);
  
  // 시작 채널 설정
  esp_wifi_set_channel(currentChannel, WIFI_SECOND_CHAN_NONE);
  
  memcpy(peerInfo.peer_addr, lcdAddress, 6);
  peerInfo.channel = currentChannel;  // 0대신 현재 채널을 명시적으로 지정
  peerInfo.encrypt = false;
  
  if (esp_now_add_peer(&peerInfo) != ESP_OK){
    Serial.println("Failed to add peer");
    return;
  }

  // 4. 센서 통신 초기화
  mmWaveSerial.begin(115200);
  mmWave.begin(&mmWaveSerial);
  
  // BH1750 센서 I2C 통신 시작 (XIAO ESP32C6 기본 SDA=D4(GPIO6), SCL=D5(GPIO7))
  Wire.begin();
  if (lightMeter.begin(BH1750::CONTINUOUS_HIGH_RES_MODE)) {
    Serial.println("BH1750 Light sensor Initialized.");
  } else {
    Serial.println("Error initializing BH1750");
  }
}

void loop() {
  if (mmWave.update(100)) {
    // 센서 데이터 읽기
    float breath_rate = 0, heart_rate = 0, distance = 0;
    
    mmWave.getBreathRate(breath_rate);
    mmWave.getHeartRate(heart_rate);
    mmWave.getDistance(distance);
    
    // 데이터 구조체에 담기
    myData.breath_rate = breath_rate;
    myData.heart_rate = heart_rate;
    myData.distance = distance;
    myData.lux = lightMeter.readLightLevel();

    // 시리얼에 로컬 확인용 출력
    Serial.printf("B: %.2f | H: %.2f | Dist: %.2f | Lux: %.1f\n", breath_rate, heart_rate, distance, myData.lux);
    
    // ESP-NOW를 통해 LCD 보드로 구조체 전송
    esp_err_t result = esp_now_send(lcdAddress, (uint8_t *) &myData, sizeof(myData));
    
    // 전송 실패 시 채널 호핑 (LCD 보드가 연결된 Wi-Fi 채널을 찾기 위함)
    if (failCount > 3) { // 3번 연속 배달 실패 시 다른 채널에서 찾기
      Serial.printf("Delivery failed, hopping channel... Current: %d\n", currentChannel);
      currentChannel++;
      if (currentChannel > 13) currentChannel = 1;
      
      // 채널 변경 적용
      esp_wifi_set_channel(currentChannel, WIFI_SECOND_CHAN_NONE);
      
      // 피어 정보 업데이트
      peerInfo.channel = currentChannel;
      esp_now_mod_peer(&peerInfo);
      
      failCount = 0; // 호핑 직후 카운트 리셋
    }
  }
  // 너무 빠른 패킷 전송(스팸)으로 인한 수신부(LCD)의 Wi-Fi 버퍼 고갈 방지용 딜레이
  delay(50);
}
