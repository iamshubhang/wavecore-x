#ifndef NRFBOX_SCANNERUTILS_H
#define NRFBOX_SCANNERUTILS_H

#include <Arduino.h>
#include <BLEDevice.h>

enum ScannerKind : uint8_t {
  SCANNER_KIND_WIFI = 0,
  SCANNER_KIND_BLE = 1,
  SCANNER_KIND_CLASSIC = 2
};

void runScannerMenu(ScannerKind kind);

// Called by the existing scanner modules to feed their completed results
// into the shared RAM counters, statistics and persistent history.
void scannerBeginSession(ScannerKind kind);
void scannerEnsureBleInitialized();
void scannerPrepareBleScan(BLEScan *scan);
String scannerGetBleDeviceName(BLEAdvertisedDevice &device);
void scannerEnsureClassicInitialized();
void scannerSuspendBluetoothForRf();
void scannerRecordWiFiResults();
void scannerRecordBleResults(BLEScanResults &results);
void scannerFinalizeSession();

#endif
