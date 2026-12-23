# WAVECORE X — Multi-Protocol Wireless Analysis & Jamming Platform

An ESP32-based, standalone 2.4 GHz wireless scanning and jamming platform integrating a 128×64 SSD1306 OLED interface, five-button tactile navigation, ESP32 Wi-Fi/BLE/Bluetooth Classic scanning, and three nRF24L01 radio transceiver modules supporting 2.4 GHz RF scanning and jamming.

![WAVECORE X Hardware Prototype](docs/images/hardware-prototype-boot.jpg)

---

## 1. Introduction

**WAVECORE X** is a self-contained embedded hardware and firmware project built on a 38-pin ESP32 development board with the Arduino framework (`ESP32 Core 2.0.11`). It combines passive spectrum observation, multi-protocol wireless scanning, active 2.4 GHz RF jamming modules, configurable scan management, and persistent settings inside a portable, menu-driven device requiring no external host computer during operation.

---

## 2. Project Overview

Modern IoT and embedded environments operate across crowded 2.4 GHz bands shared by Wi-Fi, Bluetooth Low Energy (BLE), Bluetooth Classic, and proprietary RF links. WAVECORE X brings wireless scanning, jamming, monitoring, and radio-control workflows together on a single microcontroller platform:

- **Standalone Embedded Operation:** Full boot splash screen, icon-based scrolling menu, sub-menus for scanning and jamming modes, and real-time graphical views rendered directly on a 0.96-inch SSD1306 OLED display.
- **Multi-Radio Hardware Architecture:** Combines the ESP32's integrated Wi-Fi/Bluetooth radios for scanning with three external nRF24L01 2.4 GHz transceivers connected over a shared SPI bus with independent `CE`/`CSN` control lines for RF scanning and jamming.
- **Structured Utility Layer:** A shared scanner framework provides timed scans, device counters, session statistics, a stopwatch, scheduled scans, live signal monitoring, and persistent scan history across Wi-Fi, BLE, and Bluetooth Classic modes.
- **Assembled Engineering Build:** Built on perfboard with 3.3 V power distribution, decoupling capacitors, and tactile navigation buttons, designed as a complete hardware-software portfolio project.

---

## 3. Key Features

### Platform & User Interface
1. **ESP32-Based Wireless Analysis & Jamming Platform** — Powered by a 38-pin NodeMCU ESP-32S class board running Arduino firmware targeted at ESP32 Core `2.0.11`.
2. **SSD1306 128×64 OLED Interface** — Driven via `U8g2` over hardware I²C with custom 16×16 menu icons for scanning and jamming modes, full-screen bitmaps, scrolling lists, progress displays, and adjustable contrast/power-save timeout.
3. **Five-Button Navigation System** — Tactile `UP`, `DOWN`, `LEFT/BACK`, `RIGHT`, and `SELECT` inputs using internal pull-up resistors (`INPUT_PULLUP`) for single-handed menu, scanning, jamming, and utility control.
4. **Three nRF24L01 Wireless Transceiver Modules** — Managed over a shared VSPI bus (`SCK`, `MISO`, `MOSI`) with dedicated `CE` and `CSN` lines per radio, supporting Radio A RF scanning and three-radio jamming operation.

### Scanning, Monitoring & Analytics
5. **2.4 GHz RF Scanning & Channel Analysis (`scanner.cpp`)** — Direct register-level nRF24L01 RPD (Received Power Detector) sweeps across 64 steps spanning RF channels 0–126 (2400–2526 MHz, 50 samples per channel) with a live rolling peak hit-percentage graph persisted in EEPROM, complementing the platform's jamming modules.
6. **Wi-Fi Scanning (`wifiscan.cpp`)** — Asynchronous station-mode network discovery (`WiFi.scanNetworks(true, true)`), including hidden SSIDs, displaying SSID, BSSID, RSSI (dBm), and channel (paired with the separate `WLAN Jammer` module in `jammer.cpp`).
7. **Bluetooth Low Energy Scanning (`blescan.cpp`)** — Active BLE scanning with GAP advertising payload parsing for complete (`0x09`) and shortened (`0x08`) local names, scrollable list view, address readout, and RSSI (paired with the separate `BLE Jammer` module in `blejammer.cpp`).
8. **Bluetooth Classic Scanning (`scannerutils.cpp`)** — BR/EDR inquiry discovery via `esp_gap_bt_api.h` with Extended Inquiry Response (EIR) device-name extraction (paired with Bluetooth Classic jamming mode inside `blejammer.cpp` and `blackout.cpp`).
9. **Signal Monitoring & Scan Utilities (`scannerutils.cpp`)** — Live per-device RSSI Signal Monitor, Device List viewer, Scan Timer (10 / 30 / 60 / 120 s or custom duration with pause/resume/reset), Device Counter (current, previously seen, and newly discovered; up to 80 tracked addresses in RAM), and integrated Stopwatch.
10. **Scan History, Statistics & Scheduling (`scannerutils.cpp`)** — Per-protocol session statistics (sessions, total devices, total/last duration), configurable Scan Scheduler (scan duration and repeat interval), and a persistent 20-entry ring-buffer Scan History per radio type stored in ESP32 NVS (`Preferences`, namespace `"nrfscan"`).
11. **Persistent Configuration Settings (`setting.cpp`)** — Menu-driven settings persisted via NVS (namespace `"wavecfg"`) and EEPROM:
    - OLED Brightness (0–100% in 10% steps)
    - Display Timeout (`Off`, `30 sec`, `60 sec`, `120 sec`)
    - Default Scan Duration (`10 sec`, `30 sec`, `60 sec`, `120 sec`)
    - Refresh Interval (`250 ms`, `500 ms`, `1000 ms`, `2000 ms`)
    - Device List Limit (`16`, `32`, `48`, `64`)
    - Scan History (`ON` / `OFF`)
    - Restore Defaults with confirmation prompt

### Active 2.4 GHz RF Jamming Modules
12. **BLE / Bluetooth Jammer (`blejammer.cpp`)** — Drives the three nRF24L01 radios across selectable `Deactive`, `BLE`, and `Bluetooth` jamming modes while reporting per-radio hardware connectivity (`isChipConnected()`) on the OLED.
13. **Proto Kill / Multi-Protocol RF Jammer (`blackout.cpp`)** — Coordinates the three nRF24L01 modules across `WiFi`, `RC`, `BLE`, and `Bluetooth` channel tables with an on-screen active/deactive jamming indicator and dedicated XBM mode graphics.
14. **WLAN Jammer (`jammer.cpp`)** — Three-radio 2.4 GHz Wi-Fi jamming control interface (channels 1–14) with selectable RF24 data rate (`250KBPS`, `1MBPS`, `2MBPS`) and PA level (`MIN`, `LOW`, `HIGH`, `MAX`).

> Refer to the [Responsible-Use Notice](#14-responsible-use-notice) below regarding authorized operation of active RF jamming features.

---

## 4. System Architecture

WAVECORE X uses a modular Arduino sketch structure centered on `WAVECORE_X.ino`, which coordinates menu routing, display rendering, button input, and transitions between wireless scanning modules, jamming modules, shared scanner utilities, and persistent settings.

```mermaid
flowchart TB
    subgraph UI["User Interface Layer"]
        BTN["5× Push Buttons<br/>(INPUT_PULLUP)"]
        OLED["SSD1306 128×64 OLED<br/>(U8g2 / Hardware I²C)"]
    end

    subgraph CORE["ESP32 Core (Arduino 2.0.11)"]
        MAIN["WAVECORE_X.ino<br/>Menu & Feature Router"]
        SET["setting.cpp<br/>Settings (NVS + EEPROM)"]
        UTIL["scannerutils.cpp<br/>Timer, Stats, Scheduler,<br/>Signal Monitor, History"]
        WIFI["wifiscan.cpp<br/>Wi-Fi Scan"]
        BLE["blescan.cpp<br/>BLE Scan"]
        BTC["BT Classic<br/>(ESP GAP BT Inquiry)"]
        RFSCAN["scanner.cpp<br/>2.4 GHz RPD Scanner"]
        TX["jammer.cpp · blejammer.cpp<br/>blackout.cpp<br/>(WLAN / BLE / Proto Kill Jamming)"]
    end

    subgraph HW["Radio Hardware"]
        INT["ESP32 Integrated<br/>2.4 GHz Wi-Fi & BT/BLE"]
        RA["nRF24L01 Radio A<br/>(CE: 5, CSN: 17)"]
        RB["nRF24L01 Radio B<br/>(CE: 16, CSN: 4)"]
        RC["nRF24L01 Radio C<br/>(CE: 15, CSN: 2)"]
    end

    BTN --> MAIN
    MAIN --> OLED
    MAIN --> SET
    MAIN --> UTIL
    MAIN --> RFSCAN
    MAIN --> TX
    UTIL --> WIFI
    UTIL --> BLE
    UTIL --> BTC
    WIFI --> INT
    BLE --> INT
    BTC --> INT
    RFSCAN --> RA
    TX --> RA
    TX --> RB
    TX --> RC
```

---

## 5. Hardware Components

| Quantity | Component | Specification / Role |
| :---: | --- | --- |
| 1 | ESP32 Development Board | 38-pin NodeMCU ESP-32S class module (Wi-Fi + BLE + BT Classic scanning) |
| 3 | nRF24L01 / nRF24L01+ Transceivers | 2.4 GHz SPI RF modules for RF scanning and jamming (Radio A, Radio B, Radio C) |
| 1 | SSD1306 OLED Display | 0.96-inch, 128×64 resolution, I²C interface (`VCC`, `GND`, `SCL`, `SDA`) |
| 5 | Tactile Push Buttons | Momentary switches wired to `GND` (internal `INPUT_PULLUP`) |
| 3 | Electrolytic Capacitors (10 µF) | Power-rail decoupling across each nRF24L01 `VCC`/`GND` |
| 1 | Perfboard & Wiring | Breadboard/perfboard assembly with 3.3 V distribution and common ground |
| 1 | USB Data Cable | Firmware flashing, 5 V USB power input, and `115200` baud serial output |

> **Power Note:** Supply all nRF24L01 modules strictly with **3.3 V** (never 5 V). Keep decoupling capacitors soldered directly across `VCC` and `GND` near each module for stable RF scanning and jamming operation.

---

## 6. Pin Configuration

All pin assignments below match the firmware source code directly.

### SSD1306 OLED Display (Hardware I²C)

Initialized with `U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE);`:

| OLED Pin | ESP32 GPIO | Function |
| --- | --- | --- |
| `VCC` | `3V3` | 3.3 V supply |
| `GND` | `GND` | Common ground |
| `SDA` | `GPIO 21` | Default ESP32 hardware I²C data |
| `SCL` | `GPIO 22` | Default ESP32 hardware I²C clock |

### nRF24L01 Transceivers (Shared VSPI Bus)

Shared SPI lines (`SPI.begin(18, 19, 23, 17)` in `scanner.cpp`):

| SPI Signal | ESP32 GPIO | Connected Modules |
| --- | --- | --- |
| `SCK` | `GPIO 18` | Radio A, Radio B, Radio C |
| `MISO` | `GPIO 19` | Radio A, Radio B, Radio C |
| `MOSI` | `GPIO 23` | Radio A, Radio B, Radio C |
| `IRQ` | Not Connected | Unused in firmware |

Per-radio control pins:

| Module | `CE` GPIO | `CSN` GPIO | Role / Active Firmware Modules |
| --- | --- | --- | --- |
| **Radio A / 1** | `GPIO 5` | `GPIO 17` | RF scanning & jamming (`scanner.cpp`, `jammer.cpp`, `blejammer.cpp`, `blackout.cpp`) |
| **Radio B / 2** | `GPIO 16` | `GPIO 4` | Jamming (`jammer.cpp`, `blejammer.cpp`, `blackout.cpp`) |
| **Radio C / 3** | `GPIO 15` | `GPIO 2` | Jamming (`jammer.cpp`, `blejammer.cpp`, `blackout.cpp`) |

### Push Buttons (`INPUT_PULLUP`, Active `LOW`)

Primary platform navigation (`WAVECORE_X.ino`, `setting.cpp`, `scanner.cpp`, `wifiscan.cpp`, `blescan.cpp`, `scannerutils.cpp`):

| Button | ESP32 GPIO | Function |
| --- | --- | --- |
| `UP` | `GPIO 26` | Move up / increment / reset |
| `DOWN` | `GPIO 33` | Move down / decrement |
| `SELECT` | `GPIO 32` | Confirm / open details / toggle / start-pause |
| `LEFT / BACK` | `GPIO 14` | Navigate back / cancel / exit |
| `RIGHT` | `GPIO 27` | Forward / pause-resume / view details (scanner utilities) |

Jamming-module button definitions retained from source:

| Module | Defined Pins | Role |
| --- | --- | --- |
| `jammer.cpp` | `BT1: 33`, `BT2: 26`, `BT3: 27`, `BT4: 25` | Channel, jamming toggle, data rate, PA level |
| `blejammer.cpp` | `MODE_BUTTON: 26` | Cycle `Deactive` / `BLE` / `Bluetooth` jamming mode |
| `blackout.cpp` | `MODE_BUTTON: 25`, `MODE_BUTTON1: 27`, `MODE_BUTTON2: 26` | Previous mode, next mode, active/deactive jamming toggle |

---

## 7. Software Requirements and Dependencies

### Platform & Toolchain

| Requirement | Version / Source | Notes |
| --- | --- | --- |
| **Arduino IDE** | 1.8.x or 2.x | IDE / compiler toolchain |
| **ESP32 Board Package** | `esp32` by Espressif Systems — **`2.0.11`** | Required target core |

### Required External Arduino Libraries

Install **only** these two external libraries via the Arduino Library Manager:

| Library | Author | Header |
| --- | --- | --- |
| RF24 | TMRh20 | `RF24.h` |
| U8g2 | olikraus | `U8g2lib.h` |

> **Framework-Provided Headers:** ESP32 headers such as `WiFi.h`, `BLEDevice.h`, `EEPROM.h`, and `Preferences.h` (as well as `SPI.h`, `Wire.h`, and the ESP-IDF Bluetooth/Wi-Fi APIs) are included with the **ESP32 Arduino Core (`2.0.11`)** framework and do **not** require separate library installation.

---

## 8. Project Folder Structure

```text
WAVECORE-X/
├── .gitignore
├── README.md
├── docs/
│   ├── WAVECORE_X_demo_muted_compressed.mp4 # Demonstration video
│   └── images/
│       ├── architecture-block-diagram.png   # High-level conceptual block diagram
│       ├── board-illustration.webp          # Stylized perfboard layout illustration
│       ├── circuit-diagram-dual-nrf.png     # 38-pin ESP-32S wiring diagram (dual-radio revision)
│       ├── hardware-prototype-boot.jpg      # Assembled prototype (OLED Wi-Fi icon screen)
│       └── hardware-prototype-top.jpg       # Assembled prototype (OLED Proto Kill icon screen)
└── WAVECORE_X/                              # Main Arduino sketch directory
    ├── WAVECORE_X.ino                       # Entry point, splash screen, menu & module router
    ├── blackout.cpp / blackout.h            # Proto Kill multi-protocol RF jamming module
    ├── blejammer.cpp / blejammer.h          # BLE / Bluetooth jamming module
    ├── blescan.cpp / blescan.h              # Active BLE scanner
    ├── icon.h                               # PROGMEM XBM UI icons and graphics
    ├── jammer.cpp / jammer.h                # WLAN jamming module (3 radios)
    ├── scanner.cpp / scanner.h              # 2.4 GHz nRF24L01 RPD scanner & graph
    ├── scannerutils.cpp / scannerutils.h    # Shared scanner menu, BT Classic, history & scheduler
    ├── setting.cpp / setting.h              # Persistent system settings (EEPROM + NVS)
    └── wifiscan.cpp / wifiscan.h            # Asynchronous Wi-Fi scanner
```

---

## 9. Hardware Photographs and Circuit Diagrams

### Assembled Hardware Prototype

| Wi-Fi Mode Icon View | Proto Kill Mode Icon View |
| :---: | :---: |
| ![WAVECORE X prototype showing Wi-Fi icon on OLED](docs/images/hardware-prototype-boot.jpg) | ![WAVECORE X prototype showing Proto Kill skull icon on OLED](docs/images/hardware-prototype-top.jpg) |

*Assembled perfboard prototype showing the 38-pin ESP32 module, SSD1306 128×64 OLED display, five-button cross layout, and external nRF24L01+PA+LNA modules with SMA antennas.*

### Circuit Diagram & Layout Reference

![ESP32 38-Pin Wiring Diagram](docs/images/circuit-diagram-dual-nrf.png)

*38-pin NodeMCU ESP-32S wiring diagram illustrating the SSD1306 OLED (`IO21`/`IO22`), five push buttons (`IO14`/`IO26`/`IO27`/`IO32`/`IO33`), and dual nRF24L01 connections (`IO5`/`IO17` and `IO16`/`IO4`). For the full three-radio scanning and jamming firmware configuration, connect Radio C to `CE = GPIO 15` and `CSN = GPIO 2` sharing `SCK=18`, `MISO=19`, and `MOSI=23`.*

### Conceptual System & Board Illustrations

| Stylized Perfboard Layout | High-Level Block Diagram |
| :---: | :---: |
| ![Board layout illustration](docs/images/board-illustration.webp) | ![Conceptual system block diagram](docs/images/architecture-block-diagram.png) |

*Note: The prototype photographs and wiring schematic reflect the earlier dual-radio build layout, while the current firmware baseline in `WAVECORE_X/` supports three nRF24L01 transceiver modules for RF scanning and jamming.*

---

## 10. Demonstration Video

[Watch the WAVECORE X Demonstration](docs/WAVECORE_X_demo_muted_compressed.mp4)

---

## 11. Installation and Setup

1. **Install Arduino IDE** (version 1.8.x or 2.x).
2. **Configure the ESP32 Boards Manager URL** in **File → Preferences → Additional Boards Manager URLs**:
   ```text
   https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json
   ```
3. **Install ESP32 Core `2.0.11`:**
   - Go to **Tools → Board → Boards Manager…**
   - Search for `esp32` by Espressif Systems.
   - Select version **`2.0.11`** and install it.
4. **Install Required Libraries:**
   - Open **Sketch → Include Library → Manage Libraries…**
   - Install **U8g2** (by olikraus).
   - Install **RF24** (by TMRh20).
5. **Open the Firmware Sketch:**
   - Clone or download the repository.
   - Open `WAVECORE_X/WAVECORE_X.ino` in Arduino IDE so all `.cpp` and `.h` modules load together as project tabs.

---

## 12. Compilation and Uploading Instructions

1. Connect the 38-pin ESP32 board to your computer using a USB data cable.
2. In Arduino IDE, select **Tools → Board → esp32 → ESP32 Dev Module** (or **NodeMCU-32S**).
3. Select the active COM / serial port under **Tools → Port**.
4. Select a partition scheme with sufficient application space for Wi-Fi, BLE, and Bluetooth Classic scanning, the three-radio jamming modules, and U8g2 (for example, **Huge APP (3MB No OTA/1MB SPIFFS)**).
5. Click **Verify** to compile the firmware against ESP32 Core `2.0.11`.
6. Click **Upload** to flash the board (hold the `BOOT` button on the ESP32 if prompted to enter flashing mode).
7. Optionally open **Tools → Serial Monitor** at **`115200` baud** to view serial output.

---

## 13. Technical Implementation Highlights

- **Direct nRF24L01 Register-Level RF Sweeping:** `scanner.cpp` configures and reads `_NRF24_CONFIG`, `_NRF24_EN_AA`, `_NRF24_RF_CH`, `_NRF24_RF_SETUP`, and `_NRF24_RPD` directly over SPI at 16 MHz (`SPI_MODE0`, `MSBFIRST`), performing 50 RPD samples per channel across 64 frequency steps.
- **Three-Radio nRF24L01 Architecture:** `WAVECORE_X.ino`, `jammer.cpp`, `blejammer.cpp`, and `blackout.cpp` manage three independent `RF24` instances over the shared VSPI bus (`CE/CSN` pairs `5/17`, `16/4`, `15/2`) for WLAN, BLE, Bluetooth, and Proto Kill jamming modules.
- **Dual-Layer Non-Volatile Persistence:** Combines **EEPROM** (512-byte allocation storing OLED contrast at address `1` and the 128-byte RF scanner graph buffer starting at address `2`) with **ESP32 NVS (`Preferences`)** for structured settings (`"wavecfg"`) and packed binary scan history ring buffers (`"nrfscan"`).
- **Non-Blocking Multi-Protocol Scanning:** Wi-Fi discovery runs asynchronously (`WiFi.scanNetworks(true, true)`), BLE uses an active scan with completion callback and manual GAP advertising payload decoding, and Bluetooth Classic uses `esp_bt_gap_cb_event_t` with EIR name parsing—keeping the UI responsive to `BACK` and menu controls during scans.
- **Unified Scanner Utility Engine:** `scannerutils.cpp` encapsulates shared RAM device storage (up to 64 entries per protocol), address tracking (up to 80 unique addresses), scan statistics, a timer/scheduler state machine, and RSSI signal monitoring behind a single reusable menu interface (`runScannerMenu`).
- **PROGMEM Graphics & OLED Power Management:** UI icons (`16×16`) and full-screen overlays (`128×64`) are stored in flash memory via `PROGMEM` in `icon.h` to conserve RAM. `settingServiceDisplayTimeout()` automatically engages `u8g2.setPowerSave(1)` after the configured inactivity period and wakes the screen on any button press.
- **Multi-Radio Coexistence Management:** `scannerSuspendBluetoothForRf()` and `esp_wifi_stop()` suspend competing integrated radios when entering nRF24L01 RF scanning and jamming workflows.

---

## 14. Responsible-Use Notice

WAVECORE X is documented and published strictly for **educational, academic, and authorized wireless engineering research** in controlled environments. Alongside passive Wi-Fi, BLE, Bluetooth Classic, and 2.4 GHz RF scanning, the firmware includes active 2.4 GHz RF jamming modules (`jammer.cpp`, `blejammer.cpp`, and `blackout.cpp`). Unauthorized RF jamming or transmission outside permitted power levels and shielded test environments is prohibited by telecommunications regulations in most jurisdictions. Users are solely responsible for ensuring full compliance with all applicable local laws and spectrum regulations.

---

## 15. Acknowledgements

- **Yellow Purple (YouTube)** — Initial project reference; the hardware and firmware implementation presented here were subsequently reworked and expanded for WAVECORE X.
- **Espressif Systems** — `arduino-esp32` Core (`2.0.11`), ESP-IDF Wi-Fi, BLE, and Bluetooth Classic APIs.
- **olikraus** — [U8g2](https://github.com/olikraus/u8g2) monochrome graphics library for SSD1306 OLED displays.
- **TMRh20** — [RF24](https://github.com/nRF24/RF24) driver library for nRF24L01(+) 2.4 GHz transceivers.
- **Open-Source Embedded Community** — Reference documentation and design patterns for ESP32 multi-protocol wireless scanning and RF experimentation.
