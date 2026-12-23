#include <Arduino.h>
#include <EEPROM.h>
#include <Preferences.h>
#include <stdio.h>
#include <U8g2lib.h>
#include "setting.h"

extern U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2;
uint8_t oledBrightness = 100;

#define BUTTON_UP 26
#define BUTTON_DOWN 33
#define BUTTON_SELECT 32
#define BUTTON_BACK 14
#define EEPROM_ADDRESS_BRIGHTNESS 1

namespace {
static const uint8_t OPTION_COUNT = 8;
static uint8_t selectedOption = 0;
static bool backRequested = false;
static uint8_t displayTimeoutIndex = 1; // 30 seconds
static uint8_t scanDurationIndex = 0;   // 10 seconds
static uint8_t refreshIndex = 1;        // 500 ms
static uint8_t maxDevicesIndex = 3;     // 64 devices
static bool historyEnabled = true;
static bool restoringDefaults = false;
static bool restoreChoice = false;
static bool upWasDown = false;
static bool downWasDown = false;
static bool selectWasDown = false;
static bool backWasDown = false;
static uint32_t lastButtonAt = 0;
static uint32_t lastDisplayActivityAt = 0;
static bool displaySleeping = false;

static const uint32_t DISPLAY_TIMEOUTS[] = {0UL, 30000UL, 60000UL, 120000UL};
static const uint16_t SCAN_DURATIONS[] = {10, 30, 60, 120};
static const uint16_t REFRESH_INTERVALS[] = {250, 500, 1000, 2000};
static const uint8_t DEVICE_LIMITS[] = {16, 32, 48, 64};

static void saveSettings() {
  Preferences prefs;
  if (!prefs.begin("wavecfg", false)) return;
  prefs.putUChar("timeout", displayTimeoutIndex);
  prefs.putUChar("duration", scanDurationIndex);
  prefs.putUChar("refresh", refreshIndex);
  prefs.putUChar("maxdev", maxDevicesIndex);
  prefs.putBool("history", historyEnabled);
  prefs.end();
}

static void loadSettings() {
  Preferences prefs;
  if (!prefs.begin("wavecfg", true)) return;
  displayTimeoutIndex = prefs.getUChar("timeout", 1);
  scanDurationIndex = prefs.getUChar("duration", 0);
  refreshIndex = prefs.getUChar("refresh", 1);
  maxDevicesIndex = prefs.getUChar("maxdev", 3);
  historyEnabled = prefs.getBool("history", true);
  prefs.end();
  if (displayTimeoutIndex >= 4) displayTimeoutIndex = 1;
  if (scanDurationIndex >= 4) scanDurationIndex = 0;
  if (refreshIndex >= 4) refreshIndex = 1;
  if (maxDevicesIndex >= 4) maxDevicesIndex = 3;
}

static void defaults() {
  displayTimeoutIndex = 1;
  scanDurationIndex = 0;
  refreshIndex = 1;
  maxDevicesIndex = 3;
  historyEnabled = true;
  oledBrightness = 100;
  u8g2.setContrast(oledBrightness);
  EEPROM.write(EEPROM_ADDRESS_BRIGHTNESS, oledBrightness);
  EEPROM.commit();
  saveSettings();
}

static void drawMenu() {
  const char *values[OPTION_COUNT] = {
    "", "", "", "", "", "", "", ""
  };
  char brightnessText[18], timeoutText[18], durationText[18], refreshText[18], maxText[18], historyText[18];
  snprintf(brightnessText, sizeof(brightnessText), "%u%%", (unsigned)map(oledBrightness, 0, 255, 0, 100));
  const uint32_t timeout = DISPLAY_TIMEOUTS[displayTimeoutIndex];
  if (timeout == 0) snprintf(timeoutText, sizeof(timeoutText), "Off");
  else snprintf(timeoutText, sizeof(timeoutText), "%lu sec", (unsigned long)(timeout / 1000UL));
  snprintf(durationText, sizeof(durationText), "%u sec", SCAN_DURATIONS[scanDurationIndex]);
  snprintf(refreshText, sizeof(refreshText), "%u ms", REFRESH_INTERVALS[refreshIndex]);
  snprintf(maxText, sizeof(maxText), "%u", DEVICE_LIMITS[maxDevicesIndex]);
  snprintf(historyText, sizeof(historyText), "%s", historyEnabled ? "ON" : "OFF");
  values[0] = brightnessText;
  values[1] = timeoutText;
  values[2] = durationText;
  values[3] = refreshText;
  values[4] = maxText;
  values[5] = historyText;

  static const char *const labels[OPTION_COUNT] = {
    "OLED Brightness", "Display Timeout", "Default Scan", "Refresh Interval",
    "Device List Limit", "Scan History", "Restore Defaults", "Back"
  };
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x10_tf);
  u8g2.drawStr(0, 9, restoringDefaults ? "RESTORE DEFAULTS?" : "WAVECORE X SETTINGS");
  u8g2.drawHLine(0, 12, 128);
  if (restoringDefaults) {
    u8g2.drawStr(0, 30, restoreChoice ? "> YES       NO" : "  YES     > NO");
    u8g2.setFont(u8g2_font_5x8_tr);
    u8g2.drawStr(0, 48, "UP/DOWN: Choose");
    u8g2.setFont(u8g2_font_4x6_tr);
    u8g2.drawStr(0, 63, "UP/DN CHOOSE  SEL:APPLY  L:CANCEL");
  } else {
    uint8_t first = selectedOption >= 5 ? selectedOption - 4 : 0;
    u8g2.setFont(u8g2_font_5x8_tr);
    for (uint8_t row = 0; row < 5 && first + row < OPTION_COUNT; ++row) {
      const uint8_t index = first + row;
      const uint8_t y = 22 + row * 8;
      if (index == selectedOption) {
        u8g2.drawBox(0, y - 6, 128, 8);
        u8g2.setDrawColor(0);
      }
      char line[30];
      snprintf(line, sizeof(line), "%-17.17s %s", labels[index], values[index]);
      u8g2.drawStr(1, y, line);
      if (index == selectedOption) u8g2.setDrawColor(1);
    }
    u8g2.setFont(u8g2_font_4x6_tr);
    u8g2.drawStr(0, 63, "UP/DN MOVE  SEL:CHANGE  L:BACK");
  }
  u8g2.sendBuffer();
}

static void changeSelectedValue() {
  switch (selectedOption) {
    case 0: {
      uint8_t percent = (uint8_t)map(oledBrightness, 0, 255, 0, 100);
      percent = (percent >= 100) ? 0 : (uint8_t)(percent + 10);
      oledBrightness = (uint8_t)map(percent, 0, 100, 0, 255);
      u8g2.setContrast(oledBrightness);
      EEPROM.write(EEPROM_ADDRESS_BRIGHTNESS, oledBrightness);
      EEPROM.commit();
      break;
    }
    case 1: displayTimeoutIndex = (displayTimeoutIndex + 1) % 4; saveSettings(); break;
    case 2: scanDurationIndex = (scanDurationIndex + 1) % 4; saveSettings(); break;
    case 3: refreshIndex = (refreshIndex + 1) % 4; saveSettings(); break;
    case 4: maxDevicesIndex = (maxDevicesIndex + 1) % 4; saveSettings(); break;
    case 5: historyEnabled = !historyEnabled; saveSettings(); break;
    case 6: restoringDefaults = true; restoreChoice = false; break;
    case 7: backRequested = true; break;
    default: break;
  }
}
} // namespace

void settingSetup() {
  selectedOption = 0;
  backRequested = false;
  restoringDefaults = false;
  Serial.begin(115200);
  EEPROM.begin(512);
  oledBrightness = EEPROM.read(EEPROM_ADDRESS_BRIGHTNESS);
  if (oledBrightness == 255) oledBrightness = 100;
  u8g2.setContrast(oledBrightness);
  loadSettings();
  pinMode(BUTTON_UP, INPUT_PULLUP);
  pinMode(BUTTON_DOWN, INPUT_PULLUP);
  pinMode(BUTTON_SELECT, INPUT_PULLUP);
  pinMode(BUTTON_BACK, INPUT_PULLUP);
  upWasDown = (digitalRead(BUTTON_UP) == LOW);
  downWasDown = (digitalRead(BUTTON_DOWN) == LOW);
  selectWasDown = (digitalRead(BUTTON_SELECT) == LOW);
  backWasDown = (digitalRead(BUTTON_BACK) == LOW);
  lastButtonAt = millis();
  lastDisplayActivityAt = millis();
}

void settingLoop() {
  const uint32_t now = millis();
  const bool upDown = digitalRead(BUTTON_UP) == LOW;
  const bool downDown = digitalRead(BUTTON_DOWN) == LOW;
  const bool selectDown = digitalRead(BUTTON_SELECT) == LOW;
  const bool backDown = digitalRead(BUTTON_BACK) == LOW;
  const bool upPressed = upDown && !upWasDown;
  const bool downPressed = downDown && !downWasDown;
  const bool selectPressed = selectDown && !selectWasDown;
  const bool backPressed = backDown && !backWasDown;
  if (upPressed || downPressed || selectPressed || backPressed) settingServiceDisplayTimeout(true);
  if ((upPressed || downPressed || selectPressed || backPressed) && now - lastButtonAt >= 120) {
    if (backPressed) {
      if (restoringDefaults) restoringDefaults = false;
      else backRequested = true;
    } else if (restoringDefaults) {
      if (upPressed || downPressed) restoreChoice = !restoreChoice;
      if (selectPressed) {
        if (restoreChoice) defaults();
        restoringDefaults = false;
      }
    } else {
      if (upPressed && selectedOption > 0) --selectedOption;
      else if (downPressed && selectedOption + 1 < OPTION_COUNT) ++selectedOption;
      if (selectPressed) changeSelectedValue();
    }
    lastButtonAt = now;
  }
  if (upPressed || downPressed || selectPressed) lastButtonAt = now;
  upWasDown = upDown;
  downWasDown = downDown;
  selectWasDown = selectDown;
  backWasDown = backDown;
  drawMenu();
  settingServiceDisplayTimeout(false);
}

bool settingBackRequested() {
  const bool requested = backRequested;
  backRequested = false;
  return requested;
}

uint32_t settingDisplayTimeoutMs() { return DISPLAY_TIMEOUTS[displayTimeoutIndex]; }
uint32_t settingDefaultScanDurationMs() { return (uint32_t)SCAN_DURATIONS[scanDurationIndex] * 1000UL; }
uint32_t settingScanRefreshIntervalMs() { return REFRESH_INTERVALS[refreshIndex]; }
uint8_t settingMaxDeviceListSize() { return DEVICE_LIMITS[maxDevicesIndex]; }
bool settingHistoryEnabled() { return historyEnabled; }

void settingServiceDisplayTimeout(bool userActivity) {
  if (userActivity) {
    lastDisplayActivityAt = millis();
    if (displaySleeping) {
      u8g2.setPowerSave(0);
      displaySleeping = false;
    }
    return;
  }
  const uint32_t timeout = settingDisplayTimeoutMs();
  if (timeout && !displaySleeping && millis() - lastDisplayActivityAt >= timeout) {
    u8g2.setPowerSave(1);
    displaySleeping = true;
  }
}
