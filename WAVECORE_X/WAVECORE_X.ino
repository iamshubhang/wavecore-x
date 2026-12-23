

#include <Arduino.h>
#include <U8g2lib.h>
#include <stdint.h>
#include <EEPROM.h>

#ifdef U8X8_HAVE_HW_I2C
#include <Wire.h>
#endif

#include "icon.h"
#include "setting.h"

#include "scanner.h"
#include "jammer.h"
#include "blejammer.h"
#include "blescan.h"
#include "wifiscan.h"
#include "blackout.h"
#include "scannerutils.h"


#define CE_PIN_A  5
#define CSN_PIN_A 17

#define CE_PIN_B  16
#define CSN_PIN_B 4

#define CE_PIN_C  15
#define CSN_PIN_C 2

RF24 RadioA(CE_PIN_A, CSN_PIN_A);
RF24 RadioB(CE_PIN_B, CSN_PIN_B);
RF24 RadioC(CE_PIN_C, CSN_PIN_C);

//U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0); // [full framebuffer, size = 1024 bytes]
U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, /* reset=*/ U8X8_PIN_NONE);
extern uint8_t oledBrightness;


const unsigned char* bitmap_icons[8] = {
  bitmap_icon_scanner,
  bitmap_icon_jammer,
  bitmap_icon_kill,
  bitmap_icon_ble_jammer,
  bitmap_icon_ble,
  bitmap_icon_wifi,
  bitmap_icon_bluetooth_classic,
  bitmap_icon_setting
};


const int NUM_ITEMS = 8;
const int MAX_ITEM_LENGTH = 20; 

char menu_items [NUM_ITEMS] [MAX_ITEM_LENGTH] = {
  { "Scanner" },
  { "WLAN Jammer" },
  { "Proto Kill" },
  { "BLE Jammer" },
  { "BLE Scan" },
  { "WiFi Scan" },
  { "BT Classic" },
  { "Setting" }
 };
 

#define BUTTON_UP_PIN 26 
#define BUTTON_SELECT_PIN 32
#define BUTTON_DOWN_PIN 33
#define BUTTON_BACK_PIN 14 // LEFT/BACK button (moved from GPIO25 to GPIO14).

static bool backWasDown = false;

int button_up_clicked = 0; 
int button_select_clicked = 0; 
int button_down_clicked = 0; 

int item_selected = 0; 

int item_sel_previous; 
int item_sel_next; 

int current_screen = 0;  


void configureNrf(RF24 &radio) {
  radio.begin();
  radio.setAutoAck(false);
  radio.stopListening();
  radio.setRetries(0, 0);
  radio.setPALevel(RF24_PA_MAX, true);
  radio.setDataRate(RF24_2MBPS);
  radio.setCRCLength(RF24_CRC_DISABLED);
}

// Show the selected main-menu item's existing icon by itself for 2 seconds.
// This is called only on entry from the main menu, never within submenus.
void showMenuImageTransition(uint8_t itemIndex) {
  if (itemIndex >= NUM_ITEMS) return;
  u8g2.clearBuffer();
  u8g2.drawXBMP(56, 24, 16, 16, bitmap_icons[itemIndex]);
  u8g2.sendBuffer();
  delay(2000);
}


void setup() {
  configureNrf(RadioA);
  configureNrf(RadioB);
  configureNrf(RadioC);

  EEPROM.begin(512); 
  oledBrightness = EEPROM.read(1);
  
  u8g2.begin();
  if (oledBrightness == 255) oledBrightness = 100;
  u8g2.setContrast(oledBrightness);
  settingSetup(); // Load the saved software settings before any scanner opens.
  u8g2.setBitmapMode(1);

  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_ncenB14_tr);
  const int16_t nameWidth = u8g2.getUTF8Width("WAVECORE X");
  u8g2.setCursor((128 - nameWidth) / 2, 25);
  u8g2.print("WAVECORE X");
  u8g2.setFont(u8g2_font_5x8_tr);
  const char *subtitle = "MULTI-PROTOCOL WIRELESS";
  const int16_t subtitleWidth = u8g2.getUTF8Width(subtitle);
  u8g2.setCursor((128 - subtitleWidth) / 2, 43);
  u8g2.print(subtitle);
  const char *subtitle2 = "ANALYSIS PLATFORM";
  const int16_t subtitle2Width = u8g2.getUTF8Width(subtitle2);
  u8g2.setCursor((128 - subtitle2Width) / 2, 54);
  u8g2.print(subtitle2);
  u8g2.sendBuffer();
  delay(2500);

  pinMode(BUTTON_UP_PIN, INPUT_PULLUP); 
  pinMode(BUTTON_SELECT_PIN, INPUT_PULLUP); 
  pinMode(BUTTON_DOWN_PIN, INPUT_PULLUP); 
  pinMode(BUTTON_BACK_PIN, INPUT_PULLUP); // LEFT/BACK input on GPIO14.
  backWasDown = (digitalRead(BUTTON_BACK_PIN) == LOW);

}


enum ActiveFeature : int8_t {
  FEATURE_NONE = -1,
  FEATURE_SCANNER = 0,
  FEATURE_WLAN_JAMMER = 1,
  FEATURE_PROTO_KILL = 2,
  FEATURE_BLE_JAMMER = 3,
  FEATURE_SETTINGS = 7
};

static ActiveFeature activeFeature = FEATURE_NONE;
static bool selectWasDown = false;
static bool upWasDown = false;
static bool downWasDown = false;
static bool backMenuOpen = false;
static uint32_t backMenuOpenedAt = 0;
static const uint32_t BACK_MENU_TIMEOUT_MS = 4000;

static void drawMainMenu() {
  item_sel_previous = item_selected - 1;
  if (item_sel_previous < 0) item_sel_previous = NUM_ITEMS - 1;
  item_sel_next = item_selected + 1;
  if (item_sel_next >= NUM_ITEMS) item_sel_next = 0;

  u8g2.clearBuffer();
  u8g2.drawXBMP(0, 22, 128, 21, bitmap_item_sel_outline);

  u8g2.setFont(u8g_font_7x14);
  u8g2.drawStr(25, 15, menu_items[item_sel_previous]);
  u8g2.drawXBMP(4, 2, 16, 16, bitmap_icons[item_sel_previous]);

  u8g2.setFont(u8g_font_7x14B);
  u8g2.drawStr(25, 37, menu_items[item_selected]);
  u8g2.drawXBMP(4, 24, 16, 16, bitmap_icons[item_selected]);

  u8g2.setFont(u8g_font_7x14);
  u8g2.drawStr(25, 59, menu_items[item_sel_next]);
  u8g2.drawXBMP(4, 46, 16, 16, bitmap_icons[item_sel_next]);

  u8g2.drawXBMP(120, 0, 8, 64, bitmap_scrollbar_background);
  u8g2.drawBox(125, 64 / NUM_ITEMS * item_selected, 3, 64 / NUM_ITEMS);
  u8g2.sendBuffer();
}

static void drawFeatureBackMenu() {
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x10_tf);
  u8g2.drawStr(0, 12, menu_items[(uint8_t)activeFeature]);
  u8g2.drawHLine(0, 16, 128);
  u8g2.setFont(u8g2_font_ncenB14_tr);
  u8g2.drawStr(18, 38, "> Back");
  u8g2.setFont(u8g2_font_5x7_tr);
  u8g2.drawStr(0, 53, "SELECT: Confirm Back");
  u8g2.drawStr(0, 63, "Wait 4s to resume");
  u8g2.sendBuffer();
}

static void startFeature(uint8_t selected) {
  showMenuImageTransition(selected);

  switch (selected) {
    case 0:
      activeFeature = FEATURE_SCANNER;
      scannerSetup();
      break;
    case 1:
      activeFeature = FEATURE_WLAN_JAMMER;
      jammerSetup();
      break;
    case 2:
      activeFeature = FEATURE_PROTO_KILL;
      blackoutSetup();
      break;
    case 3:
      activeFeature = FEATURE_BLE_JAMMER;
      blejammerSetup();
      break;
    case 4:
      runScannerMenu(SCANNER_KIND_BLE);
      activeFeature = FEATURE_NONE;
      break;
    case 5:
      runScannerMenu(SCANNER_KIND_WIFI);
      activeFeature = FEATURE_NONE;
      break;
    case 6:
      runScannerMenu(SCANNER_KIND_CLASSIC);
      activeFeature = FEATURE_NONE;
      break;
    case 7:
      activeFeature = FEATURE_SETTINGS;
      settingSetup();
      break;
    default:
      activeFeature = FEATURE_NONE;
      break;
  }
}

static void runActiveFeature() {
  switch (activeFeature) {
    case FEATURE_SCANNER:       scannerLoop(); break;
    case FEATURE_WLAN_JAMMER:   jammerLoop(); break;
    case FEATURE_PROTO_KILL:   blackoutLoop(); break;
    case FEATURE_BLE_JAMMER:    blejammerLoop(); break;
    case FEATURE_SETTINGS:
      settingLoop();
      if (settingBackRequested()) {
        activeFeature = FEATURE_NONE;
      }
      break;
    case FEATURE_NONE:
    default:
      break;
  }
}

static void stopActiveFeature() {
  switch (activeFeature) {
    case FEATURE_SCANNER:       scannerStop(); break;
    case FEATURE_WLAN_JAMMER:   jammerStop(); break;
    case FEATURE_PROTO_KILL:   blackoutStop(); break;
    case FEATURE_BLE_JAMMER:    blejammerStop(); break;
    case FEATURE_SETTINGS:
    case FEATURE_NONE:
    default:
      break;
  }
  activeFeature = FEATURE_NONE;
  backMenuOpen = false;
}

void loop() {
  const bool selectDown = (digitalRead(BUTTON_SELECT_PIN) == LOW);
  const bool upDown = (digitalRead(BUTTON_UP_PIN) == LOW);
  const bool downDown = (digitalRead(BUTTON_DOWN_PIN) == LOW);
  const bool selectPressed = selectDown && !selectWasDown;
  const bool upPressed = upDown && !upWasDown;
  const bool downPressed = downDown && !downWasDown;
  const bool backDown = (digitalRead(BUTTON_BACK_PIN) == LOW);
  const bool backPressed = backDown && !backWasDown;

  if (activeFeature == FEATURE_NONE) {
    if (upPressed) {
      item_selected = (item_selected - 1 + NUM_ITEMS) % NUM_ITEMS;
    } else if (downPressed) {
      item_selected = (item_selected + 1) % NUM_ITEMS;
    }

    if (selectPressed) {
      startFeature((uint8_t)item_selected);
    }

  } else if (activeFeature == FEATURE_SETTINGS) {
    runActiveFeature();
  } else if (activeFeature == FEATURE_SCANNER && backPressed) {
    // LEFT/BACK on GPIO14 exits the RF Scanner.
    stopActiveFeature();
  } else if (backMenuOpen) {
    if (selectPressed) {
      stopActiveFeature();
    } else if (millis() - backMenuOpenedAt >= BACK_MENU_TIMEOUT_MS) {
      // A short timeout lets the user dismiss the Back menu without leaving.
      backMenuOpen = false;
    } else {
      drawFeatureBackMenu();
    }
  } else if (selectPressed) {
    // Legacy feature screens without direct GPIO14 Back handling use this
    // Select-controlled overlay to expose a selectable Back item.
    backMenuOpen = true;
    backMenuOpenedAt = millis();
    drawFeatureBackMenu();
  } else {
    runActiveFeature();
    if (activeFeature == FEATURE_SCANNER && scannerTakeBackRequest()) {
      stopActiveFeature();
    }
  }

  if (activeFeature == FEATURE_NONE) {
    drawMainMenu();
  }
  settingServiceDisplayTimeout(upPressed || downPressed || selectPressed || backPressed);

  selectWasDown = selectDown;
  upWasDown = upDown;
  downWasDown = downDown;
  backWasDown = backDown;
}
