#include <Arduino.h>
#include "blescan.h"
#include "scannerutils.h"
#include "setting.h"

extern U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2;

#define BUTTON_PIN_UP 26
#define BUTTON_PIN_DOWN 33
#define BUTTON_PIN_SELECT 32
#define BUTTON_PIN_BACK 14

static BLEScan *scan = nullptr;
static BLEScanResults results;
static int selectedIndex = 0;
static int displayStartIndex = 0;
static bool showDetails = false;
static uint32_t scanStartTime = 0;
static uint32_t scanDurationMs = 10000;
static volatile bool scanComplete = false;
static bool scanStarted = false;
static bool scanExited = false;
static bool scanResultsRecorded = false;
static bool previousUp = false;
static bool previousDown = false;
static bool previousSelect = false;
static bool previousBack = false;
static uint32_t lastButtonAt = 0;
static const uint32_t debounceMs = 180;

static void onBleScanComplete(BLEScanResults) {
  // Do not allocate/copy device objects in the BLE GAP callback context.
  scanComplete = true;
}

static int uniqueDeviceCount() {
  return results.getCount(); // Core 2.0.11 stores one result per BLE address.
}

static BLEAdvertisedDevice getUniqueDevice(int requestedIndex) {
  return results.getDevice(requestedIndex);
}

static String advertisedName(BLEAdvertisedDevice &device) {
  String name = scannerGetBleDeviceName(device);
  name.trim();
  if (name.length() == 0) return String("Name not broadcast");
  return name;
}

static void recordBleResults() {
  if (scanResultsRecorded) return;
  if (scan) results = scan->getResults();
  else results = BLEScanResults();
  scannerRecordBleResults(results);
  scannerFinalizeSession();
  scanResultsRecorded = true;
}

void blescanSetup() {
  selectedIndex = 0;
  displayStartIndex = 0;
  showDetails = false;
  scanComplete = false;
  scanStarted = false;
  scanExited = false;
  scanResultsRecorded = false;
  lastButtonAt = 0;
  scanStartTime = millis();
  scanDurationMs = settingDefaultScanDurationMs();

  scannerEnsureBleInitialized();
  scan = BLEDevice::getScan();
  if (scan) {
    scan->stop();
    scan->clearResults();
    scan->setActiveScan(true);
    scannerPrepareBleScan(scan);
    scan->setInterval(160);    // Milliseconds in ESP32 Arduino Core 2.0.11.
    scan->setWindow(120);
  }

  pinMode(BUTTON_PIN_UP, INPUT_PULLUP);
  pinMode(BUTTON_PIN_DOWN, INPUT_PULLUP);
  pinMode(BUTTON_PIN_SELECT, INPUT_PULLUP);
  pinMode(BUTTON_PIN_BACK, INPUT_PULLUP);
  previousUp = (digitalRead(BUTTON_PIN_UP) == LOW);
  previousDown = (digitalRead(BUTTON_PIN_DOWN) == LOW);
  previousSelect = (digitalRead(BUTTON_PIN_SELECT) == LOW);
  previousBack = (digitalRead(BUTTON_PIN_BACK) == LOW);

  scannerBeginSession(SCANNER_KIND_BLE);
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x10_tr);
  u8g2.drawStr(0, 12, "Scanning BLE...");
  u8g2.setFont(u8g2_font_4x6_tr);
  u8g2.drawStr(0, 63, "LEFT: BACK / CANCEL");
  u8g2.sendBuffer();

  if (scan) {
    const uint32_t durationSeconds = (scanDurationMs + 999UL) / 1000UL;
    scanStarted = scan->start(durationSeconds, onBleScanComplete, false);
  }
  if (!scanStarted) {
    scanComplete = true;
    recordBleResults();
  }
}

bool blescanLoop() {
  const uint32_t now = millis();
  const bool up = digitalRead(BUTTON_PIN_UP) == LOW;
  const bool down = digitalRead(BUTTON_PIN_DOWN) == LOW;
  const bool select = digitalRead(BUTTON_PIN_SELECT) == LOW;
  const bool back = digitalRead(BUTTON_PIN_BACK) == LOW;
  const bool upPressed = up && !previousUp;
  const bool downPressed = down && !previousDown;
  const bool selectPressed = select && !previousSelect;
  const bool backPressed = back && !previousBack;
  previousUp = up;
  previousDown = down;
  previousSelect = select;
  previousBack = back;
  settingServiceDisplayTimeout(upPressed || downPressed || selectPressed || backPressed);

  if (!scanComplete && scanStarted) {
    if (now - scanStartTime >= scanDurationMs) {
      if (scan) scan->stop();
      scanComplete = true;
    }
  }

  if (now - lastButtonAt >= debounceMs) {
    if (backPressed) {
      if (showDetails) {
        showDetails = false;
      } else {
        if (!scanComplete && scan) scan->stop();
        scanComplete = true;
        recordBleResults();
        scanExited = true;
      }
      lastButtonAt = now;
    } else if (upPressed && scanComplete && !showDetails && selectedIndex > 0) {
      --selectedIndex;
      if (selectedIndex < displayStartIndex) --displayStartIndex;
      lastButtonAt = now;
    } else if (downPressed && scanComplete && !showDetails && selectedIndex + 1 < uniqueDeviceCount()) {
      ++selectedIndex;
      if (selectedIndex >= displayStartIndex + 5) ++displayStartIndex;
      lastButtonAt = now;
    } else if (selectPressed && scanComplete && uniqueDeviceCount() > 0) {
      showDetails = !showDetails;
      lastButtonAt = now;
    }
  }

  if (scanComplete && !scanResultsRecorded) recordBleResults();

  if (!scanComplete) {
    char remaining[24];
    const uint32_t elapsed = now - scanStartTime;
    const uint32_t seconds = elapsed >= scanDurationMs ? 0 : (scanDurationMs - elapsed + 999UL) / 1000UL;
    snprintf(remaining, sizeof(remaining), "Time left: %lu sec", (unsigned long)seconds);
    u8g2.clearBuffer();
    u8g2.setFont(u8g2_font_6x10_tr);
    u8g2.drawStr(0, 12, "Scanning BLE...");
    u8g2.setFont(u8g2_font_5x8_tr);
    u8g2.drawStr(0, 28, remaining);
    u8g2.setFont(u8g2_font_4x6_tr);
    u8g2.drawStr(0, 63, "LEFT: BACK / CANCEL");
    u8g2.sendBuffer();
    return false;
  }

  const int count = uniqueDeviceCount();
  if (!showDetails) {
    u8g2.clearBuffer();
    u8g2.setFont(u8g2_font_6x10_tr);
    char title[24];
    snprintf(title, sizeof(title), "BLE Devices: %d", count);
    u8g2.drawStr(0, 10, title);
    u8g2.setFont(u8g2_font_5x8_tr);
    for (int row = 0; row < 5; ++row) {
      const int index = row + displayStartIndex;
      if (index >= count) break;
      BLEAdvertisedDevice device = getUniqueDevice(index);
      String name = advertisedName(device);
      if (name.length() > 12) name = name.substring(0, 11) + "~";
      char line[28];
      snprintf(line, sizeof(line), "%c%-12.12s %d", index == selectedIndex ? '>' : ' ', name.c_str(), device.getRSSI());
      u8g2.drawStr(0, 21 + row * 8, line);
    }
    u8g2.setFont(u8g2_font_4x6_tr);
    u8g2.drawStr(0, 63, "UP/DN:MOVE SEL:DETAIL L:BACK");
    u8g2.sendBuffer();
  } else if (count > 0 && selectedIndex < count) {
    BLEAdvertisedDevice device = getUniqueDevice(selectedIndex);
    String name = advertisedName(device);
    const int nameWidth = u8g2.getUTF8Width(name.c_str());
    int nameX = 0;
    if (nameWidth > 126) {
      const int span = nameWidth + 128;
      nameX = 128 - (int)((now / 350UL) % span);
    }
    u8g2.clearBuffer();
    u8g2.setFont(u8g2_font_6x10_tr);
    u8g2.drawStr(0, 10, "BLE DEVICE DETAILS");
    u8g2.setFont(u8g2_font_5x8_tr);
    u8g2.drawUTF8(nameX, 25, name.c_str());
    String address = device.getAddress().toString().c_str();
    u8g2.drawStr(0, 39, address.c_str());
    char signal[22];
    snprintf(signal, sizeof(signal), "RSSI: %d dBm", device.getRSSI());
    u8g2.drawStr(0, 51, signal);
    u8g2.drawStr(0, 63, "LEFT: BACK TO LIST");
    u8g2.sendBuffer();
  }
  return scanExited;
}
