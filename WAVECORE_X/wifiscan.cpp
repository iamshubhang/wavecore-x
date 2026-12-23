
#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include "wifiscan.h"
#include "scannerutils.h"
#include "setting.h"

extern U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2;

#define BTN_PIN_UP 26
#define BTN_PIN_DOWN 33
#define BTN_PIN_SELECT 32
#define BTN_PIN_BACK 14

int currentIndex = 0;
int listStartIndex = 0;
bool isDetailView = false;
unsigned long scan_StartTime = 0;
uint32_t scanTimeout = 10000;
bool isScanComplete = false;
static bool scanExited = false;
static bool resultsCaptured = false;
static bool upWasDown = false;
static bool downWasDown = false;
static bool selectWasDown = false;
static bool backWasDown = false;

unsigned long lastButtonPress = 0;
unsigned long debounceTime = 180;

static void finishWifiScan() {
  if (resultsCaptured) return;
  const int scanResult = WiFi.scanComplete();
  if (scanResult >= 0) scannerRecordWiFiResults();
  scannerFinalizeSession();
  resultsCaptured = true;
  isScanComplete = true;
}

void wifiscanSetup() {
  Serial.begin(115200);
  u8g2.setFont(u8g2_font_6x10_tr);
  currentIndex = 0;
  listStartIndex = 0;
  isDetailView = false;
  scanExited = false;
  resultsCaptured = false;
  isScanComplete = false;
  lastButtonPress = 0;
  scanTimeout = settingDefaultScanDurationMs();

  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  WiFi.scanDelete();

  pinMode(BTN_PIN_UP, INPUT_PULLUP);
  pinMode(BTN_PIN_DOWN, INPUT_PULLUP);
  pinMode(BTN_PIN_SELECT, INPUT_PULLUP);
  pinMode(BTN_PIN_BACK, INPUT_PULLUP);
  upWasDown = (digitalRead(BTN_PIN_UP) == LOW);
  downWasDown = (digitalRead(BTN_PIN_DOWN) == LOW);
  selectWasDown = (digitalRead(BTN_PIN_SELECT) == LOW);
  backWasDown = (digitalRead(BTN_PIN_BACK) == LOW);

  scannerBeginSession(SCANNER_KIND_WIFI);
  scan_StartTime = millis();
  WiFi.scanNetworks(true, true); // Asynchronous scan; UI and Back remain responsive.

  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x10_tr);
  u8g2.drawStr(0, 12, "Scanning Wi-Fi...");
  u8g2.setFont(u8g2_font_4x6_tr);
  u8g2.drawStr(0, 63, "LEFT: BACK / CANCEL");
  u8g2.sendBuffer();
}

bool wifiscanLoop() {
  const unsigned long currentMillis = millis();
  const bool up = digitalRead(BTN_PIN_UP) == LOW;
  const bool down = digitalRead(BTN_PIN_DOWN) == LOW;
  const bool select = digitalRead(BTN_PIN_SELECT) == LOW;
  const bool back = digitalRead(BTN_PIN_BACK) == LOW;
  const bool upPressed = up && !upWasDown;
  const bool downPressed = down && !downWasDown;
  const bool selectPressed = select && !selectWasDown;
  const bool backPressed = back && !backWasDown;
  upWasDown = up;
  downWasDown = down;
  selectWasDown = select;
  backWasDown = back;
  settingServiceDisplayTimeout(upPressed || downPressed || selectPressed || backPressed);

  if (!isScanComplete) {
    const int scanState = WiFi.scanComplete();
    if (scanState >= 0 || scanState == -2) {
      finishWifiScan();
    } else if (currentMillis - scan_StartTime >= scanTimeout) {
      esp_wifi_scan_stop();
      finishWifiScan();
    }
  }

  const int networkCount = WiFi.scanComplete();
  if (currentMillis - lastButtonPress >= debounceTime) {
    if (backPressed) {
      if (isDetailView) {
        isDetailView = false;
      } else {
        if (!isScanComplete) {
          esp_wifi_scan_stop();
          finishWifiScan();
        }
        scanExited = true;
      }
      lastButtonPress = currentMillis;
    } else if (upPressed && !isDetailView && currentIndex > 0) {
      --currentIndex;
      if (currentIndex < listStartIndex) --listStartIndex;
      lastButtonPress = currentMillis;
    } else if (downPressed && !isDetailView && networkCount > 0 && currentIndex < networkCount - 1) {
      ++currentIndex;
      if (currentIndex >= listStartIndex + 5) ++listStartIndex;
      lastButtonPress = currentMillis;
    } else if (selectPressed && !isDetailView && networkCount > 0 && currentIndex < networkCount) {
      isDetailView = true;
      lastButtonPress = currentMillis;
    }
  }

  if (!isDetailView) {
    u8g2.clearBuffer();
    u8g2.setFont(u8g2_font_6x10_tr);
    if (!isScanComplete) {
      u8g2.drawStr(0, 12, "Scanning Wi-Fi...");
      char remaining[24];
      const uint32_t elapsed = currentMillis - scan_StartTime;
      const uint32_t seconds = elapsed >= scanTimeout ? 0 : (scanTimeout - elapsed + 999UL) / 1000UL;
      snprintf(remaining, sizeof(remaining), "Time left: %lu sec", (unsigned long)seconds);
      u8g2.setFont(u8g2_font_5x8_tr);
      u8g2.drawStr(0, 28, remaining);
      u8g2.setFont(u8g2_font_4x6_tr);
      u8g2.drawStr(0, 63, "LEFT: BACK / CANCEL");
    } else {
      char title[24];
      snprintf(title, sizeof(title), "Wi-Fi Networks: %d", networkCount > 0 ? networkCount : 0);
      u8g2.drawStr(0, 10, title);
      u8g2.setFont(u8g2_font_5x8_tr);
      if (networkCount <= 0) {
        u8g2.drawStr(0, 30, "No networks found");
      } else {
        for (int i = 0; i < 5; ++i) {
          const int index = i + listStartIndex;
          if (index >= networkCount) break;
          String networkName = WiFi.SSID(index);
          if (networkName.length() == 0) networkName = "<Hidden SSID>";
          if (networkName.length() > 11) networkName = networkName.substring(0, 10) + "~";
          char line[28];
          snprintf(line, sizeof(line), "%c%-11.11s %d dBm", index == currentIndex ? '>' : ' ', networkName.c_str(), WiFi.RSSI(index));
          u8g2.drawStr(0, 22 + i * 8, line);
        }
      }
      u8g2.setFont(u8g2_font_4x6_tr);
      u8g2.drawStr(0, 63, "UP/DN:MOVE SEL:DETAIL L:BACK");
    }
    u8g2.sendBuffer();
  } else if (networkCount > 0 && currentIndex < networkCount) {
    String networkName = WiFi.SSID(currentIndex);
    if (networkName.length() == 0) networkName = "<Hidden SSID>";
    String networkBSSID = WiFi.BSSIDstr(currentIndex);
    const int rssi = WiFi.RSSI(currentIndex);
    const int channel = WiFi.channel(currentIndex);

    u8g2.clearBuffer();
    u8g2.setFont(u8g2_font_6x10_tr);
    u8g2.drawStr(0, 10, "Network Details:");
    u8g2.setFont(u8g2_font_5x8_tr);
    char signal[22], ch[18];
    snprintf(signal, sizeof(signal), "RSSI: %d dBm", rssi);
    snprintf(ch, sizeof(ch), "Channel: %d", channel);
    u8g2.drawStr(0, 22, "SSID:");
    u8g2.drawUTF8(0, 32, networkName.c_str());
    u8g2.drawStr(0, 42, networkBSSID.c_str());
    u8g2.drawStr(0, 52, signal);
    u8g2.drawStr(80, 52, ch);
    u8g2.drawStr(0, 63, "LEFT: BACK TO LIST");
    u8g2.sendBuffer();
  }
  return scanExited;
}
