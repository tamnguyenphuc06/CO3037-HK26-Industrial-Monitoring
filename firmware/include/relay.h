#ifndef RELAY_H
#define RELAY_H
#include <Arduino.h>
void relay_init(uint8_t pin, uint8_t active_level);
void relay_set(bool turn_on);
bool relay_get_state();
#if defined(USE_PUMP_CONFIG)
bool pump_protection_lock();
bool pump_protection_reset();
bool pump_protection_is_locked();
void pump_protection_update_temperature(float temp, bool valid);
struct PumpProtectionSnapshot {
    bool relay_on;
    bool locked;
    bool temp_valid;
    float temp;
};
PumpProtectionSnapshot pump_protection_snapshot();
#endif
#endif
