#include "ble_service.h"
#include "relay.h"
#include "local_webserver.h"
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <ArduinoJson.h>
#include <cstring>

#if defined(USE_FAN_CONFIG)
    #include "config_fan.h"
    void fan_set_pwm(uint8_t duty);
    bool fan_protection_lock();
    bool fan_protection_reset();
    bool fan_protection_is_locked();
    void t07_fan_snapshot(uint8_t& pwm, bool& locked);  // T07
    void t07_fan_telemetry_snapshot(uint8_t&, bool&, bool&, bool&, bool&, float&);
#elif defined(USE_PUMP_CONFIG)
    #include "config_pump.h"
#endif

static BLEServer* pServer = nullptr;
static BLECharacteristic* pTelemetryChar = nullptr;
static BLECharacteristic* pCommandChar = nullptr;
static bool oldDeviceConnected = false;

// Dung chung cho lenh JSON va lenh chuoi tho; relay.cpp kiem tra Protection.
static void handle_relay_command(bool turn_on) {
    relay_set(turn_on);
    const bool confirmed = relay_get_state() == turn_on;
    Serial.printf("[RELAY] %s: %s\n",
                  turn_on ? "ON" : "OFF",
                  confirmed ? "SUCCESS" : "REJECTED/FAILED");
}

// Callback quản lý kết nối
class ServerCallbacks: public BLEServerCallbacks {
    void onConnect(BLEServer* pServer) override {
        Serial.println("\n[BLE] >>> Client da KET NOI thanh cong! <<<");
    }

    void onDisconnect(BLEServer* pServer) override {
        Serial.println("\n[BLE] >>> Client da NGAT KET NOI! Dang quang ba lai... <<<");
        pServer->startAdvertising();
    }
};

// Callback nhận lệnh RPC từ Client gửi xuống
class CommandCallbacks: public BLECharacteristicCallbacks {
    void onWrite(BLECharacteristic *pCharacteristic) override {
        String rxValue = pCharacteristic->getValue();
        if (rxValue.length() == 0) return;

        Serial.printf("\n[BLE RX Nhan lenh]: %s\n", rxValue.c_str());

        JsonDocument doc;
        DeserializationError error = deserializeJson(doc, rxValue);

        if (!error) {
            const char* cmd = doc["cmd"] | "";

            if (strcmp(cmd, "RELAY_ON") == 0) {
                handle_relay_command(true);
            } else if (strcmp(cmd, "RELAY_OFF") == 0) {
                handle_relay_command(false);
            }

#if defined(USE_PUMP_CONFIG)
            else if (strcmp(cmd, "PUMP_PROTECTION_LOCK") == 0) {
                bool success = pump_protection_lock();
                Serial.printf("[BLE] PUMP LOCK: %s\n",
                              success ? "SUCCESS" : "FAILED");
            } else if (strcmp(cmd, "PUMP_PROTECTION_RESET") == 0) {
                bool success = pump_protection_reset();
                Serial.printf("[BLE] PUMP RESET: %s\n",
                              success ? "SUCCESS" : "FAILED");
            }
#elif defined(USE_FAN_CONFIG)
            else if (strcmp(cmd, "SET_FAN_PWM") == 0) {
                if (!doc["value"].is<int>()) {
                    Serial.println("[FAN] Invalid PWM type");
                } else {
                    int pwm = doc["value"].as<int>();
                    if (pwm >= 0 && pwm <= 255) {
                        fan_set_pwm(static_cast<uint8_t>(pwm));
                    } else {
                        Serial.println("[FAN] PWM out of range");
                    }
                }
            } else if (strcmp(cmd, "FAN_PROTECTION_LOCK") == 0) {
                bool success = fan_protection_lock();
                Serial.printf("[BLE] FAN LOCK: %s\n",
                              success ? "SUCCESS" : "FAILED");
            } else if (strcmp(cmd, "FAN_PROTECTION_RESET") == 0) {
                bool success = fan_protection_reset();
                Serial.printf("[BLE] FAN RESET: %s\n",
                              success ? "SUCCESS" : "FAILED");
            }
#if T07_FAN_WEB_CONTROL
            else if (strcmp(cmd, "FAN_WEB_POLICY") == 0) {
                if (!doc["allow_start"].is<bool>() ||
                    !doc["allow_reset"].is<bool>() ||
                    !doc["lease_ms"].is<int>()) {
                    Serial.println("[BLE] FAN_WEB_POLICY rejected: invalid fields");
                } else {
                    const bool allowStart = doc["allow_start"].as<bool>();
                    const bool allowReset = doc["allow_reset"].as<bool>();
                    const int leaseMs = doc["lease_ms"].as<int>();
                    if (leaseMs < 1000 || leaseMs > 10000 ||
                        (allowStart && allowReset)) {
                        local_webserver_set_fan_cloud_policy(false, false, 0);
                        Serial.println("[BLE] FAN_WEB_POLICY rejected: invalid policy/lease");
                    } else {
                        local_webserver_set_fan_cloud_policy(
                            allowStart, allowReset, static_cast<uint32_t>(leaseMs));
                        Serial.printf("[BLE] FAN_WEB_POLICY accepted: START=%s RESET=%s LEASE=%d ms\n",
                                      allowStart ? "ALLOW" : "DENY",
                                      allowReset ? "ALLOW" : "DENY",
                                      leaseMs);
                    }
                }
            }
#endif
#endif
        } else {
            if (rxValue == "ON" || rxValue == "1") {
                handle_relay_command(true);
            } else if (rxValue == "OFF" || rxValue == "0") {
                handle_relay_command(false);
            }
        }
    }
};

void ble_service_init() {
    Serial.printf("[BLE] Khoi tao Bluetooth ten: %s\n", DEVICE_NAME);
    BLEDevice::init(DEVICE_NAME);

    BLEDevice::setMTU(512);

    pServer = BLEDevice::createServer();
    pServer->setCallbacks(new ServerCallbacks());

    BLEService *pService = pServer->createService(SERVICE_UUID);

    pTelemetryChar = pService->createCharacteristic(
        CHAR_TELEMETRY_UUID,
        BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY
    );

    pCommandChar = pService->createCharacteristic(
        CHAR_COMMAND_UUID,
        BLECharacteristic::PROPERTY_WRITE
    );
    pCommandChar->setCallbacks(new CommandCallbacks());

    pService->start();

    BLEAdvertising *pAdvertising = BLEDevice::getAdvertising();
    pAdvertising->addServiceUUID(SERVICE_UUID);
    pAdvertising->setScanResponse(true);
    pAdvertising->setMinPreferred(0x06);
    BLEDevice::startAdvertising();
    Serial.println("[BLE] Dang phat quang ba, san sang ket noi...");
}

void ble_service_send_telemetry(
    float temp, float ax, float ay, float az,
    int ai_state, int pwm
) {
    if (pServer == nullptr || pTelemetryChar == nullptr) return;

    bool isConnected = (pServer->getConnectedCount() > 0);

    if (isConnected && !oldDeviceConnected) {
        oldDeviceConnected = true;
    }
    if (!isConnected && oldDeviceConnected) {
        oldDeviceConnected = false;
        pServer->startAdvertising();
    }

    if (!isConnected) return;

    JsonDocument doc;
    doc["id"] = DEVICE_ID;
#if defined(USE_PUMP_CONFIG)
    const PumpProtectionSnapshot pump = pump_protection_snapshot();
    doc["temp"] = serialized(String(pump.temp, 1));
    doc["temp_valid"] = pump.temp_valid;
#else
    doc["temp"] = serialized(String(temp, 1));
#endif
    doc["ax"] = serialized(String(ax, 2));
    doc["ay"] = serialized(String(ay, 2));
    doc["az"] = serialized(String(az, 2));
#if defined(USE_PUMP_CONFIG)
    doc["relay"] = pump.relay_on ? 1 : 0;
#else
    doc["relay"] = relay_get_state() ? 1 : 0;
#endif
    doc["ai"] = ai_state;

    if (pwm >= 0 && pwm <= 255) {
        doc["pwm"] = pwm;
    }

#if defined(USE_PUMP_CONFIG)
    doc["protection_locked"] = pump.locked;
#elif defined(USE_FAN_CONFIG)
    // T07: report PWM, lock, and sensor/temp state from the same synchronized snapshot.
    uint8_t t07Pwm = 0;
    bool t07Locked = true;
    bool mpuReady = false, resetReady = false, tempReady = false;
    float snapTemp = 0.0f;
    t07_fan_telemetry_snapshot(t07Pwm, t07Locked, mpuReady, resetReady, tempReady, snapTemp);
    doc["temp"] = serialized(String(tempReady ? snapTemp : 0.0f, 1));
    doc["temp_valid"] = tempReady;
    doc["mpu_valid"] = mpuReady;
    doc["reset_ready"] = resetReady;
    doc["local_authority"] = true;
    doc["pwm"] = t07Pwm;
    doc["protection_locked"] = t07Locked;
#endif
#if defined(USE_FAN_CONFIG)
    char payload[320];
#else
    char payload[224];
#endif
    if (measureJson(doc) >= sizeof(payload)) {
        Serial.println("[BLE] Telemetry too large");
        return;
    }

    serializeJson(doc, payload, sizeof(payload));
    pTelemetryChar->setValue((uint8_t*)payload, strlen(payload));
    pTelemetryChar->notify();

    Serial.printf("[BLE TX]: %s\n", payload);
}

bool ble_is_connected() {
    return (pServer != nullptr && pServer->getConnectedCount() > 0);
}
