
   
#ifndef scanner_H
#define scanner_H

#include <SPI.h>
#include <Wire.h>
#include <U8g2lib.h>
#include "esp_bt.h"
#include "esp_wifi.h"
void scannerSetup();
void scannerLoop();
void scannerStop();
bool scannerTakeBackRequest();

#endif
