# Industrial IoT Monitoring & Predictive Maintenance (CO3037)

Course Project for **Internet of Things (CO3037)** – Semester 261, Ho Chi Minh City University of Technology (HCMUT).

* **Instructor:** Dr. Le Trong Nhan
* **Source baseline:** branch `fix/t07-direct-control-v2`, commit [`8867839e55fef6778b8e716655a9060f6d9c004d`](https://github.com/tamnguyenphuc06/CO3037-HK26-Industrial-Monitoring/tree/8867839e55fef6778b8e716655a9060f6d9c004d).

## 1. Overview

An end-to-end, three-tier Industrial IoT prototype for monitoring and controlling two industrial equipment models using **ESP32-S3**, **BLE**, a **Python PC IoT Gateway**, and **CoreIOT**.

* **Node 1 (M1 – Ventilation Fan):** MPU6500 three-axis acceleration sensing, DS18B20 temperature sensing, 8-bit PWM fan control (0–255), on-device TinyML classification, device-side protection, and an authenticated local HTTP Webserver.
* **Node 2 (M2 – Water Pump):** DS18B20 temperature sensing, relay ON/OFF control, thermal protection, and an authenticated local HTTP Webserver. PUMP uses the shared sensor module, but vibration monitoring and TinyML inference are not PUMP functions.
* **PC Local IoT Gateway:** Concurrent BLE GATT connections to both nodes, JSON validation, per-node telemetry and freshness tracking, reconnect handling, command dispatch and confirmation using fresh telemetry, an optional command-line control console, and MQTT synchronization with CoreIOT through its Gateway API.
* **CoreIOT:** Gateway entity with distinct FAN/PUMP devices, telemetry, shared protection attributes and RPC integration. The team has configured the **SCADA V8.8 – Unified Controls** Dashboard, which provides separate FAN/PUMP monitoring and control panels, a FAN three-axis acceleration chart and a unified alarm-history section.


## 2. Team Members & Responsibilities

| Member | Full Name | Student ID | GitHub | Role & Core Modules |
| :--- | :--- | :--- | :--- | :--- |
| **TV1** | Đức Phước | 2412805 | [`@titto11yeah-del`](https://github.com/titto11yeah-del) | **PC Gateway, BLE Client, Local Webserver & README (T03, T07, T08, T15):** `gateway_pc/ble_client.py`, `gateway.py`, `mqtt_bridge.py`, `requirements.txt`, `firmware/src/local_webserver.cpp`, `firmware/include/local_webserver.h`; Gateway integration, documentation and testing. |
| **TV2** | Phúc Tâm | 2413065 | [`@tamnguyenphuc06`](https://github.com/tamnguyenphuc06) | **TinyML, FAN PWM, CoreIOT, Protection & Integration (T04, T05, T11, T12, T13, N06):** `sensors.cpp`, `main.cpp` (FAN), `tinyml_interface.cpp/.h`, `tinyml_models/collect_samples.py`, `dataset/`, `lib/`; cloud configuration and reporting. |
| **TV3** | Minh Trí | 2413639 | [`@billy-ng31`](https://github.com/billy-ng31) | **Hardware, Core Firmware, BLE Server, PUMP & Experiments (T03; support T07, T12):** `config_fan.h`, `config_pump.h`, `main.cpp`, `sensors.cpp/.h`, `ble_service.cpp/.h`, `relay.cpp/.h`; wiring, GPIO verification and hardware tests. |


## 3. System Architecture

The system follows a three-tier architecture that separates device-level sensing and control, local data aggregation, and cloud-based supervision. This separation allows the FAN and PUMP nodes to enforce their own protection conditions while the PC Gateway coordinates communication with CoreIOT. Independent local Webservers provide an additional monitoring and control interface without requiring Internet access.

### 3.1. Tier 1 – Field Devices and Sensors

Both field devices use ESP32-S3. Each node has its own BLE identity, sensor configuration, actuator interface, and local Webserver.

| Component | FAN Node (M1) | PUMP Node (M2) |
| :--- | :--- | :--- |
| BLE device name | `YOLO_FAN_NODE` | `YOLO_PUMP_NODE` |
| Sensors | MPU6500 acceleration and DS18B20 temperature | DS18B20 temperature |
| Actuator control | PWM, 0–255 | Relay ON/OFF |
| On-device processing | TinyML operating-state classification | Thermal protection |
| Protection | Device-side interlocks based on lock state and valid sensor data | Device-side thermal and sensor-validity interlocks |
| Local interface | Authenticated HTTP Webserver: monitoring, PWM and conditional Reset | Authenticated HTTP Webserver: monitoring, relay control and conditional Reset |

### 3.2. Tier 2 – PC Local IoT Gateway

The Python Gateway runs on a PC or laptop. It acts as a BLE central/client through Bleak and as an MQTT client for CoreIOT, linking the field devices to the cloud platform.

| Module | Architectural responsibility |
| :--- | :--- |
| `ble_client.py` | Establish concurrent BLE connections, receive notifications, dispatch commands, confirm execution through fresh telemetry, and reconnect when a node disconnects. |
| `gateway.py` | Validate JSON packets, reject malformed or incorrectly identified data, maintain independent node caches and track telemetry freshness (T08). |
| `mqtt_bridge.py` | Register FAN/PUMP devices through the MQTT Gateway API, forward timestamped telemetry, synchronize shared attributes and handle RPC requests/responses (T15). |
| Optional terminal console | Inspect device status and send control commands with the `--control` flag.|


### 3.3. Tier 3 – CoreIOT Cloud Platform

CoreIOT provides a centralized supervision layer through a Gateway entity that manages the FAN and PUMP as distinct downstream devices. Their telemetry and protection snapshots remain separate.

| Platform component | Function |
| :--- | :--- |
| CoreIOT Gateway entity | Downstream device registration, telemetry synchronization, shared attributes and bidirectional RPC. |
| Template & Dashboard | SCADA V8.8 – Unified Controls: separate FAN/PUMP status panels, FAN PWM and PUMP relay controls, Protection/Reset controls and a FAN three-axis acceleration chart. |
| RuleChain | Platform-side alarm and protection-state processing. |
| Notification | Alert delivery according to the configured notification rules. |
| Detect & Record | A unified FAN & PUMP Alarm history widget is present; alarm detection, recording and retrieval behavior require live verification. |

The Gateway integration is implemented in the source. The team's CoreIOT Dashboard is titled **Industrial Equipment Monitoring | SCADA V8.8 - Unified Controls**. Its interface includes:

* **FAN panel:** connection status, last reported temperature and TinyML state, Protection phase and device/alarm/BLE status, a PWM slider (0–255), Apply and conditional Reset controls.
* **PUMP panel:** connection status, last reported temperature and relay state, Protection phase and device/alarm/BLE status, a pump-power switch and conditional Reset control.
* **FAN acceleration chart:** a full-width real-time chart for the X (`ax`), Y (`ay`) and Z (`az`) axes; the dashboard screenshot shows a one-minute time window.
* **Alarm history:** a unified FAN & PUMP Alarm history section is present below the acceleration chart.

### 3.4. Communication and Data Flow

| Communication path | Protocol | Data exchanged |
| :--- | :--- | :--- |
| FAN/PUMP nodes and PC Gateway | BLE GATT | Nodes send JSON telemetry through Notify; the Gateway sends commands through Write and observes subsequent telemetry for confirmation. |
| PC Gateway and CoreIOT | MQTT Gateway API | Separate device registration, timestamped telemetry, shared protection attributes, RPC requests and responses. |
| PC/phone browser and each ESP32 node | Wi-Fi / HTTP | Independent local status monitoring and authenticated control through the node Webserver. |

**BLE telemetry.** The FAN node reports temperature, three-axis acceleration (`ax`, `ay`, `az`), TinyML classification, PWM and protection status. The PUMP node reports temperature, temperature validity, relay state and protection status. PUMP does not measure vibration or perform TinyML inference.

**MQTT Gateway API.** The bridge uses the following topics:

- `v1/gateway/connect`
- `v1/gateway/telemetry`
- `v1/gateway/attributes`
- `v1/gateway/attributes/request`
- `v1/gateway/attributes/response`
- `v1/gateway/rpc`

**Independent local access.** The ESP32 Webservers provide authenticated HTTP access on port 80 through their respective Wi-Fi SoftAPs. Optional STA configuration enables access from the local network. This communication path does not depend on the PC Gateway, CoreIOT, or an Internet connection.

### 3.5. Device Protection

* FAN normally boots at PWM 0 with Protection locked. A positive PWM request requires an unlocked device and fresh valid MPU data (freshness limit: 3 s). Reset requires locked Protection, PWM 0, fresh valid MPU data, and an Idle classification with confidence ≥ 0.60. Sensor validity loss triggers the embedded guard. TinyML classification by itself does not automatically trip FAN in the local firmware.
* PUMP boots with relay OFF and Protection locked. The local thermal interlock trips at temperature ≥ 45 °C, invalid temperature or outdated temperature (limit: 1,500 ms); Reset requires a locked device and valid fresh temperature ≤ 40 °C, and leaves the relay OFF. The Gateway additionally checks the synchronized cloud state for PUMP ON/Reset.
* Cloud RPC control is gated by synchronized protection attributes, relevant device state and fresh telemetry; the FAN PWM console uses device/freshness guards and is not equivalent to the complete cloud RPC guard. Reset never automatically starts either actuator. Do not bypass interlocks to force a Start.

## 4. Technology Mapping (Target: 8.0 / 8.0 Max Points)

| Code | Technology Element | Points | System Implementation |
| :--- | :--- | :---: | :--- |
| **T03** | BLE communication | 1.5 | Separate FAN/PUMP GATT services; bidirectional telemetry/commands, concurrent PC client, stale detection and reconnect. |
| **T04** | On-device TinyML inference | 1.0 | The FAN runs the exported Edge Impulse model on 3-axis acceleration: 100 samples per window, nominal 50 Hz, 50-sample stride; model states Idle / Low speed / Normal. |
| **T05** | TinyML data & training pipeline | 1.0 | Serial CSV acquisition with `tinyml_models/collect_samples.py`, datasets and exported Edge Impulse Arduino library are present. Training, data split and test accuracy require evidence from Edge Impulse. |
| **T07** | On-device Webserver | 1.0 | Both nodes host an embedded HTTP status/control interface with authentication, PWM/relay control and conditional Reset. |
| **T08** | PC Local IoT Gateway | 1.0 | Python Gateway validates/aggregates both BLE streams and dispatches control commands. |
| **T11** | CoreIOT Template & Dashboard | 1.0 | The supplied screenshot confirms the SCADA V8.8 Dashboard interface with separate FAN/PUMP panels, connection/Protection status, PWM/relay and Reset controls, and a full-width FAN acceleration chart. Telemetry and RPC are supported by the source; device/profile exports and live end-to-end acceptance evidence remain required. |
| **T12** | CoreIOT Smart RuleChain | 1.0 | Firmware/Gateway support Protection lock/reset, shared state and confirmation; RuleChain threshold/alarm behavior must be verified on the live platform. |
| **T13** | Threshold Alert Notification | 0.5 | Notification belongs to CoreIOT configuration; the channel, trigger and delivery require live evidence. |
| **T15** | CoreIOT IoT Gateway | 2.0 | MQTT Gateway API registers the two downstream devices, publishes separate telemetry, synchronizes attributes and exchanges RPC messages. Live Gateway entity/device evidence required. |
| **Total** | **Registered technology points** | **10.0** | **Meets the 8.0-point technology target (+2.0 additional points), with extra features extending the system's functionality.** |

| Additional code | Advanced element | Potential points | Status |
| :--- | :--- | :---: | :--- |
| **N06** | Custom Dashboard Detect & Record | +1.0 | The SCADA V8.8 interface includes a unified FAN & PUMP Alarm history widget. Actual recording, retrieval and cleared-alarm history must still be verified on CoreIOT. |

## 5. Repository Structure

```text
CO3037-HK26-Industrial-Monitoring/
├── platformio.ini                 # Root PlatformIO project: node_fan, node_pump
├── firmware/
│   ├── include/
│   │   ├── config_fan.h           # FAN pinout, identity, UUIDs, interval
│   │   ├── config_pump.h          # PUMP pinout, identity, UUIDs, thermal limits
│   │   ├── sensors.h              # Shared MPU6500 / DS18B20 interface
│   │   ├── ble_service.h         # BLE telemetry and commands
│   │   ├── relay.h               # Relay and PUMP Protection
│   │   ├── local_webserver.h     # T07 interface and compile-time control flags
│   │   └── tinyml_interface.h    # FAN TinyML wrapper
│   └── src/
│       ├── main.cpp              # Setup, sampling, PWM, interlocks, main loop
│       ├── sensors.cpp           # Shared sensor driver
│       ├── ble_service.cpp       # BLE GATT server and telemetry
│       ├── relay.cpp             # Relay control and thermal protection
│       ├── local_webserver.cpp  # Embedded HTML/CSS/JS and HTTP API
│       └── tinyml_interface.cpp # Edge Impulse inference
├── gateway_pc/
│   ├── gateway.py                # Packet validation, state cache, freshness
│   ├── ble_client.py             # Executable BLE client, console, reconnect
│   ├── mqtt_bridge.py            # CoreIOT MQTT Gateway API and RPC
│   ├── simulate_nodes.py         # Standalone simulated JSON printed to stdout
│   └── requirements.txt          # Bleak and Paho MQTT dependencies
├── dataset/                      # FAN CSV data (labels and check samples)
├── tinyml_models/
│   ├── collect_samples.py        # Interactive serial-to-CSV data collector
│   └── huong_dan_thu_mau.md      # Documentation placeholder (empty at baseline)
├── lib/
│   └── Fan-Vibration-Predictive-Maintenance_inferencing/
│                                 # Exported Edge Impulse Arduino library
├── tinyml_pipeline/              # Placeholder directory (.gitkeep)
├── coreiot/                       # Placeholder for platform exports (.gitkeep)
├── docs/                          # Placeholder for reports/diagrams (.gitkeep)
├── test/                          # PlatformIO test README; no test cases included
├── .gitignore
└── README.md
```

## 6. Quick Start

Use the repository root (not `firmware/`) for PlatformIO and the commands below. Install Git, Python 3, PlatformIO IDE/Core, and ensure the PC supports Bluetooth LE. The firmware uses the Arduino framework with `esp32-s3-devkitc-1`, `platformio/espressif32@8.0.0`, ArduinoJson, MPU9250_WE (MPU6500 driver), OneWire and DallasTemperature. Serial monitor speed is 115200 baud. The Python Gateway requires `bleak>=0.22,<2.0` and `paho-mqtt>=2.1,<3`.

For a reproducible checkout of the code baseline:

```powershell
git clone --branch fix/t07-direct-control-v2 https://github.com/tamnguyenphuc06/CO3037-HK26-Industrial-Monitoring.git
cd CO3037-HK26-Industrial-Monitoring
git checkout 8867839e55fef6778b8e716655a9060f6d9c004d
git rev-parse HEAD
```


### 1. Tier 1 – Firmware (PlatformIO)

**Wiring and configuration:** Check the actual hardware and supply with the team before connecting or energizing the loads. The code defines these ESP32 GPIOs:

| Signal | FAN (`config_fan.h`) | PUMP (`config_pump.h`) |
| :--- | :---: | :---: |
| DS18B20 data | GPIO 1 | GPIO 1 |
| I²C SDA / SCL | GPIO 11 / 12 | GPIO 11 / 12 |
| FAN PWM / second FAN output (held LOW) | GPIO 6 / 7 | — |
| Relay output | GPIO 4 (optional relay) | GPIO 6 (channel 1) |
| Unused PUMP channel 2 | — | GPIO 7 (set inactive at boot) |

Build and upload the two environments separately. Replace `COMx` and `COMy` with the actual identified serial ports; disconnect or identify each board to avoid uploading the wrong configuration. Close an active serial monitor before uploading.

```powershell
# List available serial ports
pio device list

# Compile both firmware targets
pio run -e node_fan
pio run -e node_pump

# FAN: upload, then inspect Serial output (Ctrl+C to close the monitor)
pio run -e node_fan -t upload --upload-port COMx
pio device monitor -p COMx -b 115200

# PUMP: upload, then inspect Serial output
pio run -e node_pump -t upload --upload-port COMy
pio device monitor -p COMy -b 115200
```


**Local Webserver (T07)**

1. Connect a PC or phone to the respective ESP32 AP: `YOLO_fan_LOCAL` or `YOLO_pump_LOCAL`.
2. Read the Wi-Fi password and AP URL from the board's Serial output. Open that URL, sign in with user `admin` and the same device-specific password. The password is generated and retained in NVS; never publish it in Git, screenshots or logs.
3. Check the node identity, sensor validity, Protection, PWM/relay state and control mode. FAN exposes acceleration and TinyML status; PUMP exposes the temperature and relay state. Test Start/Reset only when the displayed safety conditions are met.
4. For optional connection to a trusted LAN, use the firmware's optional `firmware/include/local_wifi_secrets.h` defining `T07_STA_SSID` and `T07_STA_PASSWORD`, then rebuild. Keep this file local and add it to a local Git exclusion if needed; the baseline `.gitignore` does not explicitly exclude this exact filename. HTTP Basic Authentication is not encryption; keep the interface on a trusted local network and do not expose port 80 to the Internet.

| Mode | Build-time configuration for the corresponding node | Behavior |
| :--- | :--- | :--- |
| `WEB_AND_BLE` (default) | `T07_FAN_WEB_CONTROL=1` or `T07_PUMP_WEB_CONTROL=1`; standalone flag 0 | BLE and authenticated local HTTP control coexist, subject to device interlocks. |
| `STOP_ONLY` | Set/remove the relevant WEB_CONTROL flag to 0; standalone flag 0 | BLE remains active; local HTTP monitors and allows STOP, but not Start/Reset. |
| `LOCAL_ONLY` | WEB_CONTROL flag 0 and corresponding `T07_STANDALONE_FAN=1` or `T07_STANDALONE_PUMP=1` | Authenticated local control with interlocks; BLE is not initialized. For FAN, keep `FAN_SAMPLE_MODE=0`. |

Modes are compile-time choices; the device does not automatically switch them when Internet or BLE is disconnected.

| HTTP endpoint | Method | Request / behavior |
| :--- | :--- | :--- |
| `/` | GET | Embedded Webserver page |
| `/api/status` | GET | Sensor values, device state and local control availability |
| `/api/pwm` | POST | FAN: `{"value":0}` (integer 0–255); positive PWM is guarded |
| `/api/relay` | POST | PUMP: `{"on":false}` (JSON boolean); ON is guarded |
| `/api/reset` | POST | `{"confirm":true}` (explicit confirmation); accepted only when reset is authorized |

### 2. Tier 2 – PC Local IoT Gateway

Open a separate terminal at the repository root. Windows PowerShell example:

```powershell
py -m venv .venv
.\.venv\Scripts\python.exe -m pip install -r gateway_pc/requirements.txt

# Discover YOLO_FAN_NODE and YOLO_PUMP_NODE without opening control connections
.\.venv\Scripts\python.exe gateway_pc/ble_client.py --scan

# Real BLE telemetry only (no MQTT)
.\.venv\Scripts\python.exe gateway_pc/ble_client.py

# Optional command-line console with real BLE
.\.venv\Scripts\python.exe gateway_pc/ble_client.py --control
```

Use separate runs rather than opening multiple Gateway clients for the same devices. On Linux/macOS, create the venv with `python3 -m venv .venv` and replace the Windows Python executable with `.venv/bin/python`, subject to OS BLE permissions/support.

```powershell
.\.venv\Scripts\python.exe gateway_pc/simulate_nodes.py
```

`gateway.py` is an imported validation/state module, not an executable application with `--mode mock` or `--mode ble`. Use `ble_client.py` as the real entry point.

**CoreIOT Gateway configuration (T15)**

Create/select a CoreIOT device configured as a Gateway and obtain its Gateway access token (not the downstream devices' tokens). The MQTT bridge registers distinct downstream device names using Gateway API. Configure the platform's profiles, Dashboard and RuleChains using the team's live/exported configuration.

Set environment variables in the same PowerShell session (replace the token placeholder):

```powershell
$env:COREIOT_HOST = "app.coreiot.io"
$env:COREIOT_PORT = "1883"
$env:COREIOT_TOKEN = "<GATEWAY_ACCESS_TOKEN>"
$env:COREIOT_TLS = "0"
$env:COREIOT_FAN_NAME = "YOLO_FAN_NODE"
$env:COREIOT_PUMP_NAME = "YOLO_PUMP_NODE"
$env:COREIOT_ATTR_FORMAT = "legacy"

.\.venv\Scripts\python.exe gateway_pc/ble_client.py --mqtt --control
```

These host/port/TLS values reproduce the source defaults; for a deployment supporting MQTT over TLS, use the broker's verified TLS port and set `COREIOT_TLS=1`. Avoid sending real credentials over unencrypted networks. `COREIOT_ATTR_FORMAT` can be `legacy` or `new` depending on the server's attribute request format. Do not commit credentials or disclose them in acceptance evidence.

Check the Gateway entity and distinct FAN/PUMP downstream devices, BLE/MQTT connection logs, Latest telemetry, shared attributes and RPC responses. The Protection synchronization uses `protection_requested`, `protection_phase`, and `protection_alarm_active` as shared attributes for each device. Reset acknowledgments and reconciliation are implemented in the Gateway; the live platform must maintain the matching state machine and process acknowledgments.

| RPC method | Parameters | Device |
| :--- | :--- | :--- |
| `setFanPWM` | integer 0–255 or `{"pwm":0}` | FAN |
| `setRelay` | boolean or `{"on":false}` | PUMP for ON/OFF; use PWM for FAN |
| `setFanProtection` | `{"locked":true}` | FAN |
| `resetFanProtection` | `{}` or null | FAN |
| `setPumpProtection` | `{"locked":true}` | PUMP |
| `resetPumpProtection` | `{}` or null | PUMP |

At the optional `gateway>` console, the following commands check state or request STOP without intentionally starting a load:

```text
status
fan pwm 0
pump off
quit
```

After confirming wiring, safe test conditions, and protection state, `fan pwm 128` is an example of a positive FAN PWM request; `pump on` requires a connected MQTT bridge, synchronized NORMAL PUMP state, valid fresh temperature and unlocked Protection. Use `fan pwm <0–255>` instead of the legacy `fan on/off` relay commands for the PWM-controlled FAN. Use the appropriate authenticated Webserver or CoreIOT Reset and verify that Reset leaves the load stopped.

For acceptance, record the actual FAN/PUMP BLE connection and reconnect logs, MQTT registration, per-device telemetry, RPC response and physical state, local Webserver in a browser/phone, rejected invalid requests, Protection/Reset, and platform alarm records. Verify loss/recovery of MQTT and BLE without replaying an unsafe Start. Repeat measurement cases and record real results (elapsed time, trials, min/mean/max); do not substitute configured intervals for measured latency. Stop both loads safely before terminating the Gateway. `quit` / Ctrl+C stops the client, not necessarily the actuators.

### 3. TinyML Data Collection

The committed `node_fan` environment is in normal operation mode, not CSV sampling mode. For supervised FAN sampling only:

1. Keep `SIMULATE_DATA=0` in `firmware/include/config_fan.h`. Temporarily add `-D FAN_SAMPLE_MODE=1` to the FAN environment's build flags in `platformio.ini`; keep standalone mode disabled. Sampling mode bypasses the normal BLE/Webserver/inference loop and initializes PWM to 220/255, so use only an approved, secured test setup and keep the load disconnected until safe to operate. Do not use sampling mode for normal monitoring or control.
2. Build/upload `node_fan` using the commands in Tier 1. Confirm the sampling mode over Serial, then close the monitor so the Python collector can acquire the port.
3. Install PySerial separately (not included in the Gateway requirements), then run the interactive script:

```powershell
.\.venv\Scripts\python.exe -m pip install pyserial
.\.venv\Scripts\python.exe tinyml_models/collect_samples.py
```

The collector prompts for the serial port, label, duration in seconds and sample number. Use the actual class labels `fan_idle`, `fan_low_speed` and `fan_normal` with the corresponding observed physical states. 

The output is `dataset/<label>/<label>_<sample_id:03d>.csv` with `timestamp,ax,ay,az` columns. Timestamps come from ESP32 milliseconds; acceleration is in m/s². The nominal sampling interval is 20 ms (50 Hz); the script reports accepted samples and the estimated rate using ESP32 timestamps.

Use the CSVs for the team's Edge Impulse acquisition/training workflow, separating training and test data. The exported library included under `lib/` supports 100 three-axis samples per window (nominal 2 s); firmware infers every 50 new samples after the first window and reports `ai=0` (Idle), `1` (Low speed), `2` (Normal), or `-1` (unavailable/low confidence). The confidence threshold is 0.60. 

After collecting samples, remove `-D FAN_SAMPLE_MODE=1`, rebuild/upload `node_fan`, and confirm the normal BLE, Webserver, PWM and Protection operation before integrated testing.
