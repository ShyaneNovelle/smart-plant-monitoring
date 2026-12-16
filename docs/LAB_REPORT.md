# Lab Report: Smart Plant Monitoring System (ESP32 + FreeRTOS)

**Course:** BCA152 – Microcontrollers  
**Institution:** Mindanao State University – Iligan Institute of Technology  
**Instructor:** Asst. Prof. Paul Rodolf P. Castor, M.Sc.  
**Authors:** Shyane Novelle R. Canayan, Miche Louie B. Acompañado, Emmery Mendoza (BSCA – Section B186)  

---

## 1. Objectives
- Design and implement an event-driven IoT plant monitoring node on the **ESP32-WROOM** using **ESP-IDF** (`framework = espidf`) and **FreeRTOS**.
- Acquire ambient temperature, relative humidity, and simulated soil moisture on a deterministic 5-second schedule.
- Filter transient sensor noise using 3-sample hysteresis and prevent alert flooding with a configurable cooldown timer.
- Dispatch TLS-encrypted alerts with SNTP timestamps (`PST-8`) across three independent channels: Gmail SMTP, Telegram Bot API, and Discord Webhook.

---

## 2. Hardware Setup & Pinout

![Hardware Prototype](results/hardware_setup.jpg)

| Module | Signal / Pin | ESP32 GPIO | Purpose / Notes |
| :--- | :--- | :--- | :--- |
| **ESP32-WROOM** (`esp32dev`) | USB / 2.4 GHz Wi-Fi | — | Powered via USB; common ground across breadboard rails |
| **DHT11** (Temp & RH) | `DATA` (`S`) | `GPIO27` (`D27`) | Open-drain single-wire protocol with internal pull-up enabled |
| **DHT11** Power | `VCC` / `GND` | `3V3` / `GND` | 1.5 s stabilization delay after cold boot; 8-bit checksum verified |
| **Potentiometer** (Moisture Sim) | `WIPER` (`AOUT`) | `GPIO34` (`ADC1_CH6`) | 12-bit ADC (`0–4095`), 16x oversampled; ADC1 avoids Wi-Fi ADC2 contention |
| **Potentiometer** Power | `VCC` / `GND` | `3V3` / `GND` | Simulates `DRY` (`< 30%`), `NORMAL` (`30%–70%`), and `WET` (`> 70%`) conditions |

---

## 3. System Architecture

The firmware separates hardware acquisition, state evaluation, and network I/O into three FreeRTOS tasks synchronized via **`sensor_queue`**, **`alert_queue`**, and a **Wi-Fi Event Group**:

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

### Task Responsibilities
1. **`sensor_task` (Priority 5):** Uses `vTaskDelayUntil()` for a deterministic 5.0-second sampling period. Rejects readings that fail the DHT11 timing handshake, 8-bit checksum, or plausibility bounds (`0–60 °C`, `5–100%` RH).
2. **`monitoring_task` (Priority 4):** Converts the 16-sample averaged ADC value (`0–4095`) to `0.0%–100.0%` moisture and classifies states into `DRY` (`< 30%`), `NORMAL` (`30%–70%`), and `WET` (`> 70%`). Requires **3 consecutive valid readings (15 s)** before triggering an alert, with a cooldown timer (`15 s` in `DEMO_MODE`; `900 s` in standard operation).
3. **`notification_task` (Priority 3):** Waits for Wi-Fi connectivity and SNTP clock sync (`PST-8`), then dispatches alerts sequentially with mbedTLS X.509 certificate verification and a 3-attempt exponential backoff on transient socket failures.

---

## 4. Verification & Test Scenarios

| Test ID | Scenario | Expected Behavior |
| :--- | :--- | :--- |
| **T1** | Boot & Periodic Acquisition | Wi-Fi connects, SNTP syncs, `SENSOR_TASK` logs every 5.0 s; initial report dispatches after 3 valid samples (`15 s`). |
| **T2 / T4** | State Transitions & Hysteresis | Rotating potentiometer into `DRY` (`< 30%`), `NORMAL` (`30%–70%`), or `WET` (`> 70%`) for 3 cycles (`~15 s`) logs `streak=3/3 \| Notify=YES` and sends alert. |
| **T3** | Sensor Fault Rejection | Disconnecting DHT11 `DATA` (`GPIO27`) triggers `ESP_ERR_TIMEOUT` and drops the sample without issuing a false normal report. |
| **T5** | Wi-Fi Drop & Recovery | Toggling off Wi-Fi does not block local 5-second sensor sampling; firmware reconnects automatically when Wi-Fi returns. |

### Automated Checks
- **Static Analysis:** `pio check -e esp32dev --skip-packages` (`cppcheck`)
- **Unit Tests:** `pio test -e native` (Unity test suite in `test/test_plant_logic.c`)

---

## 5. Conclusion
The event-driven FreeRTOS architecture decouples time-critical sensor acquisition from blocking TLS network I/O, ensuring deterministic 5-second sampling, reliable fault rejection, and secure multi-channel alert delivery.
