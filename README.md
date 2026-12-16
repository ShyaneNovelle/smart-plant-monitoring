# Smart Plant Monitoring System (ESP32 + FreeRTOS)

[![Platform](https://img.shields.io/badge/Platform-ESP32--WROOM-blue?logo=espressif&logoColor=white)](https://www.espressif.com/)
[![Framework](https://img.shields.io/badge/Framework-ESP--IDF-E7352C?logo=espressif&logoColor=white)](https://docs.espressif.com/projects/esp-idf/)
[![RTOS](https://img.shields.io/badge/RTOS-FreeRTOS-00979D)](https://www.freertos.org/)
[![Build Tool](https://img.shields.io/badge/Build-PlatformIO-FF7F00?logo=platformio&logoColor=white)](https://platformio.org/)
[![Tests](https://img.shields.io/badge/Tests-Unity%20%2B%20cppcheck-success)](https://github.com/ThrowTheSwitch/Unity)

An event-driven IoT plant monitoring node built on the **ESP32-WROOM** using **ESP-IDF** (`framework = espidf`) and **FreeRTOS**. The firmware samples ambient temperature, relative humidity, and soil moisture on a deterministic 5-second schedule, filters transient noise via 3-sample hysteresis, and dispatches TLS-encrypted alerts with SNTP timestamps across Gmail, Telegram, and Discord.

**Authors:** Shyane Novelle R. Canayan
             Miche Louie B. Acompañado
             Emmery Mendoza   
**Course:** BCA152 – Microcontrollers | Mindanao State University – Iligan Institute of Technology  
**Instructor:** Asst. Prof. Paul Rodolf P. Castor, M.Sc.

---

## Table of Contents
- [Key Features](#key-features)
- [Bench Prototype](#bench-prototype)
- [Hardware & Pinout](#hardware--pinout)
- [System Architecture & Design Decisions](#system-architecture--design-decisions)
- [Getting Started & Reproducing the Demo](#getting-started--reproducing-the-demo)
- [Repository Layout](#repository-layout)
- [Documentation & Guides](#documentation--guides)

---

## Key Features
- **Deterministic 5-Second Sampling:** `vTaskDelayUntil()` keeps sensor acquisition locked to a 5.0 s cadence regardless of Wi-Fi or TLS latency.
- **Fault-Tolerant Sensing:** Validates DHT11 timing handshake, 8-bit checksum, and plausibility bounds (`0–60 °C`, `5–100%` RH) before queuing.
- **3-Sample Hysteresis & Cooldown:** Prevents false alerts from transient noise and limits alert frequency (`15 s` in `DEMO_MODE`; `900 s` in standard operation).
- **Multi-Channel TLS Alerts:** Dispatches SNTP-timestamped (`PST-8`) notifications sequentially over Gmail SMTP (Port 465), Telegram Bot API, and Discord Webhook with exponential backoff.
- **Automated Verification:** Includes `cppcheck` static analysis and host-native Unity unit tests (`test/test_plant_logic.c`).

---

## Bench Prototype

![Hardware Prototype](docs/results/hardware_setup.jpg)

*ESP32-WROOM wired on a breadboard with a 3-pin DHT11 digital temperature/humidity module (`GPIO27`) and a rotary potentiometer (`GPIO34`) used for controlled dry/normal/wet moisture calibration and state testing.*

---

## Hardware & Pinout

| Module | Signal / Pin | ESP32 GPIO | Notes |
| :--- | :--- | :--- | :--- |
| **ESP32-WROOM** (`esp32dev`) | USB / 2.4 GHz Wi-Fi | — | Powered via USB; common ground across breadboard rails |
| **DHT11** (Temp & RH) | `DATA` (`S`) | `GPIO27` (`D27`) | Open-drain single-wire protocol with internal pull-up enabled |
| **DHT11** Power | `VCC` / `GND` | `3V3` / `GND` | 1.5 s stabilization delay after cold boot; 8-bit checksum verified |
| **Potentiometer** (Moisture Sim) | `WIPER` (`AOUT`) | `GPIO34` (`ADC1_CH6`) | 12-bit ADC (`0–4095`), 16x oversampled; ADC1 chosen to avoid Wi-Fi ADC2 contention |
| **Potentiometer** Power | `VCC` / `GND` | `3V3` / `GND` | Simulates dry (`< 30%`), normal (`30%–70%`), and wet (`> 70%`) soil conditions |

---

## System Architecture & Design Decisions

Rather than relying on a blocking Arduino-style `loop()`, the firmware separates hardware acquisition, state evaluation, and network I/O into three FreeRTOS tasks synchronized through **queues** (`sensor_queue`, `alert_queue`) and a **Wi-Fi Event Group**:

```text
[DHT11 + Potentiometer]
        │
        ▼  (every 5.0 s via vTaskDelayUntil)
  sensor_task (Prio 5) ──► validates checksum & bounds ──► [sensor_queue]
                                                                 │
  notification_task (Prio 3) ◄── [alert_queue] ◄── monitoring_task (Prio 4)
        │                                             (3-sample hysteresis + cooldown)
        ├──► Gmail SMTP (Implicit TLS, Port 465)
        ├──► Telegram Bot API (HTTPS POST)
        └──► Discord Webhook (HTTPS POST)
```

* **Deterministic Sensing (`sensor_task`, Priority 5):** Uses `vTaskDelayUntil()` so sampling stays locked to a 5.0-second cadence regardless of network latency. Readings that fail the DHT11 timing handshake, checksum check, or plausibility bounds (`0–60 °C`, `5–100%` RH) are rejected immediately instead of propagating stale or zeroed values.
* **Noise Filtering & Cooldown (`monitoring_task`, Priority 4):** Converts the 16-sample averaged ADC value (`0–4095`) linearly to `0.0%–100.0%` moisture and classifies states into **`DRY`** (`< 30%`), **`NORMAL`** (`30%–70%`), and **`WET`** (`> 70%`). A state change must hold across **3 consecutive valid readings (15 s)** before triggering an alert, and a cooldown timer (`15 s` in `DEMO_MODE`; `900 s` / 15 min in standard operation) prevents alert flooding.
* **Non-Blocking TLS Dispatch (`notification_task`, Priority 3):** Waits for Wi-Fi connectivity and SNTP clock sync (`PST-8`), then sends alerts sequentially across each service with mbedTLS X.509 certificate verification enabled and a 3-attempt exponential backoff on transient socket failures. Sequential dispatch keeps peak mbedTLS heap usage well within ESP32 SRAM limits.

### Communication Channels
* **Gmail:** Authenticated SMTP over implicit TLS (`smtp.gmail.com:465`) using Base64 `AUTH LOGIN` and a 16-character Google App Password.
* **Telegram:** HTTPS `POST` to the Telegram Bot API (`/sendMessage`) verified against the ESP-IDF certificate bundle.
* **Discord Webhook:** HTTPS `POST` webhook delivery implemented as an accessible third external channel (raised with the course instructor due to X API's paid usage tiers and Meta WhatsApp Cloud API's business verification requirements).

---

## Getting Started & Reproducing the Demo

### 1. Development Environment
* **IDE:** Visual Studio Code with PlatformIO extension
* **Platform & Framework:** `platform = espressif32`, `board = esp32dev`, `framework = espidf`
* **Serial Monitor:** `115200` baud
* **Verification Tools:** `cppcheck` (`pio check`) and Unity (`throwtheswitch/Unity`)

### 2. Configure Local Credentials
Credentials are kept out of version control via `.gitignore`. Create your local `include/secrets.h` from the sanitized template:

```bash
git clone https://github.com/ShyaneNovelle/smart-plant-monitoring.git
cd smart-plant-monitoring
cp config.example include/secrets.h
```

Edit `include/secrets.h` and fill in your Wi-Fi credentials, Gmail sender/recipient and App Password, Telegram Bot Token/Chat ID, and Discord Webhook URL.

### 3. Build, Flash, and Monitor
```bash
pio run -e esp32dev -t upload
pio device monitor -b 115200
```

### 4. Reproducing Test Scenarios on the Bench
1. **Boot & Periodic Acquisition (`T1`):** After flashing, verify Wi-Fi IP assignment, SNTP time sync, and steady 5.0-second `SENSOR_TASK` readings in the serial log. Once 3 consecutive valid samples are recorded (`15 s`), an initial status report dispatches to Gmail, Telegram, and Discord.
2. **State Transitions & Hysteresis (`T2`, `T4`):** Rotate the potentiometer wiper into `< 30%` (`DRY`), `30%–70%` (`NORMAL`), or `> 70%` (`WET`) and hold for 3 consecutive cycles (`~15 s`). Confirm `MONITOR_TASK` logs `streak=3/3 | Notify=YES` and delivers the transition alert.
3. **Sensor Fault Rejection (`T3`):** Unplug the DHT11 `DATA` jumper (`GPIO27`) for one cycle. Confirm `SENSOR_TASK` flags `ESP_ERR_TIMEOUT` and drops the sample without issuing a false normal report, then reconnect the wire.
4. **Wi-Fi Drop & Recovery (`T5`):** Toggle off the Wi-Fi hotspot briefly; verify local 5-second sensor sampling continues uninterrupted and reconnects automatically once the hotspot returns.

### 5. Static Analysis & Unit Tests
```bash
# Run cppcheck static analysis
pio check -e esp32dev --skip-packages

# Run host-native Unity unit tests (calibration, thresholds, hysteresis, payload formatting)
pio test -e native
```

---

## Repository Layout

```text
smart-plant-monitoring/
├── .gitignore                 # Ignores .pio/ build output and include/secrets.h
├── CMakeLists.txt             # Top-level ESP-IDF project CMake configuration
├── platformio.ini             # PlatformIO environments (esp32dev + native unit tests)
├── sdkconfig.defaults         # Default ESP-IDF SDK flags
├── config.example             # Sanitized credential template
├── README.md                  # Project overview, setup, and reproduction guide
├── technical-report.pdf       # Full engineering report and T1–T8 test evidence
├── src/
│   ├── CMakeLists.txt
│   └── main.c                 # Wi-Fi manager, SNTP sync, FreeRTOS queues & task setup
├── components/
│   ├── sensors/               # DHT11 single-wire & ADC1 potentiometer drivers
│   ├── monitoring/            # Moisture scaling, state classifier, hysteresis & cooldown
│   └── notifications/         # TLS Gmail SMTP, Telegram Bot API & Discord Webhook
├── test/
│   └── test_plant_logic.c     # Unity test suite for pure monitoring logic
└── docs/
    ├── architecture/          # System block, wiring, FreeRTOS task, and data-flow diagrams
    ├── results/               # Hardware photo, serial logs, test reports & delivery captures
    ├── LAB_REPORT.md          # Detailed engineering lab report
    └── TROUBLESHOOTING.md     # Common hardware, Wi-Fi, and test fixes
```

---

## Documentation & Guides
- [Detailed Lab Report](docs/LAB_REPORT.md) — Objectives, hardware setup, FreeRTOS architecture, and `T1`–`T5` verification.
- [Troubleshooting Guide](docs/TROUBLESHOOTING.md) — Fixes for `ESP_ERR_TIMEOUT`, ADC1/Wi-Fi contention, SNTP/TLS, and Windows native tests.
- [Contributing Guidelines](CONTRIBUTING.md) — Branching, commit conventions, and pre-PR checks.

---

## Contributors
- **Shyane Novelle R. Canayan** (`@ShyaneNovelle`)
- **Miche Louie B. Acompañado** (`@michelouieacompanado-prog`)
- **Emmery Mendoza**
