
#include <Arduino.h>
#include "relay.h"
#include "ble_service.h"
#include "sensors.h"
#include "tinyml_interface.h"
#include "local_webserver.h"  // T07: Local Webserver

#if defined(USE_FAN_CONFIG)
    #include "config_fan.h"
#elif defined(USE_PUMP_CONFIG)
    #include "config_pump.h"
#else
    #error "Phai khai bao USE_FAN_CONFIG hoac USE_PUMP_CONFIG"
#endif

// 1: FAN xuat CSV de thu du lieu huan luyen.
// 0: FAN chay TinyML va BLE.
// PUMP khong bi anh huong boi che do nay.
#ifndef FAN_SAMPLE_MODE
#define FAN_SAMPLE_MODE 0
#endif

static constexpr unsigned long SAMPLE_INTERVAL_MS = 20;
static unsigned long lastSampleTime = 0;
static unsigned long lastTelemetryTime = 0;

#if defined(USE_FAN_CONFIG)

// PWM 8-bit: 0-255.
// 130: thu nghiem fan_low_speed.
// 255: thu nghiem fan_normal.
#if FAN_SAMPLE_MODE
static uint8_t fanPwmDuty = 220;
static bool fanProtectionLocked = false;
#else
static uint8_t fanPwmDuty = 0;
static bool fanProtectionLocked = true;
#endif

void fan_set_pwm(uint8_t duty) {
    if (fanProtectionLocked && duty > 0) {
        Serial.println("[FAN] PWM rejected: Protection LOCKED");
        return;
    }
    if (ledcWrite(PIN_FAN_D3, duty)) {
        fanPwmDuty = duty;
        Serial.printf("[FAN] PWM updated: %u/255\n", (unsigned)fanPwmDuty);
    } else {
        Serial.println("[FAN] Failed to update PWM");
    }
}

bool fan_protection_lock() {
    fanProtectionLocked = true;
    if (!ledcWrite(PIN_FAN_D3, 0)) {
        Serial.println("[FAN] LOCK FAILED");
        return false;
    }
    fanPwmDuty = 0;
    Serial.println("[FAN] PROTECTION LOCKED");
    return true;
}

bool fan_protection_reset() {
    if (!fanProtectionLocked) {
        Serial.println("[FAN] Already unlocked");
        return false;
    }
    if (!ledcWrite(PIN_FAN_D3, 0)) {
        Serial.println("[FAN] RESET FAILED");
        return false;
    }
    fanPwmDuty = 0;
    fanProtectionLocked = false;
    Serial.println("[FAN] PROTECTION UNLOCKED");
    return true;
}

bool fan_protection_is_locked() {
    return fanProtectionLocked;
}

// T07: Return actual applied FAN PWM for Webserver feedback.
static uint8_t fan_get_pwm() {
    return fanPwmDuty;
}

static SensorData latestFanData{};
static bool hasFanData = false;

#elif defined(USE_PUMP_CONFIG)
// Poll sensor driver every 200 ms; DS18B20 still converts at its own rate.
static constexpr unsigned long PUMP_SAMPLE_INTERVAL_MS = 200;
static SensorData latestPumpData{};
static bool hasPumpData = false;
#endif

void setup() {
#if defined(USE_PUMP_CONFIG)
    // Set outputs inactive before startup logging/delays.
    relay_init(PIN_RELAY, RELAY_ACTIVE_LEVEL);
    const uint8_t ch2_inactive = (RELAY_ACTIVE_LEVEL == HIGH) ? LOW : HIGH;
    digitalWrite(PIN_PUMP_CH2, ch2_inactive);
    pinMode(PIN_PUMP_CH2, OUTPUT);
    digitalWrite(PIN_PUMP_CH2, ch2_inactive);
#endif
    Serial.begin(115200);
    delay(1500);

#if defined(USE_FAN_CONFIG)
    relay_init(PIN_RELAY, RELAY_ACTIVE_LEVEL);
    pinMode(PIN_FAN_D4, OUTPUT);
    digitalWrite(PIN_FAN_D4, LOW);
    pinMode(PIN_FAN_D3, OUTPUT);
    digitalWrite(PIN_FAN_D3, LOW);
    bool pwmReady = ledcAttach(PIN_FAN_D3, 1000, 8);
    if (pwmReady) {
        ledcWrite(PIN_FAN_D3, fanPwmDuty);
        Serial.printf("[FAN] PWM = %u/255\n", (unsigned)fanPwmDuty);
    } else {
        digitalWrite(PIN_FAN_D3, LOW);
        Serial.println("[FAN] Loi khoi tao PWM!");
    }
#endif

#if defined(USE_FAN_CONFIG) && FAN_SAMPLE_MODE
    Serial.println("[FAN] SAMPLE MODE");
    sensors_init(PIN_DS18B20, PIN_I2C_SDA, PIN_I2C_SCL, SIMULATE_DATA);
    lastSampleTime = millis();
    return;
#else
    Serial.println("\n================================");
    Serial.printf("DEVICE: %s\n", DEVICE_NAME);
    Serial.println("================================");
    sensors_init(PIN_DS18B20, PIN_I2C_SDA, PIN_I2C_SCL, SIMULATE_DATA);
#if defined(USE_FAN_CONFIG)
    tinyml_init();
#endif
    ble_service_init();

    // T07: Initialize local Webserver for each device.
#if defined(USE_FAN_CONFIG)
    local_webserver_begin(
        DEVICE_NAME,
        "fan",
        fan_set_pwm,
        fan_get_pwm
    );
#elif defined(USE_PUMP_CONFIG)
    local_webserver_begin(
        DEVICE_NAME,
        "pump"
    );
#endif

    lastSampleTime = millis();
    lastTelemetryTime = millis();
    Serial.println("[SYSTEM] Khoi tao hoan tat.");
#endif
}

void loop() {
#if defined(USE_FAN_CONFIG) && FAN_SAMPLE_MODE
    const unsigned long now = millis();
    if (now - lastSampleTime >= SAMPLE_INTERVAL_MS) {
        lastSampleTime = now;
        streamVibrationSampleSerial();
    }
#elif defined(USE_FAN_CONFIG)
    const unsigned long now = millis();
    if (now - lastSampleTime >= SAMPLE_INTERVAL_MS) {
        lastSampleTime = now;
        latestFanData = sensors_read_data();
        hasFanData = true;
        tinyml_infer(latestFanData);

        // T07: Update FAN telemetry for local Webserver.
        local_webserver_update(
            latestFanData,
            tinyml_get_state(),
            tinyml_get_confidence()
        );
    }
    if (now - lastTelemetryTime >= TELEMETRY_INTERVAL_MS) {
        lastTelemetryTime = now;
        if (hasFanData) {
            int ai_state = tinyml_get_state();
            ble_service_send_telemetry(latestFanData.temp, latestFanData.ax,
                latestFanData.ay, latestFanData.az, ai_state, fanPwmDuty);
        }
    }
#elif defined(USE_PUMP_CONFIG)
    const unsigned long now = millis();
    if (now - lastSampleTime >= PUMP_SAMPLE_INTERVAL_MS) {
        lastSampleTime = now;
        latestPumpData = sensors_read_data();
        hasPumpData = true;
        // A failed MPU does not by itself invalidate the temperature reading.
        const bool temperature_valid = !latestPumpData.is_mock &&
            !(latestPumpData.status & SENSOR_ERR_DS18B20);
        pump_protection_update_temperature(latestPumpData.temp, temperature_valid);

        // T07: Update PUMP telemetry for local Webserver.
        local_webserver_update(
            latestPumpData,
            -1,
            0.0f
        );
    }
    if (now - lastTelemetryTime >= TELEMETRY_INTERVAL_MS) {
        lastTelemetryTime = now;
        if (hasPumpData) {
            ble_service_send_telemetry(latestPumpData.temp, latestPumpData.ax,
                latestPumpData.ay, latestPumpData.az, -1);
        }
    }
#endif

    // T07: Handle incoming local Webserver requests.
    local_webserver_poll();
}
