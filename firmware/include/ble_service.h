#ifndef BLE_SERVICE_H
#define BLE_SERVICE_H

#include <Arduino.h>
#include "t07_web_mailbox.h"

// Khởi tạo dịch vụ BLE Server
void ble_service_init();

// Gửi bản tin Telemetry JSON lên BLE Client (PC hoặc App)
void ble_service_send_telemetry(
    float temp, float ax, float ay, float az,
    int ai_state, int pwm = -1
);
// Kiểm tra xem đã có thiết bị nào kết nối vào chưa
bool ble_is_connected();

// Optional T07 mailbox; no actuator commands in this channel.
T07Policy ble_t07_policy();
uint32_t ble_t07_submit(uint8_t action, uint8_t value);
uint8_t ble_t07_result(uint32_t id);
void ble_t07_cancel_queued();

#endif