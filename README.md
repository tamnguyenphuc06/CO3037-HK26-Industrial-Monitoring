
$readme = @'
# Industrial Equipment Monitoring

**Internet of Things (CO3037) | Semester 261**

Ho Chi Minh City University of Technology (HCMUT) – VNU-HCM

## 1. Project Overview

Industrial Equipment Monitoring is an IoT system designed to monitor, control, and protect two industrial equipment prototypes: a ventilation fan and a water pump.

The system integrates ESP32-S3 devices, Bluetooth Low Energy (BLE), a PC-based IoT Gateway, and the CoreIoT platform. An on-device TinyML model classifies fan operating states using vibration data.

## 2. Key Features

| Component | Description |
| --- | --- |
| Fan Node | Temperature and vibration monitoring, PWM control, and TinyML inference. |
| Pump Node | Temperature monitoring and ON/OFF control. |
| Local Webserver | Local monitoring and device control without requiring Internet access. |
| PC IoT Gateway | BLE communication, telemetry aggregation, MQTT communication, and RPC forwarding. |
| CoreIoT Dashboard | Remote monitoring, equipment control, real-time visualization, and alarm history. |
| Equipment Protection | Temperature and sensor-validity protection with controlled reset. |
| Notification | Email notifications triggered by configured temperature alarm events. |

## 3. Technologies

| Technology | Purpose |
| --- | --- |
| ESP32-S3 (Yolo:UNO) | Embedded device controller |
| DS18B20 | Temperature measurement |
| MPU6500 | Three-axis acceleration measurement |
| PWM | Fan control |
| BLE | Device-to-gateway communication |
| Python | PC IoT Gateway implementation |
| MQTT / RPC | Cloud telemetry and remote commands |
| Edge Impulse / TinyML | On-device fan state classification |
| CoreIoT | Cloud monitoring and control |
| PlatformIO | Firmware development and compilation |

### Course Requirement Mapping

| Code | Implementation |
| --- | --- |
| T03 | BLE communication |
| T04 | On-device TinyML inference |
| T05 | Data collection, model training, and deployment |
| T07 | Embedded local webserver |
| T08 | PC-based IoT Gateway |
| T11 | CoreIoT Dashboard |
| T12 | RuleChain-based alarm and protection processing |
| T13 | Notification services |
| T15 | Local Gateway and CoreIoT Gateway synchronization |
| N06 | Custom dashboard and event recording |

## 4. Repository Structure

| Directory / File | Description |
| --- | --- |
| `firmware/` | Embedded firmware, sensors, BLE, webserver, and equipment protection |
| `gateway_pc/` | BLE client, MQTT bridge, telemetry processing, and remote commands |
| `tinyml_models/` | TinyML data collection tools |
| `dataset/` | Vibration datasets in CSV format |
| `lib/` | Exported Edge Impulse inference library |
| `coreiot/` | Directory for CoreIoT configuration files |
| `docs/` | Project documentation directory |
| `platformio.ini` | PlatformIO build configuration |

## 5. Getting Started

### 5.1. Prerequisites

- Git
- Visual Studio Code with PlatformIO
- Python 3 (3.10 or later recommended)
- Bluetooth Low Energy capable computer
- CoreIoT account and Gateway Access Token
- ESP32-S3 hardware for physical device operation

### 5.2. Clone the Repository

```powershell
git clone https://github.com/tamnguyenphuc06/CO3037-HK26-Industrial-Monitoring.git
cd CO3037-HK26-Industrial-Monitoring
```

### 5.3. Build Firmware

Run the following commands from the repository root:

```powershell
pio run -e node_fan
pio run -e node_pump
```

Both firmware environments can be compiled without connected hardware.

### 5.4. Upload Firmware

Connect the corresponding ESP32-S3 device and upload its firmware:

```powershell
pio run -e node_fan -t upload
pio run -e node_pump -t upload
```

Open the Serial Monitor:

```powershell
pio device monitor
```

### 5.5. Install Gateway Dependencies

```powershell
python -m venv .venv
.\.venv\Scripts\python.exe -m pip install -r gateway_pc/requirements.txt
```

### 5.6. Configure CoreIoT Credentials

Create a Gateway device in CoreIoT, enable the Is gateway option, and obtain its Access Token.

Configure the environment variables:

```powershell
$env:COREIOT_HOST = "app.coreiot.io"
$env:COREIOT_PORT = "1883"
$env:COREIOT_TOKEN = "<GATEWAY_ACCESS_TOKEN>"
$env:COREIOT_FAN_NAME = "YOLO_FAN_NODE"
$env:COREIOT_PUMP_NAME = "YOLO_PUMP_NODE"
```

Replace GATEWAY_ACCESS_TOKEN with the actual token. Do not commit access tokens or passwords to the repository.

### 5.7. Run the IoT Gateway

```powershell
.\.venv\Scripts\python.exe gateway_pc/ble_client.py --mqtt --control
```

The Gateway discovers the BLE nodes, establishes connections, receives telemetry, and forwards data to CoreIoT.

Available diagnostic commands:

| Command | Description |
| --- | --- |
| `status` | Display node connection status and latest telemetry |
| `quit` | Stop the Gateway application |

### 5.8. Access the Local Webserver

Connect a smartphone or computer to the Wi-Fi access point provided by the ESP32-S3 node.

The SSID, device password, and webserver address are displayed in the Serial Monitor.

Default AP address:

`http://192.168.4.1`

Use the username admin and the device password to access the local monitoring and control interface.

## 6. CoreIoT Dashboard

The SCADA V8.8 Dashboard provides:

- Real-time FAN and PUMP temperature monitoring.
- FAN operating state classification.
- Remote FAN PWM control.
- Remote PUMP ON/OFF control.
- Real-time three-axis acceleration visualization.
- Equipment protection status and reset controls.
- Alarm history and email notifications.

## 7. TinyML Implementation

The classification model is deployed directly on the FAN ESP32-S3 device and processes three-axis acceleration data collected from the MPU6500 sensor.

### Model Configuration

| Parameter | Value |
| --- | --- |
| Input features | X, Y, Z acceleration |
| Nominal sampling frequency | 50 Hz |
| Window size | 100 samples |
| Window duration | 2 seconds |
| Window stride | 50 samples |
| Confidence threshold | 60% |
| Deployment platform | ESP32-S3 |

### Classification Labels

| AI Value | State | Description |
| --- | --- | --- |
| 0 | Idle | Fan is stopped |
| 1 | Low speed | Fan operating at low speed |
| 2 | Normal | Fan operating in the normal trained state |
| -1 | Unknown | Uncertain classification or insufficient confidence |

### Model Development Workflow

1. Collect vibration data from the ESP32-S3.
2. Store acceleration samples in CSV files.
3. Import the dataset into Edge Impulse.
4. Train and evaluate the classification model.
5. Export the model as an Arduino library.
6. Deploy the inference library to the FAN node.

### Data Collection

For additional data collection, enable the dedicated FAN sampling mode (FAN_SAMPLE_MODE=1) and run:

```powershell
.\.venv\Scripts\python.exe -m pip install pyserial
.\.venv\Scripts\python.exe tinyml_models/collect_samples.py
```

The script prompts for the serial port, class label, sample duration, and sample index.

Restore FAN_SAMPLE_MODE=0 before normal system operation.

The TinyML model is used for fan operating state monitoring. Classification results alone do not automatically trigger fan shutdown.

## 8. Equipment Protection

The system implements device-level protection and synchronized protection states.

| Protection Condition | Behavior |
| --- | --- |
| Temperature at or above 45°C | Stop and lock the corresponding equipment |
| Temperature sensor failure | Activate device protection |
| Invalid FAN vibration sensor data | Activate FAN protection |
| Temperature at or below 40°C | Allow reset when other safety conditions are satisfied |
| Active protection lock | Reject commands that start the equipment |
| Successful reset | Unlock protection without automatically restarting equipment |

Alarm events are recorded on CoreIoT and can trigger configured email notifications.

## 9. Team Members

| Member | GitHub | Responsibilities |
| --- | --- | --- |
| Duc Phuoc | [titto11yeah-del](https://github.com/titto11yeah-del) | PC Gateway, BLE Client, Local Webserver |
| Phuc Tam | [tamnguyenphuc06](https://github.com/tamnguyenphuc06) | TinyML, FAN, Dashboard, RuleChain, Notification |
| Minh Tri | [billy-ng31](https://github.com/billy-ng31) | Hardware, Firmware, BLE Server, PUMP |

## 10. References

- [CoreIoT](https://app.coreiot.io/)
- [PlatformIO](https://platformio.org/)
- [Edge Impulse](https://edgeimpulse.com/)
- [Arduino ESP32](https://github.com/espressif/arduino-esp32)
- [Bleak](https://github.com/hbldh/bleak)
- [Eclipse Paho MQTT](https://github.com/eclipse-paho/paho.mqtt.python)
'@

[System.IO.File]::WriteAllText(
    (Join-Path (Get-Location) "README.md"),
    $readme,
    (New-Object System.Text.UTF8Encoding($false))
)

git diff --stat -- README.md
git status --short
