# Troubleshooting Guide

Common issues and quick fixes when setting up or testing the Smart Plant Monitoring System.

## 1. `DHT11` Returns `ESP_ERR_TIMEOUT`
- **Cause:** Loose jumper wire on `GPIO27` (`DATA`), missing `3V3`/`GND` connection, or reading attempted before the 1.5 s cold-boot stabilization delay.
- **Fix:** Verify `VCC` is on `3V3`, `GND` shares a common rail with the ESP32, and `DATA` is firmly connected to `GPIO27`.

## 2. Moisture Reading Stuck at `0%` or `100%`
- **Cause:** Potentiometer wiper (`AOUT`) not connected to `GPIO34` (`ADC1_CH6`), or `VCC`/`GND` rails reversed.
- **Fix:** Confirm `GPIO34` is used (ADC1 is required because ADC2 conflicts with Wi-Fi on ESP32).

## 3. Wi-Fi Connects but Notifications Fail
- **Cause:**
  - `include/secrets.h` has placeholder values or an invalid Gmail App Password.
  - SNTP clock sync has not completed yet (TLS certificate validation requires accurate system time).
- **Fix:**
  - Ensure `config.example` was copied to `include/secrets.h` with valid credentials.
  - Wait for SNTP sync (`PST-8`) in the 115200 baud serial monitor before expecting TLS alerts.

## 4. `pio test -e native` Fails on Windows
- **Cause:** Missing host C compiler (`gcc`) in `PATH` for the `native` PlatformIO environment.
- **Fix:** Install MinGW-w64 / MSYS2 `gcc` and ensure it is added to your Windows `PATH`, then re-run `pio test -e native`.
