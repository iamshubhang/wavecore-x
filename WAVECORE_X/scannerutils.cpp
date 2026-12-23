#include "scannerutils.h"

#include <Arduino.h>
#include <stdint.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <esp_gap_bt_api.h>
#include <esp_bt_device.h>
#include <esp_bt_main.h>
#include <esp_bt.h>
#include "setting.h"
#include <time.h>
#include <string.h>
#include <string>
#include <stdio.h>
#include <U8g2lib.h>
#include "icon.h"
#include "wifiscan.h"
#include "blescan.h"

extern U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2;

namespace {

// Shared scanner navigation: GPIO 26/33/32 for UP/DOWN/SELECT, GPIO 14
// for LEFT/BACK, and GPIO 27 for RIGHT.
static const uint8_t PIN_UP = 26;
static const uint8_t PIN_DOWN = 33;
static const uint8_t PIN_LEFT = 14;
static const uint8_t PIN_RIGHT = 27;
static const uint8_t PIN_SELECT = 32;
static const uint8_t BUTTON_PINS[5] = {PIN_UP, PIN_DOWN, PIN_LEFT, PIN_RIGHT, PIN_SELECT};

static const uint8_t MAX_SCAN_DEVICES = 64;
static const uint8_t MAX_TRACKED_ADDRESSES = 80;
static const uint8_t HISTORY_CAPACITY = 20;
static const uint8_t ADDRESS_LENGTH = 20;
static const uint8_t NAME_LENGTH = 40;

struct DeviceEntry {
  char name[NAME_LENGTH];
  char address[ADDRESS_LENGTH];
  int16_t rssi;
  int8_t channel;
};

struct CounterState {
  char seen[MAX_TRACKED_ADDRESSES][ADDRESS_LENGTH];
  uint8_t seenCount;
  uint8_t currentScan;
  uint8_t previouslySeen;
  uint8_t newDevices;
};

struct StatisticsState {
  uint32_t sessions;
  uint32_t totalDevices;
  uint32_t totalDurationMs;
  uint32_t lastDurationMs;
};

struct __attribute__((packed)) HistoryRecord {
  uint8_t type;
  uint16_t session;
  uint32_t durationMs;
  uint16_t devices;
  uint16_t newDevices;
  uint32_t epoch;
};

struct __attribute__((packed)) HistoryStore {
  uint8_t version;
  uint8_t count[3];
  uint8_t next[3];
  HistoryRecord records[3][HISTORY_CAPACITY];
};

enum KeyEvent : uint8_t { KEY_NONE, KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_SELECT };

static DeviceEntry devices[3][MAX_SCAN_DEVICES];
static uint8_t deviceCount[3] = {0, 0, 0};
static CounterState counters[3] = {};
static StatisticsState statistics[3] = {};
static uint8_t activeKind = SCANNER_KIND_WIFI;
static uint8_t activeMenuKind = SCANNER_KIND_WIFI;
static bool sessionActive = false;
static uint32_t sessionStartedAt = 0;
static uint16_t sessionNumber[3] = {0, 0, 0};
static bool bleInitialized = false;

struct SchedulerState {
  bool enabled;
  bool running;
  uint32_t scanDurationMs;
  uint32_t repeatIntervalMs;
  uint32_t nextRunAt;
  uint32_t deadline;
};
static SchedulerState scheduler[3] = {
  {false, false, 10000UL, 300000UL, 0, 0},
  {false, false, 10000UL, 300000UL, 0, 0},
  {false, false, 10000UL, 300000UL, 0, 0}
};
static BLEScan *sharedBleScan = nullptr;

static void copyText(char *destination, size_t capacity, const String &source);

static const uint8_t BLE_NAME_CACHE_CAPACITY = 64;
static const uint8_t BLE_NAME_LENGTH = 40;
struct BleNameRecord {
  char address[18];
  char name[BLE_NAME_LENGTH];
};
static BleNameRecord bleNameCache[BLE_NAME_CACHE_CAPACITY] = {};
static uint8_t bleNameCacheCount = 0;

static String extractBleLocalName(BLEAdvertisedDevice &device) {
  const std::string parsedName = device.getName();
  if (!parsedName.empty()) return String(parsedName.c_str());

  const uint8_t *payload = device.getPayload();
  const size_t payloadLength = device.getPayloadLength();
  if (!payload || payloadLength == 0) return String();

  String shortenedName;
  size_t offset = 0;
  while (offset < payloadLength) {
    const uint8_t fieldLength = payload[offset];
    if (fieldLength == 0) break;
    const size_t fieldEnd = offset + (size_t)fieldLength + 1;
    if (fieldEnd > payloadLength || fieldLength < 1) break;

    const uint8_t fieldType = payload[offset + 1];
    if (fieldType == 0x09 || fieldType == 0x08) {
      String candidate;
      for (size_t i = 0; i < (size_t)fieldLength - 1; ++i) {
        const char value = (char)payload[offset + 2 + i];
        if (value == '\0') break;
        candidate += value;
      }
      if (candidate.length()) {
        if (fieldType == 0x09) return candidate;
        if (!shortenedName.length()) shortenedName = candidate;
      }
    }
    offset = fieldEnd;
  }
  return shortenedName;
}

class BleLocalNameCallbacks : public BLEAdvertisedDeviceCallbacks {
  void onResult(BLEAdvertisedDevice advertisedDevice) override {
    const String name = extractBleLocalName(advertisedDevice);
    if (!name.length()) return;

    const String address = advertisedDevice.getAddress().toString().c_str();
    for (uint8_t i = 0; i < bleNameCacheCount; ++i) {
      if (strncmp(bleNameCache[i].address, address.c_str(), sizeof(bleNameCache[i].address)) == 0) {
        copyText(bleNameCache[i].name, sizeof(bleNameCache[i].name), name);
        return;
      }
    }

    if (bleNameCacheCount < BLE_NAME_CACHE_CAPACITY) {
      BleNameRecord &record = bleNameCache[bleNameCacheCount++];
      memset(&record, 0, sizeof(record));
      copyText(record.address, sizeof(record.address), address);
      copyText(record.name, sizeof(record.name), name);
    }
  }
};
static BleLocalNameCallbacks bleLocalNameCallbacks;
static volatile bool bleBatchComplete = false;
static bool wifiBatchStarted = false;
static bool classicCallbackRegistered = false;
static volatile bool classicBatchComplete = false;
static volatile bool classicDiscoveryActive = false;

static bool buttonPrevious[5] = {false, false, false, false, false};
static uint32_t lastButtonEventAt = 0;

static void serviceScheduler(uint8_t kind);
static void runDeviceListScreen(uint8_t kind);

static void copyText(char *destination, size_t capacity, const String &source) {
  if (capacity == 0) return;
  size_t n = source.length();
  if (n >= capacity) n = capacity - 1;
  memcpy(destination, source.c_str(), n);
  destination[n] = '\0';
}

static KeyEvent pollKey() {
  // Keep an enabled scheduler responsive while the user is inside utility screens.
  serviceScheduler(activeMenuKind);
  const uint32_t now = millis();
  for (uint8_t i = 0; i < 5; ++i) {
    const bool pressed = (digitalRead(BUTTON_PINS[i]) == LOW);
    if (pressed && !buttonPrevious[i] && (now - lastButtonEventAt >= 100)) {
      buttonPrevious[i] = true;
      lastButtonEventAt = now;
      settingServiceDisplayTimeout(true);
      return static_cast<KeyEvent>(i + 1);
    }
    if (!pressed) buttonPrevious[i] = false;
  }
  settingServiceDisplayTimeout(false);
  return KEY_NONE;
}

static void prepareButtons() {
  for (uint8_t i = 0; i < 5; ++i) {
    pinMode(BUTTON_PINS[i], INPUT_PULLUP);
    buttonPrevious[i] = (digitalRead(BUTTON_PINS[i]) == LOW);
  }
  lastButtonEventAt = millis();
}

static void drawHeader(const char *title) {
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x10_tr);
  u8g2.drawStr(0, 9, title);
  u8g2.drawHLine(0, 12, 128);
}

static void drawMenu(const char *title, const char *const *items, uint8_t count, uint8_t selected) {
  drawHeader(title);
  const uint8_t visible = 5;
  uint8_t first = 0;
  if (selected >= visible) first = selected - visible + 1;
  u8g2.setFont(u8g2_font_6x10_tr);
  for (uint8_t row = 0; row < visible && first + row < count; ++row) {
    const uint8_t idx = first + row;
    const uint8_t y = 23 + row * 8;
    if (idx == selected) {
      u8g2.drawBox(0, y - 7, 121, 9);
      u8g2.setDrawColor(0);
    }
    u8g2.drawStr(3, y, items[idx]);
    if (idx == selected) u8g2.setDrawColor(1);
  }
  if (count > visible) {
    u8g2.drawFrame(124, 15, 3, 47);
    const uint8_t calculatedThumb = (visible * 47) / count;
    const uint8_t thumb = calculatedThumb < 5 ? 5 : calculatedThumb;
    const uint8_t range = 47 - thumb;
    const uint8_t y = 15 + (count > 1 ? (range * selected) / (count - 1) : 0);
    u8g2.drawBox(124, y, 3, thumb);
  }
  u8g2.setFont(u8g2_font_4x6_tr);
  u8g2.drawStr(0, 63, "UP/DN:MOVE SEL:CHOOSE L:BACK");
  u8g2.sendBuffer();
}

static void drawMessage(const char *title, const char *line1, const char *line2 = "", const char *line3 = "") {
  drawHeader(title);
  u8g2.setFont(u8g2_font_6x10_tr);
  u8g2.drawStr(0, 29, line1);
  if (line2[0]) u8g2.drawStr(0, 42, line2);
  if (line3[0]) u8g2.drawStr(0, 55, line3);
  u8g2.setFont(u8g2_font_5x8_tr);
  u8g2.drawStr(0, 63, "LEFT: BACK");
  u8g2.sendBuffer();
}

static bool confirmAction(const char *title, const char *message) {
  bool yes = false;
  while (true) {
    drawHeader(title);
    u8g2.setFont(u8g2_font_6x10_tr);
    u8g2.drawStr(0, 29, message);
    u8g2.drawStr(0, 48, yes ? "> YES       NO" : "  YES     > NO");
    u8g2.setFont(u8g2_font_5x8_tr);
    u8g2.drawStr(0, 63, "LEFT: CANCEL");
    u8g2.sendBuffer();
    KeyEvent key = pollKey();
    if (key == KEY_LEFT) return false;
    if (key == KEY_UP || key == KEY_DOWN || key == KEY_RIGHT) yes = !yes;
    if (key == KEY_SELECT) return yes;
    delay(10);
  }
}

static int findAddress(uint8_t kind, const char *address) {
  CounterState &state = counters[kind];
  for (uint8_t i = 0; i < state.seenCount; ++i) {
    if (strncmp(state.seen[i], address, ADDRESS_LENGTH) == 0) return i;
  }
  return -1;
}

static void addDevice(uint8_t kind, const String &name, const String &address, int rssi, int channel) {
  const uint8_t configuredLimit = settingMaxDeviceListSize();
  const uint8_t effectiveLimit = configuredLimit < MAX_SCAN_DEVICES ? configuredLimit : MAX_SCAN_DEVICES;
  if (address.length() == 0 || deviceCount[kind] >= effectiveLimit) return;
  for (uint8_t i = 0; i < deviceCount[kind]; ++i) {
    if (strncmp(devices[kind][i].address, address.c_str(), ADDRESS_LENGTH) == 0) {
      // Keep the strongest observed RSSI and a useful name if one becomes available.
      if (rssi != INT16_MIN && (devices[kind][i].rssi == INT16_MIN || rssi > devices[kind][i].rssi)) devices[kind][i].rssi = rssi;
      if (devices[kind][i].name[0] == '\0' && name.length()) copyText(devices[kind][i].name, NAME_LENGTH, name);
      return;
    }
  }
  DeviceEntry &entry = devices[kind][deviceCount[kind]++];
  memset(&entry, 0, sizeof(entry));
  copyText(entry.name, NAME_LENGTH, name);
  copyText(entry.address, ADDRESS_LENGTH, address);
  entry.rssi = static_cast<int16_t>(rssi);
  entry.channel = static_cast<int8_t>(channel);
}

static void loadHistory(HistoryStore &store) {
  memset(&store, 0, sizeof(store));
  store.version = 3;
  Preferences prefs;
  if (!prefs.begin("nrfscan", true)) return;
  const size_t bytes = prefs.getBytesLength("hist");
  if (bytes == sizeof(HistoryStore)) {
    prefs.getBytes("hist", &store, sizeof(HistoryStore));
    bool invalid = store.version != 3;
    for (uint8_t kind = 0; kind < 3; ++kind) {
      if (store.count[kind] > HISTORY_CAPACITY || store.next[kind] >= HISTORY_CAPACITY) invalid = true;
    }
    if (invalid) {
      memset(&store, 0, sizeof(store));
      store.version = 3;
    }
  }
  prefs.end();
}

static void saveHistory(const HistoryStore &store) {
  Preferences prefs;
  if (!prefs.begin("nrfscan", false)) return;
  prefs.putBytes("hist", &store, sizeof(HistoryStore));
  prefs.end();
}

static void appendHistory(uint8_t kind, uint32_t durationMs, uint16_t count, uint16_t newCount) {
  if (!settingHistoryEnabled() || kind > SCANNER_KIND_CLASSIC) return;
  HistoryStore store;
  loadHistory(store);
  uint16_t latestSession = sessionNumber[kind];
  const uint8_t oldest = (store.next[kind] + HISTORY_CAPACITY - store.count[kind]) % HISTORY_CAPACITY;
  for (uint8_t i = 0; i < store.count[kind]; ++i) {
    const uint8_t index = (oldest + i) % HISTORY_CAPACITY;
    if (store.records[kind][index].session > latestSession) latestSession = store.records[kind][index].session;
  }
  sessionNumber[kind] = latestSession + 1;
  HistoryRecord &record = store.records[kind][store.next[kind]];
  record.type = kind;
  record.session = sessionNumber[kind];
  record.durationMs = durationMs;
  record.devices = count;
  record.newDevices = newCount;
  const time_t now = time(nullptr);
  record.epoch = (now > 1700000000) ? static_cast<uint32_t>(now) : 0;
  store.next[kind] = (store.next[kind] + 1) % HISTORY_CAPACITY;
  if (store.count[kind] < HISTORY_CAPACITY) ++store.count[kind];
  saveHistory(store);
}

static void updateCounterAndStatistics(uint8_t kind, uint32_t durationMs) {
  CounterState &counter = counters[kind];
  counter.currentScan = deviceCount[kind];
  counter.previouslySeen = 0;
  counter.newDevices = 0;
  for (uint8_t i = 0; i < deviceCount[kind]; ++i) {
    const char *address = devices[kind][i].address;
    if (findAddress(kind, address) >= 0) {
      ++counter.previouslySeen;
    } else {
      ++counter.newDevices;
      if (counter.seenCount < MAX_TRACKED_ADDRESSES) {
        copyText(counter.seen[counter.seenCount], ADDRESS_LENGTH, String(address));
        ++counter.seenCount;
      }
    }
  }

  StatisticsState &stats = statistics[kind];
  ++stats.sessions;
  stats.totalDevices += deviceCount[kind];
  stats.lastDurationMs = durationMs;
  stats.totalDurationMs += durationMs;
  appendHistory(kind, durationMs, deviceCount[kind], counter.newDevices);
}

static void onBleBatchComplete(BLEScanResults results) {
  if (sessionActive) scannerRecordBleResults(results);
  bleBatchComplete = true;
}

static void startScanBatch(uint8_t kind) {
  if (kind == SCANNER_KIND_WIFI) {
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    WiFi.scanDelete();
    WiFi.scanNetworks(true, true); // asynchronous; UI remains responsive
    wifiBatchStarted = true;
  } else if (kind == SCANNER_KIND_BLE) {
    scannerEnsureBleInitialized();
    sharedBleScan = BLEDevice::getScan();
    if (!sharedBleScan) return;
    sharedBleScan->setActiveScan(true);
    scannerPrepareBleScan(sharedBleScan);
    // BLEScan::setInterval/setWindow in Core 2.0.11 accept milliseconds;
    // the library converts them to 0.625 ms controller units internally.
    uint16_t intervalMs = (uint16_t)settingScanRefreshIntervalMs();
    uint16_t windowMs = intervalMs < 100 ? intervalMs : 100;
    sharedBleScan->setInterval(intervalMs);
    sharedBleScan->setWindow(windowMs);
    bleBatchComplete = false;
    sharedBleScan->start(2, onBleBatchComplete, false);
  } else {
    if (sharedBleScan) sharedBleScan->stop();
    scannerEnsureClassicInitialized();
    classicBatchComplete = false;
    if (esp_bt_gap_start_discovery(ESP_BT_INQ_MODE_GENERAL_INQUIRY, 5, 0) == ESP_OK) {
      classicDiscoveryActive = true;
    } else {
      classicBatchComplete = true;
    }
  }
}

static bool pollScanBatch(uint8_t kind) {
  if (kind == SCANNER_KIND_WIFI) {
    if (!wifiBatchStarted) return true;
    const int result = WiFi.scanComplete();
    if (result == -1) return false; // WIFI_SCAN_RUNNING
    if (result >= 0) scannerRecordWiFiResults();
    wifiBatchStarted = false;
    WiFi.scanDelete();
    return true;
  }
  if (kind == SCANNER_KIND_BLE) {
    if (!bleBatchComplete) return false;
    bleBatchComplete = false;
    if (sharedBleScan) sharedBleScan->clearResults();
    return true;
  }
  if (!classicBatchComplete) return false;
  classicBatchComplete = false;
  return true;
}

static void stopScanBatch(uint8_t kind) {
  if (kind == SCANNER_KIND_WIFI) {
    if (wifiBatchStarted) esp_wifi_scan_stop();
    wifiBatchStarted = false;
    WiFi.scanDelete();
  } else if (kind == SCANNER_KIND_BLE) {
    if (sharedBleScan) sharedBleScan->stop();
    bleBatchComplete = false;
  } else {
    if (classicDiscoveryActive) esp_bt_gap_cancel_discovery();
    classicDiscoveryActive = false;
    classicBatchComplete = false;
  }
}

static void runTimedScan(uint8_t kind, uint32_t durationMs, bool allowControls) {
  if (sessionActive) {
    drawMessage("SCANNER BUSY", "Another scan is active", "LEFT: Return");
    while (pollKey() != KEY_LEFT) delay(10);
    return;
  }
  scannerBeginSession(static_cast<ScannerKind>(kind));
  bool paused = false;
  bool cancelled = false;
  uint32_t started = millis();
  uint32_t pausedAt = 0;
  uint32_t pausedAccumulated = 0;
  startScanBatch(kind);

  while (true) {
    const uint32_t now = millis();
    const uint32_t effectiveNow = paused ? pausedAt : now;
    const uint32_t elapsed = effectiveNow - started - pausedAccumulated;
    const uint32_t remaining = elapsed >= durationMs ? 0 : durationMs - elapsed;
    char timeText[20];
    snprintf(timeText, sizeof(timeText), "%02lu:%02lu", (unsigned long)(remaining / 60000UL), (unsigned long)((remaining / 1000UL) % 60UL));
    drawHeader(kind == SCANNER_KIND_WIFI ? "WIFI SCAN TIMER" : (kind == SCANNER_KIND_BLE ? "BLE SCAN TIMER" : "CLASSIC TIMER"));
    u8g2.setFont(u8g2_font_ncenB14_tr);
    u8g2.drawStr(33, 37, timeText);
    u8g2.setFont(u8g2_font_5x8_tr);
    u8g2.drawStr(0, 50, paused ? "RIGHT: Resume" : "RIGHT: Pause");
    u8g2.drawStr(0, 61, "UP: RESET  LEFT: BACK");
    u8g2.sendBuffer();

    if (allowControls) {
      KeyEvent key = pollKey();
      if (key == KEY_LEFT || key == KEY_SELECT) { cancelled = true; break; }
      if (key == KEY_UP) {
        stopScanBatch(kind);
        scannerBeginSession(static_cast<ScannerKind>(kind));
        started = millis(); pausedAccumulated = 0; paused = false;
        startScanBatch(kind);
      }
      if (key == KEY_RIGHT) {
        if (!paused) {
          paused = true;
          pausedAt = millis();
          if (!pollScanBatch(kind)) stopScanBatch(kind);
        } else {
          pausedAccumulated += millis() - pausedAt;
          paused = false;
          startScanBatch(kind);
        }
      }
    }

    if (!paused && remaining == 0) {
      pollScanBatch(kind); // Capture a batch that completed at the deadline.
      break;
    }
    if (!paused && pollScanBatch(kind)) startScanBatch(kind);
    delay(10);
  }

  stopScanBatch(kind);
  if (!cancelled) scannerFinalizeSession();
  else sessionActive = false;

  if (!cancelled) {
    char devicesText[24];
    snprintf(devicesText, sizeof(devicesText), "Devices: %u", deviceCount[kind]);
    drawMessage("SCAN FINISHED", devicesText, allowControls ? "SELECT/LEFT: Return" : "Scheduled scan saved");
  } else {
    drawMessage("SCAN CANCELLED", "Partial scan discarded", "SELECT/LEFT: Return");
  }
  if (allowControls) {
    while (true) {
      KeyEvent key = pollKey();
      if (key == KEY_LEFT || key == KEY_SELECT) break;
      delay(10);
    }
  } else {
    delay(900);
  }
}

static void runTimerMenu(uint8_t kind) {
  static const char *const labels[] = {"10 Seconds", "30 Seconds", "60 Seconds", "120 Seconds", "Custom", "Start", "Back"};
  const uint16_t presets[] = {10, 30, 60, 120};
  uint8_t selected = 0;
  uint16_t customSeconds = (uint16_t)(settingDefaultScanDurationMs() / 1000UL);
  uint16_t chosenSeconds = customSeconds;
  while (true) {
    char customLabel[24];
    snprintf(customLabel, sizeof(customLabel), "Custom: %u sec", customSeconds);
    const char *items[7] = {labels[0], labels[1], labels[2], labels[3], customLabel, labels[5], labels[6]};
    drawMenu("SCAN TIMER", items, 7, selected);
    KeyEvent key = pollKey();
    if (key == KEY_UP && selected > 0) --selected;
    else if (key == KEY_DOWN && selected < 6) ++selected;
    else if (key == KEY_LEFT || (key == KEY_SELECT && selected == 6)) return;
    else if ((key == KEY_RIGHT || key == KEY_SELECT) && selected < 4) {
      chosenSeconds = presets[selected];
    } else if ((key == KEY_RIGHT || key == KEY_SELECT) && selected == 4) {
      while (true) {
        char value[24];
        snprintf(value, sizeof(value), "Duration: %u sec", customSeconds);
        drawMessage("CUSTOM DURATION", value, "UP/DOWN: Adjust", "SELECT: Confirm");
        KeyEvent edit = pollKey();
        if (edit == KEY_UP && customSeconds < 600) ++customSeconds;
        else if (edit == KEY_DOWN && customSeconds > 1) --customSeconds;
        else if (edit == KEY_SELECT) { chosenSeconds = customSeconds; break; }
        else if (edit == KEY_LEFT) break;
        delay(10);
      }
    } else if ((key == KEY_RIGHT || key == KEY_SELECT) && selected == 5) {
      runTimedScan(kind, (uint32_t)chosenSeconds * 1000UL, true);
    }
    delay(10);
  }
}

static void runCounterScreen(uint8_t kind) {
  while (true) {
    CounterState &c = counters[kind];
    char line1[24], line2[24], line3[24];
    snprintf(line1, sizeof(line1), "Current Scan: %u", c.currentScan);
    snprintf(line2, sizeof(line2), "Previously: %u", c.previouslySeen);
    snprintf(line3, sizeof(line3), "New Devices: %u", c.newDevices);
    drawHeader("DEVICE COUNTER");
    u8g2.setFont(u8g2_font_6x10_tr);
    u8g2.drawStr(0, 27, line1);
    u8g2.drawStr(0, 39, line2);
    u8g2.drawStr(0, 51, line3);
    u8g2.setFont(u8g2_font_5x8_tr);
    u8g2.drawStr(0, 62, "SEL:Reset  LEFT:Back");
    u8g2.sendBuffer();
    KeyEvent key = pollKey();
    if (key == KEY_LEFT) return;
    if (key == KEY_SELECT && confirmAction("RESET COUNTER?", "Clear tracked addresses?")) {
      memset(&c, 0, sizeof(c));
    }
    delay(10);
  }
}

static void runStatisticsScreen(uint8_t kind) {
  while (true) {
    StatisticsState &stats = statistics[kind];
    char a[24], b[24], c[24], d[24];
    const uint32_t average = stats.sessions ? stats.totalDurationMs / stats.sessions : 0;
    snprintf(a, sizeof(a), "Sessions: %lu", (unsigned long)stats.sessions);
    snprintf(b, sizeof(b), "Devices: %lu", (unsigned long)stats.totalDevices);
    snprintf(c, sizeof(c), "Last: %lu sec", (unsigned long)(stats.lastDurationMs / 1000UL));
    snprintf(d, sizeof(d), "Average: %lu sec", (unsigned long)(average / 1000UL));
    drawHeader("SCAN STATISTICS");
    u8g2.setFont(u8g2_font_5x8_tr);
    u8g2.drawStr(0, 23, a); u8g2.drawStr(0, 32, b);
    u8g2.drawStr(0, 41, c); u8g2.drawStr(0, 50, d);
    u8g2.drawStr(0, 62, "SELECT:Reset  LEFT:Back");
    u8g2.sendBuffer();
    KeyEvent key = pollKey();
    if (key == KEY_LEFT) return;
    if (key == KEY_SELECT && confirmAction("RESET STATS?", "Clear scan statistics?")) memset(&stats, 0, sizeof(stats));
    delay(10);
  }
}

static void runStopwatch() {
  bool running = false;
  uint32_t accumulated = 0;
  uint32_t started = 0;
  while (true) {
    const uint32_t elapsed = accumulated + (running ? millis() - started : 0);
    const uint32_t minutes = elapsed / 60000UL;
    const uint32_t seconds = (elapsed / 1000UL) % 60UL;
    const uint32_t millisPart = elapsed % 1000UL;
    char value[20];
    snprintf(value, sizeof(value), "%02lu:%02lu.%03lu", (unsigned long)minutes, (unsigned long)seconds, (unsigned long)millisPart);
    drawHeader("STOPWATCH");
    u8g2.setFont(u8g2_font_ncenB14_tr);
    u8g2.drawStr(8, 38, value);
    u8g2.setFont(u8g2_font_5x8_tr);
    u8g2.drawStr(0, 53, running ? "SELECT: Pause  UP: Reset" : "SELECT: Start  UP: Reset");
    u8g2.drawStr(0, 63, "LEFT: Back");
    u8g2.sendBuffer();
    KeyEvent key = pollKey();
    if (key == KEY_LEFT) return;
    if (key == KEY_SELECT) {
      if (running) { accumulated += millis() - started; running = false; }
      else { started = millis(); running = true; }
    } else if (key == KEY_UP) {
      accumulated = 0;
      if (running) started = millis();
    }
    delay(10);
  }
}

static void runSchedulerMenu(uint8_t kind) {
  SchedulerState &state = scheduler[kind];
  uint8_t selected = 0;
  const uint32_t durations[] = {10000UL, 30000UL, 60000UL, 120000UL};
  const uint32_t intervals[] = {60000UL, 300000UL, 600000UL, 1800000UL};
  uint8_t durationIndex = 0, intervalIndex = 1;
  for (uint8_t i = 0; i < 4; ++i) if (state.scanDurationMs == durations[i]) durationIndex = i;
  for (uint8_t i = 0; i < 4; ++i) if (state.repeatIntervalMs == intervals[i]) intervalIndex = i;
  static const char *const durationLabels[] = {"10 sec", "30 sec", "60 sec", "120 sec"};
  static const char *const intervalLabels[] = {"1 min", "5 min", "10 min", "30 min"};
  while (true) {
    char d[28], i[28], typeLine[24];
    snprintf(d, sizeof(d), "Scan Duration: %s", durationLabels[durationIndex]);
    snprintf(i, sizeof(i), "Repeat: %s", intervalLabels[intervalIndex]);
    snprintf(typeLine, sizeof(typeLine), "Type: %s", kind == SCANNER_KIND_WIFI ? "WiFi" : (kind == SCANNER_KIND_BLE ? "BLE" : "Classic"));
    const char *items[] = {typeLine, d, i, state.enabled ? "Disable Scheduler" : "Enable Scheduler", "Cancel Schedule", "Back"};
    drawMenu("SCAN SCHEDULER", items, 6, selected);
    KeyEvent key = pollKey();
    if (key == KEY_UP && selected > 0) --selected;
    else if (key == KEY_DOWN && selected < 5) ++selected;
    else if (key == KEY_LEFT || (key == KEY_SELECT && selected == 5)) return;
    else if (key == KEY_RIGHT || key == KEY_SELECT) {
      if (selected == 1) durationIndex = (durationIndex + 1) % 4;
      else if (selected == 2) intervalIndex = (intervalIndex + 1) % 4;
      else if (selected == 3) {
        state.scanDurationMs = durations[durationIndex];
        state.repeatIntervalMs = intervals[intervalIndex];
        if (state.enabled) {
          if (state.running) stopScanBatch(kind);
          if (state.running) sessionActive = false;
          state.running = false;
          state.enabled = false;
          state.nextRunAt = 0;
        } else {
          state.enabled = true;
          state.nextRunAt = millis() + state.repeatIntervalMs;
        }
      } else if (selected == 4) {
        if (state.running) stopScanBatch(kind);
        if (state.running) sessionActive = false;
        state.enabled = false;
        state.running = false;
        state.nextRunAt = 0;
      }
    }
    delay(10);
  }
}

static void runSignalMonitor(uint8_t kind) {
  uint8_t order[MAX_SCAN_DEVICES];
  uint8_t validCount = 0;
  for (uint8_t i = 0; i < deviceCount[kind]; ++i) {
    if (devices[kind][i].rssi != INT16_MIN) order[validCount++] = i;
  }
  if (validCount == 0) {
    drawMessage("SIGNAL MONITOR", "No RSSI measurements", "available for this scan");
    while (pollKey() != KEY_LEFT) delay(10);
    return;
  }
  for (uint8_t i = 0; i < validCount; ++i) {
    for (uint8_t j = i + 1; j < validCount; ++j) {
      if (devices[kind][order[j]].rssi > devices[kind][order[i]].rssi) {
        uint8_t temp = order[i]; order[i] = order[j]; order[j] = temp;
      }
    }
  }
  uint8_t selected = 0;
  bool weakestFirst = false;
  while (true) {
    const uint8_t orderIndex = weakestFirst ? (validCount - 1 - selected) : selected;
    DeviceEntry &device = devices[kind][order[orderIndex]];
    const char *strength = device.rssi >= -50 ? "Strong" : (device.rssi >= -70 ? "Fair" : "Weak");
    char position[16], rssi[24], addr[24];
    snprintf(position, sizeof(position), "%u/%u", selected + 1, validCount);
    snprintf(rssi, sizeof(rssi), "RSSI: %d dBm %s", device.rssi, strength);
    snprintf(addr, sizeof(addr), "%.17s", device.address);
    drawHeader(weakestFirst ? "WEAKEST SIGNAL" : "STRONGEST SIGNAL");
    u8g2.setFont(u8g2_font_5x8_tr);
    u8g2.drawStr(104, 9, position);
    u8g2.drawStr(0, 26, device.name[0] ? device.name : "Name unavailable");
    u8g2.drawStr(0, 39, rssi);
    u8g2.drawStr(0, 52, addr);
    u8g2.setFont(u8g2_font_4x6_tr);
    u8g2.drawStr(0, 63, "UP/DN MOVE  R:FLIP  L:BACK");
    u8g2.sendBuffer();
    KeyEvent key = pollKey();
    if (key == KEY_LEFT) return;
    if (key == KEY_UP && selected > 0) --selected;
    else if (key == KEY_DOWN && selected + 1 < validCount) ++selected;
    else if (key == KEY_RIGHT) { weakestFirst = !weakestFirst; selected = 0; }
    delay(10);
  }
}

static void runHistoryScreen(uint8_t kind) {
  HistoryStore store;
  loadHistory(store);
  if (kind > SCANNER_KIND_CLASSIC) return;

  uint8_t visibleIndexes[HISTORY_CAPACITY];
  const uint8_t visibleCount = store.count[kind];
  for (uint8_t n = 0; n < visibleCount; ++n) {
    visibleIndexes[n] = (store.next[kind] + HISTORY_CAPACITY - 1 - n) % HISTORY_CAPACITY;
  }

  uint8_t selected = 0;
  bool detail = false;
  const uint8_t clearIndex = visibleCount;
  while (true) {
    const uint8_t itemCount = visibleCount + 1;
    if (!detail) {
      drawHeader("SCAN HISTORY");
      u8g2.setFont(u8g2_font_5x8_tr);
      uint8_t first = selected >= 5 ? selected - 4 : 0;
      for (uint8_t row = 0; row < 5 && first + row < itemCount; ++row) {
        const uint8_t item = first + row;
        char line[32];
        if (item == clearIndex) {
          snprintf(line, sizeof(line), "%cClear History", item == selected ? '>' : ' ');
        } else {
          const HistoryRecord &rec = store.records[kind][visibleIndexes[item]];
          snprintf(line, sizeof(line), "%c%u %u dev +%u %lus", item == selected ? '>' : ' ',
                   rec.session, rec.devices, rec.newDevices, (unsigned long)(rec.durationMs / 1000UL));
        }
        u8g2.drawStr(0, 23 + row * 8, line);
      }
      u8g2.setFont(u8g2_font_4x6_tr);
      u8g2.drawStr(0, 63, "R:VIEW  S:CLEAR  L:BACK");
      u8g2.sendBuffer();
    } else {
      const HistoryRecord &rec = store.records[kind][visibleIndexes[selected]];
      char session[20], duration[24], count[24], dateText[24];
      snprintf(session, sizeof(session), "Session: %u", rec.session);
      snprintf(duration, sizeof(duration), "Duration: %lu sec", (unsigned long)(rec.durationMs / 1000UL));
      snprintf(count, sizeof(count), "Devices: %u New: %u", rec.devices, rec.newDevices);
      if (rec.epoch) {
        const time_t stamp = (time_t)rec.epoch;
        struct tm *timeInfo = gmtime(&stamp);
        if (timeInfo) strftime(dateText, sizeof(dateText), "UTC %d-%m %H:%M", timeInfo);
        else snprintf(dateText, sizeof(dateText), "Time: N/A");
      } else {
        snprintf(dateText, sizeof(dateText), "Time: N/A");
      }
      drawHeader("SESSION DETAILS");
      u8g2.setFont(u8g2_font_5x8_tr);
      u8g2.drawStr(0, 22, kind == SCANNER_KIND_WIFI ? "Type: WiFi" : (kind == SCANNER_KIND_BLE ? "Type: BLE" : "Type: Classic"));
      u8g2.drawStr(0, 31, session);
      u8g2.drawStr(0, 40, duration);
      u8g2.drawStr(0, 49, count);
      u8g2.setFont(u8g2_font_4x6_tr);
      u8g2.drawStr(0, 55, dateText);
      u8g2.setFont(u8g2_font_5x8_tr);
      u8g2.drawStr(0, 63, "LEFT: BACK");
      u8g2.sendBuffer();
    }

    KeyEvent key = pollKey();
    if (key == KEY_LEFT) {
      if (detail) detail = false;
      else return;
    } else if (!detail && key == KEY_UP && selected > 0) {
      --selected;
    } else if (!detail && key == KEY_DOWN && selected + 1 < itemCount) {
      ++selected;
    } else if (!detail && key == KEY_RIGHT && selected < visibleCount) {
      detail = true;
    } else if (!detail && key == KEY_SELECT && selected == clearIndex &&
               confirmAction("CLEAR HISTORY?", "Delete this scanner history?")) {
      store.count[kind] = 0;
      store.next[kind] = 0;
      memset(store.records[kind], 0, sizeof(store.records[kind]));
      saveHistory(store);
      return;
    }
    delay(10);
  }
}

static void runDeviceListScreen(uint8_t kind) {
  if (deviceCount[kind] == 0) {
    drawMessage("DEVICE LIST", "No stored results", "Run Start Scan first");
    while (pollKey() != KEY_LEFT) delay(10);
    return;
  }
  uint8_t selected = 0;
  bool detail = false;
  while (true) {
    if (!detail) {
      char title[24];
      snprintf(title, sizeof(title), "DEVICES: %u", deviceCount[kind]);
      drawHeader(title);
      u8g2.setFont(u8g2_font_5x8_tr);
      uint8_t first = selected >= 5 ? selected - 4 : 0;
      for (uint8_t row = 0; row < 5 && first + row < deviceCount[kind]; ++row) {
        const DeviceEntry &d = devices[kind][first + row];
        char line[25];
        const char *name = d.name[0] ? d.name : "Name not advertised";
        snprintf(line, sizeof(line), "%c%.14s %d", first + row == selected ? '>' : ' ', name,
                 d.rssi == INT16_MIN ? 0 : d.rssi);
        if (d.rssi == INT16_MIN) {
          snprintf(line, sizeof(line), "%c%.17s N/A", first + row == selected ? '>' : ' ', name);
        }
        u8g2.drawStr(0, 22 + row * 8, line);
      }
      u8g2.drawStr(0, 62, "SELECT: Details LEFT: Back");
      u8g2.sendBuffer();
    } else {
      const DeviceEntry &d = devices[kind][selected];
      char rssi[24];
      if (d.rssi == INT16_MIN) snprintf(rssi, sizeof(rssi), "RSSI: N/A");
      else snprintf(rssi, sizeof(rssi), "RSSI: %d dBm", d.rssi);
      const char *deviceName = d.name[0] ? d.name : "Name not advertised";
      const int nameWidth = u8g2.getUTF8Width(deviceName);
      const int nameX = nameWidth > 126 ? 128 - (int)((millis() / 350UL) % (nameWidth + 128)) : 0;
      drawHeader("DEVICE DETAILS");
      u8g2.setFont(u8g2_font_5x8_tr);
      u8g2.drawUTF8(nameX, 24, deviceName);
      u8g2.drawStr(0, 36, d.address);
      u8g2.drawStr(0, 48, rssi);
      u8g2.drawStr(0, 62, "LEFT: Back to list");
      u8g2.sendBuffer();
    }
    KeyEvent key = pollKey();
    if (key == KEY_LEFT) {
      if (detail) detail = false;
      else return;
    } else if (!detail && key == KEY_UP && selected > 0) --selected;
    else if (!detail && key == KEY_DOWN && selected + 1 < deviceCount[kind]) ++selected;
    else if (!detail && key == KEY_SELECT) detail = true;
    delay(10);
  }
}

static void serviceScheduler(uint8_t kind) {
  SchedulerState &state = scheduler[kind];
  if (!state.enabled) return;
  const uint32_t now = millis();
  if (state.running) {
    if (static_cast<int32_t>(now - state.deadline) >= 0) {
      if (!pollScanBatch(kind)) stopScanBatch(kind);
      scannerFinalizeSession();
      state.running = false;
      state.nextRunAt = millis() + state.repeatIntervalMs;
      return;
    }
    if (pollScanBatch(kind)) startScanBatch(kind);
    return;
  }
  if (sessionActive) return;
  if (static_cast<int32_t>(now - state.nextRunAt) < 0) return;
  scannerBeginSession(static_cast<ScannerKind>(kind));
  state.running = true;
  state.deadline = now + state.scanDurationMs;
  startScanBatch(kind);
}

} // namespace

void scannerBeginSession(ScannerKind kind) {
  activeKind = static_cast<uint8_t>(kind);
  deviceCount[activeKind] = 0;
  sessionStartedAt = millis();
  sessionActive = true;
}

void scannerEnsureBleInitialized() {
  if (!BLEDevice::getInitialized()) BLEDevice::init("");
  bleInitialized = BLEDevice::getInitialized();
}

void scannerPrepareBleScan(BLEScan *scan) {
  bleNameCacheCount = 0;
  memset(bleNameCache, 0, sizeof(bleNameCache));
  if (scan) scan->setAdvertisedDeviceCallbacks(&bleLocalNameCallbacks, true);
}

String scannerGetBleDeviceName(BLEAdvertisedDevice &device) {
  const std::string parsedName = device.getName();
  if (!parsedName.empty()) return String(parsedName.c_str());

  const String address = device.getAddress().toString().c_str();
  for (uint8_t i = 0; i < bleNameCacheCount; ++i) {
    if (strncmp(bleNameCache[i].address, address.c_str(), sizeof(bleNameCache[i].address)) == 0) {
      return String(bleNameCache[i].name);
    }
  }
  return String();
}

static void copyClassicEirName(char *destination, size_t capacity, const uint8_t *eir, size_t length) {
  if (!destination || capacity == 0 || !eir) return;
  size_t offset = 0;
  while (offset + 1 < length) {
    const uint8_t fieldLength = eir[offset];
    if (fieldLength == 0) break;
    if (offset + 1 + fieldLength > length) break;
    const uint8_t fieldType = eir[offset + 1];
    // 0x09 = Complete Local Name; 0x08 = Shortened Local Name.
    if ((fieldType == 0x09 || fieldType == 0x08) && fieldLength > 1) {
      size_t nameLength = fieldLength - 1;
      if (nameLength >= capacity) nameLength = capacity - 1;
      memcpy(destination, eir + offset + 2, nameLength);
      destination[nameLength] = '\0';
      if (fieldType == 0x09) return;
    }
    offset += (size_t)fieldLength + 1;
  }
}

static void classicGapCallback(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *param) {
  if (event == ESP_BT_GAP_DISC_RES_EVT && param && sessionActive && activeKind == SCANNER_KIND_CLASSIC) {
    char address[ADDRESS_LENGTH];
    char name[NAME_LENGTH] = {0};
    int16_t rssi = INT16_MIN;
    const uint8_t *bda = param->disc_res.bda;
    snprintf(address, sizeof(address), "%02X:%02X:%02X:%02X:%02X:%02X",
             bda[0], bda[1], bda[2], bda[3], bda[4], bda[5]);

    for (int i = 0; i < param->disc_res.num_prop; ++i) {
      const esp_bt_gap_dev_prop_t *prop = &param->disc_res.prop[i];
      if (prop->type == ESP_BT_GAP_DEV_PROP_BDNAME && prop->val && prop->len) {
        size_t length = prop->len;
        if (length >= sizeof(name)) length = sizeof(name) - 1;
        memcpy(name, prop->val, length);
        name[length] = '\0';
      } else if (prop->type == ESP_BT_GAP_DEV_PROP_EIR && prop->val && prop->len && name[0] == '\0') {
        copyClassicEirName(name, sizeof(name), static_cast<const uint8_t *>(prop->val), prop->len);
      } else if (prop->type == ESP_BT_GAP_DEV_PROP_RSSI && prop->val && prop->len >= 1) {
        rssi = *static_cast<const int8_t *>(prop->val);
      }
    }
    addDevice(SCANNER_KIND_CLASSIC, String(name), String(address), rssi, -1);
  } else if (event == ESP_BT_GAP_DISC_STATE_CHANGED_EVT && param &&
             param->disc_st_chg.state == ESP_BT_GAP_DISCOVERY_STOPPED) {
    classicDiscoveryActive = false;
    classicBatchComplete = true;
  }
}

void scannerSuspendBluetoothForRf() {
  if (classicDiscoveryActive) esp_bt_gap_cancel_discovery();
  if (sharedBleScan && BLEDevice::getInitialized()) sharedBleScan->stop();
  if (BLEDevice::getInitialized()) BLEDevice::deinit(false);
  // BLEDevice::deinit deletes its singleton BLEScan object. Clear our cached
  // pointer so a later Classic scan never dereferences a stale BLE object.
  sharedBleScan = nullptr;
  bleInitialized = false;
  classicCallbackRegistered = false;
  classicDiscoveryActive = false;
  classicBatchComplete = false;
}

void scannerEnsureClassicInitialized() {
  scannerEnsureBleInitialized();
  if (!classicCallbackRegistered) {
    if (esp_bt_gap_register_callback(classicGapCallback) == ESP_OK) {
      classicCallbackRegistered = true;
    }
  }
}

void scannerRecordWiFiResults() {
  if (!sessionActive || activeKind != SCANNER_KIND_WIFI) return;
  const int count = WiFi.scanComplete();
  if (count < 0) return;
  for (int i = 0; i < count && deviceCount[SCANNER_KIND_WIFI] < MAX_SCAN_DEVICES; ++i) {
    addDevice(SCANNER_KIND_WIFI, WiFi.SSID(i), WiFi.BSSIDstr(i), WiFi.RSSI(i), WiFi.channel(i));
  }
}

void scannerRecordBleResults(BLEScanResults &results) {
  if (!sessionActive || activeKind != SCANNER_KIND_BLE) return;
  const int count = results.getCount();
  for (int i = 0; i < count && deviceCount[SCANNER_KIND_BLE] < settingMaxDeviceListSize(); ++i) {
    BLEAdvertisedDevice device = results.getDevice(i);
    String name = scannerGetBleDeviceName(device);
    String address = String(device.getAddress().toString().c_str());
    addDevice(SCANNER_KIND_BLE, name, address, device.getRSSI(), -1);
  }
}

void scannerFinalizeSession() {
  if (!sessionActive) return;
  const uint32_t duration = millis() - sessionStartedAt;
  updateCounterAndStatistics(activeKind, duration);
  sessionActive = false;
}

void runScannerMenu(ScannerKind kind) {
  activeMenuKind = static_cast<uint8_t>(kind);
  prepareButtons();
  static const char *const items[] = {
    "Start Scan", "View Devices", "Scan Timer", "Device Counter", "Scan Statistics",
    "Stopwatch", "Scan Scheduler", "Signal Monitor", "Scan History", "Back"
  };
  uint8_t selected = 0;
  while (true) {
    serviceScheduler(static_cast<uint8_t>(kind));
    drawMenu(kind == SCANNER_KIND_WIFI ? "WIFI SCAN" : (kind == SCANNER_KIND_BLE ? "BLE SCAN" : "BT CLASSIC"), items, 10, selected);
    KeyEvent key = pollKey();
    if (key == KEY_UP && selected > 0) --selected;
    else if (key == KEY_DOWN && selected < 9) ++selected;
    else if (key == KEY_LEFT || (key == KEY_SELECT && selected == 9)) {
      if (scheduler[kind].running) {
        stopScanBatch(static_cast<uint8_t>(kind));
        sessionActive = false;
      }
      scheduler[kind].enabled = false;
      scheduler[kind].running = false;
      scheduler[kind].nextRunAt = 0;
      return;
    } else if (key == KEY_RIGHT || key == KEY_SELECT) {
      switch (selected) {
        case 0:
          if (sessionActive) {
            drawMessage("SCANNER BUSY", "Scheduled scan active", "LEFT: Return");
            while (pollKey() != KEY_LEFT) delay(10);
          } else if (kind == SCANNER_KIND_WIFI) {
            wifiscanSetup();
            while (!wifiscanLoop()) delay(5);
          } else if (kind == SCANNER_KIND_BLE) {
            blescanSetup();
            while (!blescanLoop()) delay(5);
          } else {
            runTimedScan(static_cast<uint8_t>(kind), settingDefaultScanDurationMs(), true);
          }
          break;
        case 1:
          runDeviceListScreen(static_cast<uint8_t>(kind));
          break;
        case 2:
          if (sessionActive) {
            drawMessage("SCANNER BUSY", "Scheduled scan active", "LEFT: Return");
            while (pollKey() != KEY_LEFT) delay(10);
          } else runTimerMenu(kind);
          break;
        case 3: runCounterScreen(kind); break;
        case 4: runStatisticsScreen(kind); break;
        case 5: runStopwatch(); break;
        case 6: runSchedulerMenu(kind); break;
        case 7: runSignalMonitor(kind); break;
        case 8: runHistoryScreen(kind); break;
        default: break;
      }
      prepareButtons();
    }
    delay(10);
  }
}
