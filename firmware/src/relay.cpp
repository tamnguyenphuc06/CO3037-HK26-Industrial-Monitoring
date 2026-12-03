#include "relay.h"
#if defined(USE_PUMP_CONFIG)
#include "config_pump.h"
#endif
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <math.h>

static uint8_t _relay_pin = 4;
static uint8_t _active_level = LOW;
static bool _current_state = false;
static SemaphoreHandle_t _relay_mutex = nullptr;

static void relay_write(bool turn_on) {
    const uint8_t inactive = (_active_level == HIGH) ? LOW : HIGH;
    digitalWrite(_relay_pin, turn_on ? _active_level : inactive);
    _current_state = turn_on;
}

#if defined(USE_PUMP_CONFIG)
static constexpr float TRIP_TEMP_C = PUMP_TRIP_TEMP_C;
static constexpr float RESET_TEMP_C = PUMP_RESET_TEMP_C;
static constexpr unsigned long TEMP_MAX_AGE_MS = 1500;
static bool _protection_locked = true;
static bool _temp_valid = false;
static float _temp = 0.0f;
static unsigned long _temp_updated_ms = 0;

// All helpers below are called with the relay mutex held.
static bool temperature_fresh() {
    return _temp_valid && (millis() - _temp_updated_ms <= TEMP_MAX_AGE_MS);
}
static void enforce_temperature() {
    if (!temperature_fresh() || _temp >= TRIP_TEMP_C) {
        const bool changed = !_protection_locked || _current_state;
        _protection_locked = true;
        relay_write(false);
        if (changed) Serial.println("[PUMP] Thermal protection LOCKED");
    }
}
#endif

void relay_init(uint8_t pin, uint8_t active_level) {
    _relay_pin = pin;
    _active_level = active_level;
    digitalWrite(_relay_pin, (_active_level == HIGH) ? LOW : HIGH);
    pinMode(_relay_pin, OUTPUT);
    relay_write(false);
#if defined(USE_PUMP_CONFIG)
    _protection_locked = true;
    _temp_valid = false;
    _temp = 0.0f;
    _temp_updated_ms = 0;
#endif
    if (_relay_mutex == nullptr) _relay_mutex = xSemaphoreCreateMutex();
    if (_relay_mutex == nullptr) Serial.println("[RELAY] Mutex initialization failed");
}

void relay_set(bool turn_on) {
    if (_relay_mutex == nullptr) return;
    xSemaphoreTake(_relay_mutex, portMAX_DELAY);
#if defined(USE_PUMP_CONFIG)
    enforce_temperature();
    if (_protection_locked && turn_on) {
        xSemaphoreGive(_relay_mutex);
        Serial.println("[PUMP] Relay ON rejected: Protection LOCKED");
        return;
    }
#endif
    relay_write(turn_on);
    xSemaphoreGive(_relay_mutex);
}

bool relay_get_state() {
    if (_relay_mutex == nullptr) return false;
    xSemaphoreTake(_relay_mutex, portMAX_DELAY);
#if defined(USE_PUMP_CONFIG)
    enforce_temperature();
#endif
    const bool state = _current_state;
    xSemaphoreGive(_relay_mutex);
    return state;
}

#if defined(USE_PUMP_CONFIG)
void pump_protection_update_temperature(float temp, bool valid) {
    if (_relay_mutex == nullptr) return;
    xSemaphoreTake(_relay_mutex, portMAX_DELAY);
    // Invalidate stale readings before replacing them with new data.
    enforce_temperature();
    _temp_valid = valid && isfinite(temp) && temp >= -55.0f && temp <= 125.0f;
    _temp = _temp_valid ? temp : 0.0f;
    _temp_updated_ms = millis();
    enforce_temperature();
    xSemaphoreGive(_relay_mutex);
}

bool pump_protection_lock() {
    if (_relay_mutex == nullptr) return false;
    xSemaphoreTake(_relay_mutex, portMAX_DELAY);
    _protection_locked = true;
    relay_write(false);
    xSemaphoreGive(_relay_mutex);
    Serial.println("[PUMP] PROTECTION LOCKED");
    return true;
}

bool pump_protection_reset() {
    if (_relay_mutex == nullptr) return false;
    xSemaphoreTake(_relay_mutex, portMAX_DELAY);
    enforce_temperature();
    if (!_protection_locked || !temperature_fresh() || _temp > RESET_TEMP_C) {
        xSemaphoreGive(_relay_mutex);
        Serial.println("[PUMP] RESET REJECTED: lock or temperature condition");
        return false;
    }
    relay_write(false);
    _protection_locked = false;
    xSemaphoreGive(_relay_mutex);
    Serial.println("[PUMP] PROTECTION UNLOCKED; relay OFF");
    return true;
}

PumpProtectionSnapshot pump_protection_snapshot() {
    if (_relay_mutex == nullptr) return {false, true, false, 0.0f};
    xSemaphoreTake(_relay_mutex, portMAX_DELAY);
    enforce_temperature();
    const bool valid = temperature_fresh();
    const PumpProtectionSnapshot snapshot = {
        _current_state, _protection_locked, valid, valid ? _temp : 0.0f
    };
    xSemaphoreGive(_relay_mutex);
    return snapshot;
}

bool pump_protection_is_locked() {
    return pump_protection_snapshot().locked;
}
#endif
