#pragma once

#include <Arduino.h>
#include "sensors.h"

using LocalPwmSetter = void (*)(uint8_t);
using LocalPwmGetter = uint8_t (*)();

void local_webserver_begin(const char* device_name, const char* device_id,
                           LocalPwmSetter pwm_setter = nullptr,
                           LocalPwmGetter pwm_getter = nullptr);
void local_webserver_update(const SensorData& data, int ai_state,
                            float ai_confidence);
void local_webserver_poll();


// T07: optional device-policy header (approved FAN limits only; no Wi-Fi secrets).
#if __has_include("t07_local_policy.h")
#include "t07_local_policy.h"
#endif

#ifndef T07_STANDALONE_PUMP
#define T07_STANDALONE_PUMP 0
#endif
#ifndef T07_STANDALONE_FAN
#define T07_STANDALONE_FAN 0
#endif

// T07: Allow authenticated PUMP Webserver ON/OFF and RESET while BLE/CoreIOT
// remains enabled. This is separate from standalone mode.
#ifndef T07_PUMP_WEB_CONTROL
#define T07_PUMP_WEB_CONTROL 0
#endif
#ifndef T07_FAN_WEB_CONTROL
#define T07_FAN_WEB_CONTROL 0
#endif

#if (T07_STANDALONE_PUMP != 0 && T07_STANDALONE_PUMP != 1) || \
    (T07_STANDALONE_FAN != 0 && T07_STANDALONE_FAN != 1) || \
    (T07_PUMP_WEB_CONTROL != 0 && T07_PUMP_WEB_CONTROL != 1) || \
    (T07_FAN_WEB_CONTROL != 0 && T07_FAN_WEB_CONTROL != 1)
#error "T07 control flags must be 0 or 1"
#endif

#if defined(USE_PUMP_CONFIG) && T07_PUMP_WEB_CONTROL && T07_STANDALONE_PUMP
#error "Use either shared Webserver+BLE PUMP control or standalone PUMP control, not both"
#endif
#if defined(USE_FAN_CONFIG) && T07_FAN_WEB_CONTROL && T07_STANDALONE_FAN
#error "Use either shared Webserver+BLE FAN control or standalone FAN control, not both"
#endif

#if defined(USE_FAN_CONFIG) && T07_STANDALONE_FAN
    #define T07_LOCAL_CONTROL_ACTIVE 1
#elif defined(USE_PUMP_CONFIG) && T07_STANDALONE_PUMP
    #define T07_LOCAL_CONTROL_ACTIVE 1
#else
    #define T07_LOCAL_CONTROL_ACTIVE 0
#endif

void local_webserver_enable_standalone();
void local_webserver_enable_pump_web_control();
void local_webserver_enable_fan_web_control();
// Legacy gateway policy message accepted for compatibility/diagnostics only.
// FAN START/RESET authorization is enforced at the ESP32.
void local_webserver_set_fan_cloud_policy(bool allow_start, bool allow_reset,
                                          uint32_t lease_ms);
