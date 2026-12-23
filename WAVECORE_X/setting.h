#ifndef WAVECORE_SETTING_H
#define WAVECORE_SETTING_H

#include <Arduino.h>
#include <U8g2lib.h>

void settingSetup();
void settingLoop();
bool settingBackRequested();

// Shared software settings used by the scanner modules.
uint32_t settingDisplayTimeoutMs();
uint32_t settingDefaultScanDurationMs();
uint32_t settingScanRefreshIntervalMs();
uint8_t settingMaxDeviceListSize();
bool settingHistoryEnabled();
void settingServiceDisplayTimeout(bool userActivity);

#endif
