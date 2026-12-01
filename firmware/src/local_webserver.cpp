#include "local_webserver.h"

#include <ArduinoJson.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_system.h>
#include <math.h>

#include "ble_service.h"
#include "relay.h"

#if defined(USE_FAN_CONFIG)
bool fan_protection_is_locked();
#endif

// Optional local file, excluded from Git. Without it the node runs SoftAP only.
#if __has_include("local_wifi_secrets.h")
#include "local_wifi_secrets.h"
#endif
#ifndef T07_STA_SSID
#define T07_STA_SSID ""
#endif
#ifndef T07_STA_PASSWORD
#define T07_STA_PASSWORD ""
#endif

namespace {
WebServer server(80);
String deviceName;
String deviceId;
String apName;
String httpPassword;
LocalPwmSetter pwmSetter = nullptr;
LocalPwmGetter pwmGetter = nullptr;
SensorData latest{};
bool hasData = false;
uint32_t latestAt = 0;
int aiState = -1;
float aiConfidence = 0.0f;
bool initialized = false;

constexpr uint32_t SENSOR_FRESH_MS = 3000;
// T07: The existing Gateway authorizes start/reset using CoreIOT attributes.
// No such authorization is delivered to this HTTP server in develop 0d7885e.
// Keep stop requests available; never use local UNLOCKED as Cloud authorization.
constexpr const char* LOCAL_START_BLOCK_REASON =
    "Start blocked: shared Cloud protection and command arbitration not integrated";

// Build an individual password on first boot and keep it in ESP32 NVS.
// Never commit passwords to firmware source or Git.
String loadDevicePassword() {
    Preferences prefs;
    if (!prefs.begin("t07-web", false)) {
        Serial.println("[WEB] Cannot open NVS; Webserver disabled");
        return "";
    }
    String password = prefs.getString("password", "");
    if (password.length() < 12) {
        static const char alphabet[] =
            "ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz23456789";
        password = "";
        for (int i = 0; i < 16; ++i) {
            password += alphabet[esp_random() % (sizeof(alphabet) - 1)];
        }
        if (prefs.putString("password", password) == 0) {
            Serial.println("[WEB] Cannot save password to NVS");
            password = "";
        }
    }
    prefs.end();
    return password;
}

bool authenticate() {
    if (server.authenticate("admin", httpPassword.c_str())) return true;
    server.requestAuthentication();
    return false;
}

void replyJson(int code, JsonDocument& doc) {
    String body;
    serializeJson(doc, body);
    server.sendHeader("Cache-Control", "no-store");
    server.send(code, "application/json; charset=utf-8", body);
}

void replyError(int code, const char* error) {
    JsonDocument doc;
    doc["success"] = false;
    doc["error"] = error;
    replyJson(code, doc);
}

void handleStatus() {
    if (!authenticate()) return;
    JsonDocument doc;
    doc["device"] = deviceId;
    doc["name"] = deviceName;
    doc["uptime_ms"] = millis();
    doc["ble_connected"] = ble_is_connected();
#if defined(USE_FAN_CONFIG)
    doc["relay"] = relay_get_state() ? 1 : 0;
    doc["protection_locked"] = fan_protection_is_locked();
    doc["protection_service"] = "LOCAL";
#elif defined(USE_PUMP_CONFIG)
    const PumpProtectionSnapshot protection = pump_protection_snapshot();
    // Use one mutex-protected snapshot for PUMP relay and protection status.
    doc["relay"] = protection.relay_on ? 1 : 0;
    doc["protection_locked"] = protection.locked;
    doc["protection_service"] = "LOCAL";
    doc["protection_temperature_valid"] = protection.temp_valid;
#endif
    // These cloud/alarm attributes are not transported by the current local
    // Webserver API; expose null so the dashboard displays N/A, not a guess.
    doc["local_start_enabled"] = false;
    doc["local_reset_enabled"] = false;
    doc["local_control_mode"] = "STOP_ONLY";
    doc["local_control_reason"] = LOCAL_START_BLOCK_REASON;
    doc["cloud_protection_phase"] = nullptr;
    doc["lock_requested"] = nullptr;
    doc["alarm_flag"] = nullptr;
    doc["pwm_supported"] = pwmSetter != nullptr && pwmGetter != nullptr;
    if (pwmGetter) doc["pwm"] = pwmGetter();
    else doc["pwm"] = nullptr;
    doc["sensor_available"] = hasData;
    doc["sensor_fresh"] = hasData && (uint32_t)(millis() - latestAt) <= SENSOR_FRESH_MS;
    doc["sensor_age_ms"] = hasData ? (uint32_t)(millis() - latestAt) : 0;
    doc["sensor_ok"] = hasData && latest.is_valid;
    doc["sensor_mock"] = hasData && latest.is_mock;
    doc["sensor_error"] = hasData ? static_cast<int>(latest.status) : -1;
    doc["ai"] = aiState;
    if (isfinite(aiConfidence)) doc["ai_confidence"] = aiConfidence;
    else doc["ai_confidence"] = nullptr;

    const bool mpu_ok = hasData && !(latest.status & SENSOR_ERR_MPU);
    const bool ds_ok = hasData && !(latest.status & SENSOR_ERR_DS18B20);
    if (ds_ok && isfinite(latest.temp)) doc["temp"] = latest.temp;
    else doc["temp"] = nullptr;
    if (mpu_ok && isfinite(latest.ax) && isfinite(latest.ay)
        && isfinite(latest.az) && isfinite(latest.vibration_rms)) {
        doc["ax"] = latest.ax;
        doc["ay"] = latest.ay;
        doc["az"] = latest.az;
        doc["vibration_xy"] = latest.vibration_rms;
    } else {
        doc["ax"] = nullptr;
        doc["ay"] = nullptr;
        doc["az"] = nullptr;
        doc["vibration_xy"] = nullptr;
    }
    doc["ap_ip"] = WiFi.softAPIP().toString();
    doc["sta_connected"] = WiFi.status() == WL_CONNECTED;
    if (WiFi.status() == WL_CONNECTED) doc["sta_ip"] = WiFi.localIP().toString();
    else doc["sta_ip"] = nullptr;
    replyJson(200, doc);
}

void handleRelay() {
    if (!authenticate()) return;
    if (!server.hasArg("plain")) {
        replyError(400, "JSON body required");
        return;
    }
    JsonDocument request;
    if (deserializeJson(request, server.arg("plain"))) {
        replyError(400, "Invalid JSON");
        return;
    }
    if (!request["on"].is<bool>()) {
        replyError(400, "Use JSON boolean: {\"on\":true/false}");
        return;
    }
    const bool on = request["on"].as<bool>();
#if defined(USE_FAN_CONFIG)
    replyError(403, "FAN relay control is not exposed by T07");
    return;
#elif defined(USE_PUMP_CONFIG)
    // T07: ON requires the same Cloud authorization as the existing Gateway.
    // OFF is allowed even when temperature/Cloud/BLE information is unavailable.
    if (on) {
        replyError(409, LOCAL_START_BLOCK_REASON);
        return;
    }
    relay_set(false);                 // SAME driver as BLE RELAY_ON/OFF.
    const PumpProtectionSnapshot observed = pump_protection_snapshot();
    const bool matches = !observed.relay_on;
    JsonDocument response;
    response["success"] = matches;
    response["relay"] = observed.relay_on ? 1 : 0;
    response["protection_locked"] = observed.locked;
    // Observation after the request, not an atomic acknowledgement of this command.
    response["confirmation"] = "observed_state";
    if (!matches) response["error"] = "Requested OFF not observed";
    replyJson(matches ? 200 : 409, response);
#else
    replyError(404, "Relay not supported");
#endif
}

void handlePwm() {
    if (!authenticate()) return;
    if (!pwmSetter || !pwmGetter) {
        replyError(404, "PWM not yet supported by this firmware");
        return;
    }
    if (!server.hasArg("plain")) {
        replyError(400, "JSON body required");
        return;
    }
    JsonDocument request;
    if (deserializeJson(request, server.arg("plain"))) {
        replyError(400, "Invalid JSON");
        return;
    }
    if (!request["value"].is<int>()) {
        replyError(400, "PWM value must be an integer 0..255");
        return;
    }
    const int value = request["value"].as<int>();
    if (value < 0 || value > 255) {
        replyError(400, "PWM value out of range 0..255");
        return;
    }
    // T07: The FAN setter and protection callbacks do not share a mutex yet.
    // Do not issue positive PWM from HTTP before the shared safety gate exists.
    if (value > 0) {
        replyError(409, LOCAL_START_BLOCK_REASON);
        return;
    }
    pwmSetter(static_cast<uint8_t>(value));
    const uint8_t observed = pwmGetter();
    const bool matches = observed == value;
    JsonDocument response;
    response["success"] = matches;
    response["pwm"] = observed;
    response["confirmation"] = "observed_state";
    if (!matches) response["error"] = "Requested PWM 0 not observed";
    replyJson(matches ? 200 : 409, response);
}

// Static page hosted entirely on ESP32. No CDN, Internet, or PC gateway needed.
const char WEB_PAGE[] PROGMEM = R"T07HTML(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Industrial Equipment Monitoring | SCADA V8.7 - Unified Controls</title>
<style>
:root{font-family:Arial,"Segoe UI",system-ui,sans-serif;color:#1d2939;background:#f1f3f6;font-synthesis:none}
*{box-sizing:border-box}
body{margin:0;min-width:320px;background:#f1f3f6}
button,input{font:inherit}
.topbar{height:38px;background:#1689e8;color:#fff;display:flex;align-items:center;justify-content:space-between;padding:0 18px;gap:12px;box-shadow:0 2px 5px #173b6526}
.topbrand{font-size:13px;font-weight:750;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.topactions{display:flex;align-items:center;gap:17px;font-size:11px;white-space:nowrap}
.topactions span{opacity:.95}.topactions .edit{border:1px solid #ffffff85;border-radius:5px;padding:5px 9px}
.shell{max-width:1840px;margin:0 auto;padding:13px 15px 22px}
h1{font-size:clamp(19px,1.8vw,27px);font-weight:650;margin:0 0 12px;color:#202b3a;letter-spacing:-.35px}
.device-grid,.chart-grid,.alarm-grid{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:12px}
.panel{background:#fff;border:1px solid #dce2e9;border-radius:9px;box-shadow:0 1px 3px #1b36500c;min-width:0;overflow:hidden}
.device-panel{padding:9px 10px 10px}
.device-head{height:39px;border-radius:6px;display:flex;align-items:center;gap:9px;padding:5px 11px;margin-bottom:8px}
.device-head.fan{background:#eef4ff}.device-head.pump{background:#eaf8f4}
.device-icon{width:24px;height:24px;border-radius:5px;display:grid;place-items:center;color:#fff;font-size:13px;font-weight:800}
.fan .device-icon{background:#2864d9}.pump .device-icon{background:#159b8b}
.device-title{font-size:13px;font-weight:800;line-height:1.1}.device-subtitle{font-size:9px;color:#738092;margin-top:2px}
.state-badge{margin-left:auto;font-size:9px;font-weight:800;padding:5px 8px;border-radius:5px;background:#f2f4f7;color:#687386}
.state-badge.ok{background:#e7f6ed;color:#16804c}.state-badge.warn{background:#fff3dc;color:#9a650c}.state-badge.bad{background:#fdeaea;color:#b42318}
.metrics{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:8px;margin-bottom:8px}
.metric{height:55px;border:1px solid #e0e6ed;border-radius:6px;background:#f9fbfd;padding:7px 10px;display:flex;flex-direction:column;justify-content:center;min-width:0}
.metric label{font-size:9px;font-weight:750;color:#778394;letter-spacing:.25px;text-transform:uppercase}
.metric strong{font-size:19px;line-height:1.25;color:#1e2938;font-weight:750;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.protection{min-height:43px;border-radius:6px;padding:7px 10px;margin-bottom:8px;border:1px solid #e8e5d8;background:#fffaf0;border-left:4px solid #d69a36}
.protection.pump-protection{background:#f5f8fb;border-color:#e1e7ed;border-left-color:#94a3b8}
.protection b{display:block;font-size:10px;font-weight:800;color:#344054;letter-spacing:.15px}
.protection small{display:block;font-size:8.5px;color:#7a8492;margin-top:3px;line-height:1.35;overflow-wrap:anywhere}
.control-strip{min-height:34px;display:flex;align-items:center;gap:8px;padding:2px 1px}
.control-label{font-size:10px;font-weight:750;color:#344054;min-width:58px}
.range-wrap{flex:1;min-width:55px;display:flex;align-items:center}
input[type=range]{width:100%;accent-color:#2864d9;height:18px;cursor:pointer}
.control-value{font-size:9px;color:#667085;min-width:44px;text-align:right;font-weight:700}
.btn{height:29px;border:1px solid #d0d7e2;background:#fff;color:#344054;border-radius:5px;padding:0 10px;font-size:9px;font-weight:800;cursor:pointer;white-space:nowrap}
.btn.primary{background:#2864d9;border-color:#2864d9;color:#fff}
.btn.teal{background:#159b8b;border-color:#159b8b;color:#fff}
.btn:disabled{opacity:.45;cursor:not-allowed}
.power-state{min-width:82px;height:29px;border:1px solid #d0d7e2;border-radius:5px;background:#fff;color:#344054;font-size:10px;font-weight:800;cursor:pointer}
.power-state.on{background:#e7f6ed;border-color:#a8dec0;color:#16794a}
.power-state.off{background:#f2f4f7;color:#667085}
.chart-grid{margin-top:12px}
.chart-panel{border-top:3px solid #2864d9}
.chart-panel.pump-chart{border-top-color:#159b8b}
.section-head{height:42px;padding:8px 11px 5px;display:flex;align-items:center;justify-content:space-between;gap:10px}
.section-title{font-size:11px;font-weight:800;color:#263548}
.section-sub{font-size:8.5px;color:#8a94a3;margin-top:3px}
.chart-tools{display:flex;gap:10px;color:#475467;font-size:12px}
.chart-wrap{height:158px;padding:0 9px 8px}
canvas{width:100%;height:100%;display:block}
.alarm-grid{margin-top:12px}
.alarm-panel{min-height:145px;border-top:3px solid #2864d9}
.alarm-panel.pump-alarm{border-top-color:#159b8b}
.alarm-head{height:48px;padding:8px 11px;display:flex;justify-content:space-between;align-items:center}
.alarm-title{font-size:11px;font-weight:800;color:#263548}
.alarm-sub{font-size:9px;color:#7e8998;margin-top:3px}
.alarm-table{width:100%;border-collapse:collapse;table-layout:fixed;font-size:9px}
.alarm-table th{height:29px;text-align:left;color:#7c8796;font-weight:600;border-top:1px solid #e8edf2;border-bottom:1px solid #e8edf2;padding:0 8px}
.alarm-table td{padding:8px;color:#667085;border-bottom:1px solid #f0f2f5;overflow-wrap:anywhere}
.alarm-empty{text-align:center!important;padding:18px!important;color:#98a2b3!important}
.footer{font-size:9px;color:#7b8794;padding:10px 2px 0;display:flex;justify-content:space-between;gap:8px;flex-wrap:wrap}
@media(max-width:850px){.device-grid,.chart-grid,.alarm-grid{grid-template-columns:1fr}.chart-wrap{height:190px}}
@media(max-width:520px){.shell{padding:10px 8px 18px}.topbar{padding:0 9px}.topbrand{font-size:10px}.topactions{gap:8px;font-size:9px}.device-panel{padding:7px}.metric{height:51px;padding:6px}.metric strong{font-size:16px}.control-label{min-width:47px}.btn{padding:0 7px;font-size:8px}.power-state{min-width:62px}.chart-wrap{height:165px}}

/* T07 V8.7: CoreIOT-inspired local dashboard */
:root,body{background:#e8eff4;color:#142b40}
.topbar{height:78px;background:#2095e8;padding:0 24px;box-shadow:0 1px 4px #0003}.topbrand{font-size:22px}.topactions{font-size:18px;gap:24px}
.shell{max-width:none;padding:0 14px 22px}h1{background:#eee;margin:0 -14px 14px;padding:18px 24px;font-size:clamp(23px,2.1vw,38px);font-weight:600;letter-spacing:0}
.device-grid,.chart-grid,.alarm-grid{gap:14px}.panel{border-radius:13px;box-shadow:0 1px 2px #1b365009}.device-panel{padding:12px;border-left:5px solid #2864d9}.device-panel.pump{border-left-color:#0b9186}
.device-head{height:58px;border-radius:13px;padding:7px 11px;gap:14px;margin-bottom:9px;color:#fff}.device-head.fan{background:linear-gradient(105deg,#19469b,#245fe0)}.device-head.pump{background:linear-gradient(105deg,#09615e,#0b9186)}
.device-icon{height:43px;width:43px;border-radius:10px;border:1px solid #ffffff60;font-size:23px}.fan .device-icon,.pump .device-icon{background:#ffffff20}.device-title{font-size:23px}.device-subtitle{font-size:13px;color:#fff}.state-badge{font-size:12px;padding:10px 14px;border-radius:9px;color:#314051;background:#e4eaf3}
.metrics{gap:12px;margin-bottom:9px}.metric{height:clamp(98px,8.2vw,148px);padding:12px 13px;border-radius:11px;background:#ebf2ff;border-color:#ccd9eb;border-left:5px solid #2864d9}.pump .metric{background:#e5f5f1;border-color:#c3e0d9;border-left-color:#0b9186}.metric label{font-size:13px;color:#17447d;text-transform:none;letter-spacing:0}.pump .metric label{color:#075b55}.metric strong{font-size:clamp(23px,1.8vw,32px);color:#142b40}
.protection,.protection.pump-protection{background:#f4f6fa;border-color:#dce1e8;border-left-color:#98a5b5;border-radius:10px;min-height:55px;padding:7px 10px;margin-bottom:9px}.protection b{font-size:14px}.protection small{font-size:12px;color:#475569}.protection.locked{background:#fff6e6;border-left-color:#d38c24}
.control-strip{border-top:1px solid #e4e8ed;min-height:46px;padding-top:6px;gap:10px}.control-label{font-size:13px;min-width:auto;color:#142b40}.control-value{font-size:12px;color:#344054}.btn{height:38px;border-radius:10px;font-size:12px;padding:0 14px}.btn:disabled{opacity:1;background:#e8edf4;border-color:#e8edf4;color:#64748b}.power-state{height:46px;min-width:128px;border-radius:30px;display:flex;align-items:center;justify-content:space-between;padding:5px 15px 5px 5px;font-size:14px}.power-state:before{content:'';width:33px;height:33px;border-radius:50%;background:#fff;box-shadow:0 1px 4px #0002}.power-state.on{flex-direction:row-reverse;padding:5px 5px 5px 15px}.power-state:disabled{opacity:.75;cursor:not-allowed}#pumpPowerHint{display:none}
.chart-grid,.alarm-grid{margin-top:14px}.section-head{height:65px;padding:10px 9px}.section-title,.alarm-title{font-size:18px;color:#142b40}.section-sub,.alarm-sub{font-size:14px;color:#86919c}.chart-wrap{height:clamp(165px,10vw,205px);padding:0 8px}.legend{display:flex;justify-content:center;gap:20px;padding:10px;font-size:14px;color:#475569}.dot{display:inline-block;width:10px;height:10px;border-radius:50%;margin-right:4px;background:#2864d9}.dot.y{background:#0b9186}.dot.z{background:#d38617}.alarm-panel{min-height:500px}.alarm-head{height:76px;padding:10px 12px}.alarm-table{font-size:15px}.alarm-table th{height:50px;border-top:0;padding:0 14px}.alarm-table th:first-child{width:35%}.alarm-table th:nth-child(2){width:15%}.alarm-table td{padding:12px 14px}.alarm-empty{height:360px;color:#253343!important;font-size:18px}.footer{font-size:12px}.chart-tools button,.alarm-head button,.topactions button{border:0;background:transparent;color:inherit;cursor:pointer;font-size:18px}.chart-panel:fullscreen,.alarm-panel:fullscreen{background:#fff;padding:15px}.chart-panel:fullscreen .chart-wrap{height:80vh}
@media(max-width:850px){.topbar{height:55px;padding:0 12px}.topbrand{font-size:14px}.topactions{font-size:11px;gap:8px}.metric{height:96px}.alarm-panel{min-height:300px}.alarm-empty{height:180px}.section-title,.alarm-title{font-size:15px}.control-strip{gap:6px}.btn{padding:0 9px;font-size:10px}.control-value{font-size:10px}.device-title{font-size:18px}.metric label{font-size:10px}}
</style>
</head>
<body>
<header class="topbar">
  <div class="topbrand">Industrial Equipment Monitoring | SCADA V8.7 - Unified Controls</div>
  <div class="topactions"><span>◷ Realtime · last 1 minute</span><button id="exportAll" title="Export local samples CSV">⇩</button></div>
</header>
<main class="shell">
  <h1>Industrial Equipment Monitoring | SCADA V8.7 - Unified Controls</h1>

  <section class="device-grid">
    <article class="panel device-panel fan" id="fanPanel">
      <div class="device-head fan">
        <span class="device-icon">F</span>
        <div><div class="device-title">FAN</div><div class="device-subtitle">Industrial Fan Unit</div></div>
        <span class="state-badge" id="fanBadge">WAITING</span>
      </div>
      <div class="metrics">
        <div class="metric"><label>TEMPERATURE · LAST REPORTED</label><strong id="fanTemp">N/A</strong></div>
        <div class="metric"><label>TinyML · LAST REPORTED</label><strong id="fanAi">N/A</strong></div>
      </div>
      <div class="protection">
        <b>PROTECTION · <span id="fanProtection">STATUS N/A</span></b>
        <small id="fanProtectionDetails">Offline · waiting for FAN node telemetry</small>
      </div>
      <div class="control-strip">
        <span class="control-label">PWM</span>
        <div class="range-wrap"><input id="fanPwmSlider" type="range" min="0" max="255" value="0" disabled aria-label="FAN PWM"></div>
        <span class="control-value" id="fanPwmValue">N/A / 255</span>
        <button class="btn primary" id="fanPwmApply" disabled>APPLY</button>
        <button class="btn" id="fanReset" disabled title="Reset endpoint is not exposed by current firmware">RESET · WAIT</button>
      </div>
    </article>

    <article class="panel device-panel pump" id="pumpPanel">
      <div class="device-head pump">
        <span class="device-icon">P</span>
        <div><div class="device-title">PUMP</div><div class="device-subtitle">Industrial Pump Unit</div></div>
        <span class="state-badge" id="pumpBadge">WAITING</span>
      </div>
      <div class="metrics">
        <div class="metric"><label>TEMPERATURE · LAST REPORTED</label><strong id="pumpTemp">N/A</strong></div>
        <div class="metric"><label>RELAY · LAST REPORTED</label><strong id="pumpRelay">N/A</strong></div>
      </div>
      <div class="protection pump-protection">
        <b>PROTECTION · <span id="pumpProtection">STATUS N/A</span></b>
        <small id="pumpProtectionDetails">Offline · waiting for PUMP node telemetry</small>
      </div>
      <div class="control-strip">
        <span class="control-label">Pump power</span>
        <button class="power-state off" id="pumpPower" disabled>OFF</button>
        <span class="control-value" id="pumpPowerHint">Relay control</span>
        <span style="flex:1"></span>
        <button class="btn" id="pumpReset" disabled title="Reset endpoint is not exposed by current firmware">RESET · WAIT</button>
      </div>
    </article>
  </section>

  <section class="chart-grid">
    <article class="panel chart-panel">
      <div class="section-head"><div><div class="section-title">⌁ FAN | Real-time 3-axis acceleration</div><div class="section-sub">Realtime · last 1 minute</div></div><div class="chart-tools"><button data-export="fan" title="Export CSV">⇩</button><button data-full title="Fullscreen">⛶</button></div></div>
      <div class="chart-wrap"><canvas id="fanChart" aria-label="FAN real-time three-axis acceleration"></canvas></div><div class="legend"><span><i class="dot"></i>X · ax</span><span><i class="dot y"></i>Y · ay</span><span><i class="dot z"></i>Z · az</span></div>
    </article>
    <article class="panel chart-panel pump-chart">
      <div class="section-head"><div><div class="section-title">⌁ PUMP | Real-time 3-axis acceleration</div><div class="section-sub">Realtime · last 1 minute</div></div><div class="chart-tools"><button data-export="pump" title="Export CSV">⇩</button><button data-full title="Fullscreen">⛶</button></div></div>
      <div class="chart-wrap"><canvas id="pumpChart" aria-label="PUMP real-time three-axis acceleration"></canvas></div><div class="legend"><span><i class="dot"></i>X · ax</span><span><i class="dot y"></i>Y · ay</span><span><i class="dot z"></i>Z · az</span></div>
    </article>
  </section>

  <section class="alarm-grid">
    <article class="panel alarm-panel">
      <div class="alarm-head"><div><div class="alarm-title">♧ FAN | Alarm history</div><div class="alarm-sub">◷ Local session · up to 20 events</div></div><button data-full title="Fullscreen">⛶</button></div>
      <table class="alarm-table"><thead><tr><th>Created time ↓</th><th>Type</th><th>Severity</th><th>Status</th></tr></thead><tbody id="fanAlarms"><tr><td colspan="4" class="alarm-empty">No alarms found</td></tr></tbody></table>
    </article>
    <article class="panel alarm-panel pump-alarm">
      <div class="alarm-head"><div><div class="alarm-title">♧ PUMP | Alarm history</div><div class="alarm-sub">◷ Local session · up to 20 events</div></div><button data-full title="Fullscreen">⛶</button></div>
      <table class="alarm-table"><thead><tr><th>Created time ↓</th><th>Type</th><th>Severity</th><th>Status</th></tr></thead><tbody id="pumpAlarms"><tr><td colspan="4" class="alarm-empty">No alarms found</td></tr></tbody></table>
    </article>
  </section>
  <div class="footer"><span id="connectionState">Waiting for local ESP32 Webserver</span><span id="message" role="status">Waiting for telemetry...</span></div>
</main>
<script>
'use strict';
const $=id=>document.getElementById(id);
const colors=['#2864d9','#159b8b','#d99a2b'];
const history={fan:[],pump:[]};
const alarms={fan:[],pump:[]};
let activeDevice=null,lastStatus=null,connected=false,busy=false,pwmDirty=false,refreshing=false;
let commandEpoch=0,commandMessageUntil=0;
const fmt=(v,d=1)=>typeof v==='number'&&Number.isFinite(v)?v.toFixed(d):'N/A';
const lockText=s=>typeof s.protection_locked==='boolean'?(s.protection_locked?'LOCKED':'UNLOCKED'):'STATUS N/A';
const yesNo=v=>typeof v==='boolean'?(v?'YES':'NO'):'N/A';
function addAlarm(device,type,severity,status){
  const list=alarms[device];list.unshift({time:new Date().toLocaleTimeString(),type,severity,status});
  if(list.length>20)list.pop();renderAlarms(device);
}
function renderAlarms(device){
  const body=$(device+'Alarms');body.replaceChildren();
  if(!alarms[device].length){const tr=document.createElement('tr'),td=document.createElement('td');td.colSpan=4;td.className='alarm-empty';td.textContent='No alarms found';tr.appendChild(td);body.appendChild(tr);return;}
  for(const a of alarms[device]){const tr=document.createElement('tr');[a.time,a.type,a.severity,a.status].forEach(v=>{const td=document.createElement('td');td.textContent=v;tr.appendChild(td)});body.appendChild(tr);}
}
function setBadge(device,text,kind){const b=$(device+'Badge');b.textContent=text;b.className='state-badge '+(kind||'');}
function updateProtection(device,s){
  const lock=lockText(s),alarm=typeof s.alarm_flag==='boolean'?(s.alarm_flag?'ACTIVE':'INACTIVE'):'N/A';
  const request=typeof s.lock_requested==='boolean'?(s.lock_requested?'YES':'NO'):'N/A';
  const cloud=typeof s.cloud_protection_phase==='string'?s.cloud_protection_phase:'N/A';
  $(device+'Protection').textContent=lock; $(device+'Protection').closest('.protection').classList.toggle('locked',s.protection_locked===true);
  $(device+'ProtectionDetails').textContent='Local state · Request: '+request+' · Device: '+lock+' · Alarm: '+alarm+' · BLE: '+(s.ble_connected?'CONNECTED':'DISCONNECTED')+' · Cloud: '+cloud+(s.local_control_mode==='STOP_ONLY'?' · HTTP: STOP ONLY':'');
  $(device+'Reset').title=s.local_reset_enabled===false?'Reset requires the existing Gateway protection workflow':'Reset endpoint is not exposed by current firmware';
}
function updateFanControls(s){
  const valid=s.sensor_available===true&&s.sensor_fresh===true&&s.sensor_ok===true;
  const stopOnly=s.local_start_enabled===false;
  const slider=$('fanPwmSlider'),apply=$('fanPwmApply');
  slider.disabled=!connected||busy||!s.pwm_supported||(!stopOnly&&(s.protection_locked!==false||!valid));
  apply.disabled=slider.disabled||(stopOnly&&Number(slider.value)!==0);
  apply.title=stopOnly?'HTTP stop only: select PWM 0 and APPLY':'';
}
function updateDevice(s){
  const d=s.device,valid=s.sensor_available===true&&s.sensor_fresh===true&&s.sensor_ok===true;
  const temp=valid&&Number.isFinite(s.temp)?fmt(s.temp,1)+' °C':'N/A';
  const locked=s.protection_locked===true;
  activeDevice=d;connected=true;
  if(d==='fan'){
    $('fanTemp').textContent=temp;
    const labels=['Idle','Low speed','Normal'];
    $('fanAi').textContent=Number.isInteger(s.ai)&&s.ai>=0?(labels[s.ai]||('Class '+s.ai)):'N/A';
    updateProtection('fan',s);
    setBadge('fan',s.sensor_mock?'SIMULATED':locked?'LOCKED':valid?'ONLINE':'STALE',locked?'bad':valid?'ok':'warn');
    $('fanPwmValue').textContent=s.pwm_supported&&Number.isInteger(s.pwm)?s.pwm+' / 255':'N/A / 255';
    if(!pwmDirty&&s.pwm_supported&&Number.isInteger(s.pwm))$('fanPwmSlider').value=s.pwm; if(pwmDirty)$('fanPwmValue').textContent=$('fanPwmSlider').value+' / 255 (edit)';
    updateFanControls(s);
    $('pumpTemp').textContent='N/A';$('pumpRelay').textContent='N/A';
    $('pumpProtection').textContent='N/A';
    $('pumpProtectionDetails').textContent='This node is not connected to the current ESP32 Webserver';
    setBadge('pump','OFFLINE','');
    $('pumpPower').disabled=true;
    $('pumpPowerHint').textContent='Other node';
    $('pumpPower').textContent='N/A';
    pushSample('fan',s);
  }else{
    $('pumpTemp').textContent=temp;
    $('pumpRelay').textContent=s.relay===1?'ON':s.relay===0?'OFF':'N/A';
    updateProtection('pump',s);
    setBadge('pump',s.sensor_mock?'SIMULATED':locked?'LOCKED':valid?'ONLINE':'STALE',locked?'bad':valid?'ok':'warn');
    $('pumpPower').disabled=busy||(s.relay!==1&&(s.local_start_enabled===false||s.protection_locked!==false||!valid));
    $('pumpPower').title=s.local_start_enabled===false?'HTTP stop only: PUMP ON requires shared protection authorization':'';
    $('pumpPower').textContent=s.relay===1?'ON':'OFF';
    $('pumpPower').className='power-state '+(s.relay===1?'on':'off');
    $('pumpPowerHint').textContent=locked?'Protection locked': 'Relay control';
    $('fanTemp').textContent='N/A';$('fanAi').textContent='N/A';
    $('fanProtection').textContent='N/A';
    $('fanProtectionDetails').textContent='This node is not connected to the current ESP32 Webserver';
    setBadge('fan','OFFLINE','');
    $('fanPwmValue').textContent='N/A / 255';$('fanPwmSlider').disabled=true;$('fanPwmApply').disabled=true;
    pushSample('pump',s);
  }
  $('connectionState').textContent=(s.name||d.toUpperCase())+' · '+(s.ble_connected?'BLE CONNECTED':'BLE DISCONNECTED')+' · '+(s.ap_ip||'Local Webserver');
  if(lastStatus&&lastStatus.device===d){
    if(lastStatus.relay!==s.relay)addAlarm(d,'Relay','Info',s.relay===1?'ON':'OFF');
    if(lastStatus.sensor_fresh&&!s.sensor_fresh)addAlarm(d,'Sensor','Warning','STALE');
    if(lastStatus.sensor_ok!==s.sensor_ok)addAlarm(d,'Sensor',s.sensor_ok?'Info':'Warning',s.sensor_ok?'RECOVERED':'INVALID');
    if(typeof lastStatus.protection_locked==='boolean'&&typeof s.protection_locked==='boolean'&&lastStatus.protection_locked!==s.protection_locked)addAlarm(d,'Protection',s.protection_locked?'Warning':'Info',lockText(s));
    if(lastStatus.ble_connected!==s.ble_connected)addAlarm(d,'BLE','Info',s.ble_connected?'CONNECTED':'DISCONNECTED');
  }
  lastStatus=s;
}
function pushSample(device,s){
  if(s.sensor_available&&s.sensor_fresh&&s.sensor_ok&&[s.ax,s.ay,s.az].every(Number.isFinite)){
    history[device].push({t:Date.now(),v:[s.ax,s.ay,s.az]});if(history[device].length>60)history[device].shift();
  }
  drawChart(device);
}
function drawChart(device){
  const canvas=$(device+'Chart'),rect=canvas.getBoundingClientRect();if(rect.width<1||rect.height<1)return;
  const ratio=Math.min(window.devicePixelRatio||1,2),w=rect.width,h=rect.height;
  canvas.width=Math.round(w*ratio);canvas.height=Math.round(h*ratio);
  const ctx=canvas.getContext('2d');ctx.setTransform(ratio,0,0,ratio,0,0);ctx.clearRect(0,0,w,h);
  const L=history[device].length?40:2,R=8,T=4,B=28,pw=w-L-R,ph=h-T-B;
  const end=Date.now(),start=end-60000;const rows=history[device].filter(p=>p.t>=start);history[device]=rows;
  ctx.strokeStyle='#e8edf2';ctx.lineWidth=1;ctx.font='12px Arial';ctx.fillStyle='#64748b';ctx.textAlign='center';
  for(let i=0;i<=12;i++){const x=L+i*pw/12;ctx.beginPath();ctx.moveTo(x,T);ctx.lineTo(x,T+ph);ctx.stroke();if(i>0&&i<12&& (w>600||i%2===0))ctx.fillText(new Date(start+i*5000).toLocaleTimeString('en-GB'),x,T+ph+19);}
  ctx.strokeStyle='#89939e';ctx.beginPath();ctx.moveTo(L,T+ph);ctx.lineTo(w-R,T+ph);ctx.stroke();
  if(!rows.length)return;
  const vals=rows.flatMap(p=>p.v);let lo=Math.min(...vals),hi=Math.max(...vals);const pad=Math.max(.2,(hi-lo)*.1);lo-=pad;hi+=pad;
  for(let i=0;i<=4;i++){const y=T+i*ph/4;ctx.strokeStyle='#e8edf2';ctx.beginPath();ctx.moveTo(L,y);ctx.lineTo(w-R,y);ctx.stroke();ctx.textAlign='right';ctx.fillText((hi-(hi-lo)*i/4).toFixed(1),L-4,y+4);}
  for(let k=0;k<3;k++){ctx.beginPath();ctx.strokeStyle=colors[k];ctx.lineWidth=1.8;rows.forEach((p,i)=>{const x=L+pw*(p.t-start)/60000,y=T+(hi-p.v[k])/(hi-lo)*ph;if(i===0||p.t-rows[i-1].t>3000)ctx.moveTo(x,y);else ctx.lineTo(x,y);});ctx.stroke();}

}
async function post(path,payload,label){
  if(busy||!connected)return;
  const device=activeDevice;
  busy=true;++commandEpoch;$('fanPwmSlider').disabled=true;$('fanPwmApply').disabled=true;$('pumpPower').disabled=true;
  try{
    const response=await fetch(path,{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(payload)});
    const result=await response.json();
    if(!response.ok||result.success!==true)throw new Error(result.error||'Command rejected by device protection');
    const observed=result.confirmation==='observed_state';
    $('message').textContent=label+(observed?' · requested state observed':' confirmed by device');
    addAlarm(device,label,'Info',observed?'OBSERVED':'APPLIED');
  }catch(e){$('message').textContent=label+' failed: '+e.message;addAlarm(device,label,'Warning','NOT CONFIRMED');}
  finally{if(label==='FAN PWM')pwmDirty=false;commandMessageUntil=Date.now()+5000;busy=false;await refresh();}
}
$('fanPwmSlider').addEventListener('input',()=>{pwmDirty=true;$('fanPwmValue').textContent=$('fanPwmSlider').value+' / 255 (edit)';if(lastStatus&&lastStatus.device==='fan')updateFanControls(lastStatus);});
$('fanPwmApply').addEventListener('click',()=>post('/api/pwm',{value:Number($('fanPwmSlider').value)},'FAN PWM'));
$('pumpPower').addEventListener('click',()=>{if(activeDevice==='pump'&&lastStatus&&lastStatus.device==='pump')post('/api/relay',{on:lastStatus.relay!==1},'PUMP relay');});
async function refresh(){
  if(refreshing||busy)return;refreshing=true;const epoch=commandEpoch;
  try{
    const response=await fetch('/api/status',{cache:'no-store'});if(!response.ok)throw new Error('HTTP '+response.status);
    const s=await response.json();if(s.device!=='fan'&&s.device!=='pump')throw new Error('Unknown device');
    if(busy||epoch!==commandEpoch)return;
    updateDevice(s);if(Date.now()>=commandMessageUntil)$('message').textContent='Realtime · updated '+new Date().toLocaleTimeString();
  }catch(e){
    if(busy||epoch!==commandEpoch)return;
    connected=false;activeDevice=null;
    setBadge('fan','OFFLINE','bad');setBadge('pump','OFFLINE','bad');
    $('connectionState').textContent='ESP32 Webserver disconnected';$('message').textContent=e.message;
    $('fanPwmSlider').disabled=true;$('fanPwmApply').disabled=true;$('pumpPower').disabled=true;
  }finally{refreshing=false;}
}
function exportCsv(nodes){const lines=['device,time,ax,ay,az'];for(const d of nodes)for(const p of history[d])lines.push([d,new Date(p.t).toISOString(),...p.v].join(','));const url=URL.createObjectURL(new Blob([lines.join('\n')],{type:'text/csv'}));const a=document.createElement('a');a.href=url;a.download='t07-local-samples.csv';a.click();setTimeout(()=>URL.revokeObjectURL(url),1000);}
$('exportAll').onclick=()=>exportCsv(['fan','pump']);document.querySelectorAll('[data-export]').forEach(b=>b.onclick=()=>exportCsv([b.dataset.export]));document.querySelectorAll('[data-full]').forEach(b=>b.onclick=()=>{if(document.fullscreenElement)document.exitFullscreen();else b.closest('.panel').requestFullscreen();});
setInterval(()=>{drawChart('fan');drawChart('pump');},1000);
window.addEventListener('resize',()=>{drawChart('fan');drawChart('pump');});
renderAlarms('fan');renderAlarms('pump');drawChart('fan');drawChart('pump');refresh();setInterval(refresh,1000);
</script>
</body>
</html>)T07HTML";

void handlePage() {
    if (!authenticate()) return;
    server.send_P(200, "text/html; charset=utf-8", WEB_PAGE);
}
} // namespace

void local_webserver_begin(const char* name, const char* id,
                           LocalPwmSetter set_pwm, LocalPwmGetter get_pwm) {
    deviceName = name;
    deviceId = id;
    pwmSetter = set_pwm;
    pwmGetter = get_pwm;
    httpPassword = loadDevicePassword();
    if (httpPassword.length() < 12) return;

    apName = String("YOLO_") + deviceId + "_LOCAL";
    const bool hasSta = strlen(T07_STA_SSID) > 0;
    WiFi.mode(hasSta ? WIFI_AP_STA : WIFI_AP);
    if (!WiFi.softAP(apName.c_str(), httpPassword.c_str())) {
        Serial.println("[WEB ERROR] Failed to start SoftAP");
        return;
    }
    if (hasSta) {
        WiFi.setAutoReconnect(true);
        WiFi.begin(T07_STA_SSID, T07_STA_PASSWORD);
        Serial.printf("[WEB] Connecting STA to %s (non-blocking)\n", T07_STA_SSID);
    }

    server.on("/", HTTP_GET, handlePage);
    server.on("/api/status", HTTP_GET, handleStatus);
    server.on("/api/relay", HTTP_POST, handleRelay);
    server.on("/api/pwm", HTTP_POST, handlePwm);
    server.onNotFound([]() { if (authenticate()) replyError(404, "Not found"); });
    server.begin();
    initialized = true;

    Serial.println("[WEB] =========================================");
    Serial.printf("[WEB] SSID: %s\n", apName.c_str());
    Serial.printf("[WEB] Wi-Fi password: %s\n", httpPassword.c_str());
    Serial.println("[WEB] HTTP username: admin");
    Serial.println("[WEB] HTTP password: same as Wi-Fi password");
    Serial.printf("[WEB] AP URL: http://%s\n", WiFi.softAPIP().toString().c_str());
    Serial.println("[WEB] Keep these credentials private; do not commit logs.");
    Serial.println("[WEB] =========================================");
}

void local_webserver_update(const SensorData& data, int state, float confidence) {
    latest = data;
    hasData = true;
    latestAt = millis();
    aiState = state;
    aiConfidence = confidence;
}

void local_webserver_poll() {
    if (!initialized) return;
    server.handleClient();
    // Prints the STA address once. AP remains usable if the router disconnects.
    static bool printedSta = false;
    if (WiFi.status() == WL_CONNECTED && !printedSta) {
        printedSta = true;
        Serial.printf("[WEB] STA URL: http://%s\n", WiFi.localIP().toString().c_str());
    } else if (WiFi.status() != WL_CONNECTED) {
        printedSta = false;
    }
}
