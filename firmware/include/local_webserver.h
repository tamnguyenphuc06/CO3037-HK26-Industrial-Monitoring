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
