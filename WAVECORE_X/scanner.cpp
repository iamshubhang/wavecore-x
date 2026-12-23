

#include <EEPROM.h> // Include EEPROM library
#include <Arduino.h> 
#include "scanner.h"
#include "scannerutils.h"

extern U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2;
#define CE  5
#define CSN 17
#define BUTTON_BACK_PIN 14

#define CHANNELS  64
int channel[CHANNELS];

int line;
char grey[] = " .:-=+*aRW";

#define _NRF24_CONFIG      0x00
#define _NRF24_EN_AA       0x01
#define _NRF24_RF_CH       0x05
#define _NRF24_RF_SETUP    0x06
#define _NRF24_RPD         0x09

#define EEPROM_ADDRESS_SENSOR_ARRAY 2 

byte sensorArray[129];
static bool backRequestedDuringSweep = false;

unsigned long lastSaveTime = 0; 
const unsigned long saveInterval = 5000; 

byte getRegister(byte r) {
  byte c;
  digitalWrite(CSN, LOW);
  SPI.transfer(r & 0x1F);
  c = SPI.transfer(0);
  digitalWrite(CSN, HIGH);
  return c;
}

void setRegister(byte r, byte v) {
  digitalWrite(CSN, LOW);
  SPI.transfer((r & 0x1F) | 0x20);
  SPI.transfer(v);
  digitalWrite(CSN, HIGH);
}

void powerUp(void) {
  setRegister(_NRF24_CONFIG, getRegister(_NRF24_CONFIG) | 0x02);
  delayMicroseconds(130);
}

void powerDown(void) {
  setRegister(_NRF24_CONFIG, getRegister(_NRF24_CONFIG) & ~0x02);
}

void enable(void) {
  digitalWrite(CE, HIGH);
}

void disable(void) {
  digitalWrite(CE, LOW);
}

void setRX(void) {
  setRegister(_NRF24_CONFIG, getRegister(_NRF24_CONFIG) | 0x01);
  enable();
  delayMicroseconds(100);
}

bool scanChannels(void) {
  disable();

  memset(channel, 0, sizeof(channel));

  const int samplesPerChannel = 50;

  for (int i = 0; i < CHANNELS; i++) {
    setRegister(_NRF24_RF_CH, (128 * i) / CHANNELS);

    for (int j = 0; j < samplesPerChannel; j++) {
      if (digitalRead(BUTTON_BACK_PIN) == LOW) {
        backRequestedDuringSweep = true;
        disable();
        return false;
      }
      setRX();
      delayMicroseconds(100);
      disable();
      channel[i] += getRegister(_NRF24_RPD);
    }

    channel[i] = (channel[i] * 100) / samplesPerChannel;
  }
  return true;
}


void outputChannels(void) {
  int peakPercent = 0;
  int peakIndex = 0;

  for (int i = 0; i < CHANNELS; i++) {
    if (channel[i] > peakPercent) {
      peakPercent = channel[i];
      peakIndex = i;
    }
  }

  // Each channel value is the percentage of 50 RPD samples that detected
  // energy above the nRF24L01 RPD threshold during this sweep.
  if (peakPercent < 0) peakPercent = 0;
  if (peakPercent > 100) peakPercent = 100;
  const uint8_t drawHeight = (uint8_t)map(peakPercent, 0, 100, 0, 30);

  for (int i = 126; i > 0; --i) sensorArray[i] = sensorArray[i - 1];
  sensorArray[0] = drawHeight;

  char summary[28];
  const int rfChannel = (128 * peakIndex) / CHANNELS;
  snprintf(summary, sizeof(summary), "Peak %d%%  CH %d %dMHz", peakPercent, rfChannel, 2400 + rfChannel);

  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_5x7_tr);
  u8g2.drawStr(0, 7, "RPD HIT RATE / LEFT: BACK");
  u8g2.drawStr(0, 16, summary);

  // Y-axis is the peak per-channel RPD hit percentage for each sweep.
  u8g2.drawStr(0, 27, "100%");
  u8g2.drawStr(8, 54, "0");
  u8g2.drawLine(24, 22, 24, 54);
  u8g2.drawLine(24, 54, 127, 54);
  u8g2.drawHLine(24, 38, 103);

  // X-axis is time: older sweeps on the left, newest sweep on the right.
  for (uint8_t i = 0; i < 128; ++i) {
    const int x = 127 - i * 103 / 127;
    const int height = sensorArray[i] > 30 ? 30 : sensorArray[i];
    if (height) u8g2.drawVLine(x, 54 - height, height);
  }
  u8g2.drawStr(24, 63, "OLDER");
  u8g2.drawStr(99, 63, "NOW");
  u8g2.sendBuffer();
}

void loadPreviousGraph() {
  EEPROM.begin(512); 
  for (byte i = 0; i < 128; i++) {
    sensorArray[i] = EEPROM.read(EEPROM_ADDRESS_SENSOR_ARRAY + i);
  }
  EEPROM.end(); 
}

void saveGraphToEEPROM() {
  EEPROM.begin(512); 
  for (byte i = 0; i < 128; i++) {
    EEPROM.write(EEPROM_ADDRESS_SENSOR_ARRAY + i, sensorArray[i]);
  }
  EEPROM.commit(); 
  EEPROM.end();    
}

void scannerSetup() {
  Serial.begin(115200);
  pinMode(BUTTON_BACK_PIN, INPUT_PULLUP);
  backRequestedDuringSweep = false;

  scannerSuspendBluetoothForRf();
  // Stop Wi-Fi radio activity but keep the Arduino Wi-Fi driver initialized
  // so the Wi-Fi scanner can restart it normally when selected later.
  esp_wifi_stop();
  
  for (byte count = 0; count < 128; count++) {
    sensorArray[count] = 0;
  }

  SPI.begin(18, 19, 23, 17);
  SPI.setDataMode(SPI_MODE0);
  SPI.setFrequency(16000000);
  SPI.setBitOrder(MSBFIRST);

  pinMode(CE, OUTPUT);
  pinMode(CSN, OUTPUT);

  disable();

  powerUp();
  setRegister(_NRF24_EN_AA, 0x0);
  setRegister(_NRF24_RF_SETUP, 0x0F);

  loadPreviousGraph();
}

void scannerStop() {
  disable();
  powerDown();
  digitalWrite(CSN, HIGH);
}

void scannerLoop() {
  if (!scanChannels()) return;
  outputChannels();

  // Save the graph to EEPROM every 5 seconds
  if (millis() - lastSaveTime > saveInterval) {
    saveGraphToEEPROM();
    lastSaveTime = millis();
  }
}


bool scannerTakeBackRequest() {
  const bool requested = backRequestedDuringSweep;
  backRequestedDuringSweep = false;
  return requested;
}
