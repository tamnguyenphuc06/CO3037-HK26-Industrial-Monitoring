
#include <Arduino.h>
#include <math.h>
#include "relay.h"
#include "ble_service.h"
#include "sensors.h"
#include "tinyml_interface.h"
#include "local_webserver.h"

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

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

// T07: Do not combine autonomous local control with automatic sample mode.
#if defined(USE_FAN_CONFIG) && T07_LOCAL_CONTROL_ACTIVE && FAN_SAMPLE_MODE
#error "T07 standalone requires FAN_SAMPLE_MODE=0"
#endif

static constexpr unsigned long SAMPLE_INTERVAL_MS = 20;
static unsigned long lastSampleTime = 0;
static unsigned long lastTelemetryTime = 0;

#if defined(USE_FAN_CONFIG)

// PWM 8-bit: 0-255.
#if FAN_SAMPLE_MODE
static uint8_t fanPwmDuty = 220;
static bool fanProtectionLocked = false;
#else
static uint8_t fanPwmDuty = 0;
static bool fanProtectionLocked = true;
#endif

// T07: Synchronize PWM, lock, reset and reads.
static SemaphoreHandle_t t07FanMutex = nullptr;

class T07FanGuard {
    bool held;

public:
    T07FanGuard()
        : held(t07FanMutex &&
               xSemaphoreTake(t07FanMutex, portMAX_DELAY) == pdTRUE) {}

    ~T07FanGuard() {
        if (held) xSemaphoreGive(t07FanMutex);
    }

    explicit operator bool() const {
        return held;
    }

    T07FanGuard(const T07FanGuard&) = delete;
    T07FanGuard& operator=(const T07FanGuard&) = delete;
};

// T07: device-side interlock, shared by HTTP and BLE.
// Requires fresh valid MPU-6500, fresh valid DS18B20, and safe temperature.
static bool t07MpuValid = false;
static bool t07TempValid = false;
static float t07TempC = 0.0f;
static bool t07HasSample = false;
static uint32_t t07SampleAt = 0;
static int t07Ai = -1;
static float t07Confidence = 0;
static constexpr uint32_t T07_FRESH_MS = 3000;

static bool t07_sample_fresh_locked() {
    return t07HasSample &&
           uint32_t(millis() - t07SampleAt) <= T07_FRESH_MS;
}
static bool t07_mpu_ready_locked() {
    return t07_sample_fresh_locked() && t07MpuValid;
}
static bool t07_temp_ready_locked() {
    return t07_sample_fresh_locked() && t07TempValid;
}
static bool t07_sensor_ready_locked() {
    return t07_mpu_ready_locked() && t07_temp_ready_locked() &&
           t07TempC < FAN_TRIP_TEMP_C;
}
static bool t07_idle_locked() {
    return t07Ai == 0 && isfinite(t07Confidence) && t07Confidence >= 0.60f;
}
static void t07_trip_locked(const char* reason) {
    const bool changed = !fanProtectionLocked || fanPwmDuty != 0;
    fanProtectionLocked = true;
    if (ledcWrite(PIN_FAN_D3, 0)) fanPwmDuty = 0;
    if (changed && reason) {
        Serial.printf("[FAN] Protection LOCKED: %s\n", reason);
    }
}
static void t07_check_locked() {
    if (fanProtectionLocked) {
        if (fanPwmDuty != 0) t07_trip_locked("locked_nonzero_pwm");
        return;
    }
    if (!t07_sample_fresh_locked()) { t07_trip_locked("sensor_stale"); return; }
    if (!t07MpuValid) { t07_trip_locked("mpu_error"); return; }
    if (!t07TempValid) { t07_trip_locked("ds18b20_error"); return; }
    if (t07TempC >= FAN_TRIP_TEMP_C) { t07_trip_locked("over_temperature"); return; }
    // TinyML remains monitoring-only here.
    // Keep the existing sensor-validity and thermal protection checks.
    // Do not automatically trip FAN based on TinyML classification.
}
bool t07_fan_start_ready() {
    T07FanGuard guard;
    if (!guard) return false;
    t07_check_locked();
    return !fanProtectionLocked && t07_sensor_ready_locked();
}
bool t07_fan_reset_ready() {
    T07FanGuard guard;
    if (!guard) return false;
    t07_check_locked();
    return fanProtectionLocked && fanPwmDuty == 0 &&
           t07_mpu_ready_locked() && t07_temp_ready_locked() &&
           t07TempC <= FAN_RESET_TEMP_C && t07_idle_locked();
}
static void t07_fan_update(const SensorData& data, int ai, float confidence) {
    T07FanGuard guard;
    if (!guard) return;
    t07HasSample = true;
    t07SampleAt = millis();
    t07MpuValid = !data.is_mock && !(data.status & SENSOR_ERR_MPU) &&
                  isfinite(data.ax) && isfinite(data.ay) && isfinite(data.az);
    t07TempValid = !data.is_mock && !(data.status & SENSOR_ERR_DS18B20) &&
                   isfinite(data.temp) && data.temp >= -55.0f &&
                   data.temp <= 125.0f;
    t07TempC = t07TempValid ? data.temp : 0.0f;
    t07Ai = ai;
    t07Confidence = confidence;
    t07_check_locked();
}
static void t07_fan_watchdog(void*) {
    for (;;) {
        { T07FanGuard guard; if (guard) t07_check_locked(); }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

void fan_set_pwm(uint8_t duty) {
    T07FanGuard t07Guard;
    if (!t07Guard) return;

    t07_check_locked();
    if (duty > 0 && (fanProtectionLocked || !t07_sensor_ready_locked())) {
        Serial.println("[FAN] PWM rejected: Protection LOCKED or unsafe sensor/temp");
        return;
    }

    if (ledcWrite(PIN_FAN_D3, duty)) {
        fanPwmDuty = duty;
        Serial.printf("[FAN] PWM updated: %u/255\n",
                      (unsigned)fanPwmDuty);
    } else {
        Serial.println("[FAN] Failed to update PWM");
    }
}

bool fan_protection_lock() {
    T07FanGuard t07Guard;
    if (!t07Guard) return false;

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
    T07FanGuard t07Guard;
    if (!t07Guard) return false;

    t07_check_locked();
    if (!fanProtectionLocked) {
        Serial.println("[FAN] Already unlocked");
        return false;
    }

    if (fanPwmDuty != 0 ||
        !t07_mpu_ready_locked() ||
        !t07_temp_ready_locked() ||
        t07TempC > FAN_RESET_TEMP_C ||
        !t07_idle_locked()) {
        Serial.printf("[FAN] RESET REJECTED: pwm=%u mpu=%d temp_ok=%d temp=%.1f ai=%d conf=%.2f\n",
                      (unsigned)fanPwmDuty,
                      t07MpuValid ? 1 : 0,
                      t07TempValid ? 1 : 0,
                      (double)t07TempC,
                      t07Ai,
                      (double)t07Confidence);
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
    T07FanGuard t07Guard;
    if (!t07Guard) return true;

    t07_check_locked();
    return fanProtectionLocked;
}

static uint8_t fan_get_pwm() {
    T07FanGuard t07Guard;
    if (!t07Guard) return 0;

    t07_check_locked();
    return fanPwmDuty;
}

void t07_fan_snapshot(uint8_t& pwm, bool& locked) {
    T07FanGuard t07Guard;

    if (!t07Guard) {
        pwm = 0;
        locked = true;
        return;
    }

    t07_check_locked();
    pwm = fanPwmDuty;
    locked = fanProtectionLocked;
}

// T07: BLE reports actual interlock readiness, not cloud authorization.
void t07_fan_telemetry_snapshot(uint8_t& pwm, bool& locked, bool& mpuReady,
                                bool& resetReady, bool& tempReady, float& tempC) {
    T07FanGuard guard;
    pwm = 0; locked = true; mpuReady = false; resetReady = false;
    tempReady = false; tempC = 0.0f;
    if (!guard) return;
    t07_check_locked();
    pwm = fanPwmDuty;
    locked = fanProtectionLocked;
    mpuReady = t07_mpu_ready_locked();
    tempReady = t07_temp_ready_locked();
    tempC = tempReady ? t07TempC : 0.0f;
    resetReady = locked && pwm == 0 && mpuReady && tempReady &&
                 t07TempC <= FAN_RESET_TEMP_C && t07_idle_locked();
}

static SensorData latestFanData{};
static bool hasFanData = false;

#elif defined(USE_PUMP_CONFIG)

static constexpr unsigned long PUMP_SAMPLE_INTERVAL_MS = 200;

static SensorData latestPumpData{};
static bool hasPumpData = false;

#endif


// =====================================================
// SETUP
// =====================================================

void setup() {

#if defined(USE_PUMP_CONFIG)

    // Set pump outputs inactive before startup.
    relay_init(PIN_RELAY, RELAY_ACTIVE_LEVEL);

    const uint8_t ch2_inactive =
        (RELAY_ACTIVE_LEVEL == HIGH) ? LOW : HIGH;

    pinMode(PIN_PUMP_CH2, OUTPUT);
    digitalWrite(PIN_PUMP_CH2, ch2_inactive);

#endif


// Start USB CDC Serial.

Serial.begin(115200);

#if defined(USE_PUMP_CONFIG)

    // Wait for ESP32-S3 USB CDC Serial to connect.
    const uint32_t serialWaitStart = millis();

    while (!Serial &&
           (millis() - serialWaitStart < 10000)) {
        delay(10);
    }

    delay(300);

    Serial.println();
    Serial.println("[BOOT] ESP32-S3 PUMP STARTING");
    Serial.println("[BOOT] USB CDC Serial initialized");

#else

    delay(1500);

    Serial.println();
    Serial.println("[BOOT] ESP32-S3 FAN STARTING");

#endif



#if defined(USE_FAN_CONFIG)

    relay_init(PIN_RELAY, RELAY_ACTIVE_LEVEL);

    pinMode(PIN_FAN_D4, OUTPUT);
    digitalWrite(PIN_FAN_D4, LOW);

    pinMode(PIN_FAN_D3, OUTPUT);
    digitalWrite(PIN_FAN_D3, LOW);

    t07FanMutex = xSemaphoreCreateMutex();

    if (!t07FanMutex) {
        Serial.println("[T07] FAN mutex unavailable; refusing startup");
        for (;;) delay(1000);
    }

    bool pwmReady = ledcAttach(PIN_FAN_D3, 1000, 8);

    if (pwmReady) {
        ledcWrite(PIN_FAN_D3, fanPwmDuty);

        Serial.printf("[FAN] PWM = %u/255\n",
                      (unsigned)fanPwmDuty);
    } else {
        digitalWrite(PIN_FAN_D3, LOW);
        Serial.println("[FAN] Loi khoi tao PWM!");
    }

#endif


#if defined(USE_FAN_CONFIG) && FAN_SAMPLE_MODE

    Serial.println("[FAN] SAMPLE MODE");

    sensors_init(
        PIN_DS18B20,
        PIN_I2C_SDA,
        PIN_I2C_SCL,
        SIMULATE_DATA
    );

    lastSampleTime = millis();
    return;

#else

    Serial.println("\n================================");
    Serial.printf("DEVICE: %s\n", DEVICE_NAME);
    Serial.println("================================");

    // Initialize sensors.
    sensors_init(
        PIN_DS18B20,
        PIN_I2C_SDA,
        PIN_I2C_SCL,
        SIMULATE_DATA
    );

#if defined(USE_FAN_CONFIG)

    tinyml_init();
    if (xTaskCreate(t07_fan_watchdog, "t07-fan-guard", 4096, nullptr, 2, nullptr) != pdPASS) {
        Serial.println("[T07] watchdog unavailable; refusing startup");
        for (;;) delay(1000);
    }

#endif

#if defined(USE_PUMP_CONFIG) && T07_PUMP_WEB_CONTROL
    // Enable authenticated local PUMP controls without disabling BLE/CoreIOT.
    local_webserver_enable_pump_web_control();
#endif

#if defined(USE_FAN_CONFIG) && T07_FAN_WEB_CONTROL
    // Enable authenticated local FAN controls; BLE/CoreIOT remains active.
    // START/RESET are gated by the ESP32 MPU/TinyML interlock.
    local_webserver_enable_fan_web_control();
#endif

    // Standalone mode remains exclusive; shared Webserver modes keep BLE.
#if T07_LOCAL_CONTROL_ACTIVE

    local_webserver_enable_standalone();

    Serial.println("[T07] Local-only authority; BLE not started");

#else

    ble_service_init();

#endif

    // Initialize local Webserver.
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


// =====================================================
// LOOP
// =====================================================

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
        t07_fan_update(latestFanData, tinyml_get_state(), tinyml_get_confidence());

        // Update FAN Webserver.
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

            const uint8_t currentFanPwm = fan_get_pwm();

#if !T07_LOCAL_CONTROL_ACTIVE

            ble_service_send_telemetry(
                latestFanData.temp,
                latestFanData.ax,
                latestFanData.ay,
                latestFanData.az,
                ai_state,
                currentFanPwm
            );

#else

            (void)ai_state;
            (void)currentFanPwm;

#endif
        }
    }

#elif defined(USE_PUMP_CONFIG)

    const unsigned long now = millis();

    if (now - lastSampleTime >= PUMP_SAMPLE_INTERVAL_MS) {

        lastSampleTime = now;

        latestPumpData = sensors_read_data();
        hasPumpData = true;

        // A failed MPU does not invalidate DS18B20 temperature.
        const bool temperature_valid =
            !latestPumpData.is_mock &&
            !(latestPumpData.status & SENSOR_ERR_DS18B20);

        pump_protection_update_temperature(
            latestPumpData.temp,
            temperature_valid
        );

        // Update PUMP Webserver.
        local_webserver_update(
            latestPumpData,
            -1,
            0.0f
        );
    }

    if (now - lastTelemetryTime >= TELEMETRY_INTERVAL_MS) {

        lastTelemetryTime = now;

        if (hasPumpData) {

#if !T07_LOCAL_CONTROL_ACTIVE

            ble_service_send_telemetry(
                latestPumpData.temp,
                latestPumpData.ax,
                latestPumpData.ay,
                latestPumpData.az,
                -1
            );

#endif
        }
    }

#endif

    // Handle incoming Webserver requests.
    local_webserver_poll();


    // =================================================
    // T07: PUMP PERIODIC STATUS
    // Show useful live state instead of a generic loop heartbeat.
    // This is read-only diagnostics; relay/protection logic is unchanged.
    // =================================================

#if defined(USE_PUMP_CONFIG)

    static unsigned long lastPumpStatusLogTime = 0;
    const unsigned long statusLogNow = millis();

    if (statusLogNow - lastPumpStatusLogTime >= 1000) {
        lastPumpStatusLogTime = statusLogNow;

        // Snapshot reads relay/protection values atomically under relay mutex.
        const PumpProtectionSnapshot pumpStatus = pump_protection_snapshot();

        if (pumpStatus.temp_valid) {
            Serial.printf(
                "[PUMP] Temp: %.1f C | Relay: %u | AI: -1 | Locked: %s | Temp valid: True\n",
                (double)pumpStatus.temp,
                pumpStatus.relay_on ? 1U : 0U,
                pumpStatus.locked ? "True" : "False"
            );
        } else {
            Serial.printf(
                "[PUMP] Temp: INVALID | Relay: %u | AI: -1 | Locked: %s | Temp valid: False\n",
                pumpStatus.relay_on ? 1U : 0U,
                pumpStatus.locked ? "True" : "False"
            );
        }
    }

#endif

}
