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

#if (T07_STANDALONE_PUMP != 0 && T07_STANDALONE_PUMP != 1) || \
    (T07_STANDALONE_FAN != 0 && T07_STANDALONE_FAN != 1)
#error "T07 standalone flags must be 0 or 1"
#endif

#if defined(USE_FAN_CONFIG) && T07_STANDALONE_FAN
    #if !defined(T07_FAN_TRIP_TEMP_C) || !defined(T07_FAN_RESET_TEMP_C)
        #error "T07 FAN standalone requires approved local temperature limits"
    #endif
    #define T07_LOCAL_CONTROL_ACTIVE 1
#elif defined(USE_PUMP_CONFIG) && T07_STANDALONE_PUMP
    #define T07_LOCAL_CONTROL_ACTIVE 1
#else
    #define T07_LOCAL_CONTROL_ACTIVE 0
#endif

void local_webserver_enable_standalone();
