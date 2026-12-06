# T07 – same-origin ESP32 Webserver via BLE (candidate)

## Scope
Base: develop `9de5efb` and UI-only local commit `f160fef`. This candidate replaces the experimental browser-to-loopback adapter, not the develop control/protection code. Do not apply on top of the old uncommitted STEP 4/5 patches. Use a new worktree from `f160fef`. The script additionally verifies the committed baseline differs from develop only in local_webserver.cpp.

* Browser on phone or PC sends same-origin authenticated HTTP requests to the ESP32. No browser token, no loopback API or new TCP listener. The existing per-device Wi-Fi/HTTP password remains required.
* Shared-mode START/ON/PWM-positive and RESET submit a bounded mailbox request; an optional new BLE characteristic carries the request and advisory permissions. The PC Gateway executes the existing RPC and Reset ACK path, including its existing guards. A 202 response means queued, not confirmed. The page polls for completion; never automatically retries commands. Expired/unknown outcomes require checking actual device state.
* STOP/OFF still uses the existing ESP32 driver; cancels an unclaimed local request. A BLE request that has already reached the Gateway or another simultaneous controller can race a STOP, as with multiple controllers in the original distributed system. Do not issue concurrent conflicting commands. This is a lab prototype, not a certified emergency-stop system.
* No changes to main.cpp, relay.cpp, sensors.cpp, TinyML, platformio.ini, existing BLE telemetry/command UUIDs, CoreIOT rule chains or protection thresholds. Existing standalone mode is unchanged. Shared mode requires BLE + MQTT + synchronized CoreIOT state for START/RESET; without them it remains STOP_ONLY. An expired permission never itself locks or stops the actuator. The BLE mailbox inherits the original lab BLE trust model; no new pairing or encryption is claimed.
* Start Gateway with `py -u gateway_pc/ble_client.py --mqtt --control --web-control`. Browser needs only reach the ESP32; PC Gateway needs Internet and BLE. No token entry on the browser. Both firmware and Gateway must be updated for mailbox control. Legacy Gateway/firmware remains usable for original telemetry and cloud control; feature unavailable until both sides support it.

## Validation evidence
Performed on the host in a simulation: 17 Python unit tests (mock bridge and BLE), C++11 mailbox assertions (host compiler), 6 focused JavaScript scenarios (mock request/DOM and the modified post() function). The preparation script checks every replacement anchor exactly once on the actual committed UI baseline before writing. Compact versioned frames (7-byte request, 8-byte policy/ACK) fit the minimum BLE ATT MTU. No actual ESP32 build, hardware BLE/HTTP round trip, browser device test, or end-to-end CoreIOT test was performed for this candidate. Old 9/9 HTTP adapter tests and earlier firmware builds do not validate this new candidate. GitHub direct write returned 403; no remote branch or commit was created.

## Prepare in Windows PowerShell
From the original repository, preserving its uncommitted working tree:

```powershell
git worktree add -b fix/t07-webserver-ble "../T07-webserver-ble-ready" f160fef
cd "../T07-webserver-ble-ready"
py "D:\Downloads\T07_final\prepare_t07.py" --check
py "D:\Downloads\T07_final\prepare_t07.py"
py -m unittest discover -s gateway_pc -p "test_t07_web_control.py" -v
py -m py_compile gateway_pc/ble_client.py gateway_pc/mqtt_bridge.py gateway_pc/t07_web_control.py
node tests/t07/test_web_ui.js
& "$HOME\.platformio\penv\Scripts\platformio.exe" run -e node_fan
& "$HOME\.platformio\penv\Scripts\platformio.exe" run -e node_pump
```

Only run the next command after the preceding one succeeds. The `node` check needs Node.js; the C++ portable test can be rerun if a host compiler is installed: `g++ -std=c++11 -Wall -Wextra -Werror -I firmware/include tests/t07/test_mailbox.cpp -o t07_mailbox_test` then execute the resulting binary. Do not stage the binary. The preparation script checks a clean worktree and exact baseline commit prefix, checks all anchors before writing, and validates Python syntax. Stop if any check fails.

## Stage/publish isolated candidate

```powershell
git add -- firmware/include/ble_service.h firmware/include/t07_web_mailbox.h firmware/src/ble_service.cpp firmware/src/local_webserver.cpp gateway_pc/ble_client.py gateway_pc/mqtt_bridge.py gateway_pc/t07_web_control.py gateway_pc/test_t07_web_control.py tests/t07
git diff --cached --check
git --no-pager diff --cached --stat 9de5efb
git --no-pager diff --cached 9de5efb -- firmware/src/main.cpp firmware/src/relay.cpp firmware/src/sensors.cpp firmware/src/tinyml_interface.cpp platformio.ini
git commit -m "fix(t07): route local web control via BLE without changing develop protection"
git push -u origin fix/t07-webserver-ble
```

The last restricted diff must be empty. Do not force push or merge before actual integration testing. Preserve `gateway_comparison.txt`, earlier worktree and patches. No credentials should be committed.

## Later hardware acceptance
For both nodes, build/upload candidate firmware, run one Gateway (no concurrent session with same CoreIOT token), open ESP32 page from phone and PC. Verify displayed local telemetry, WAIT_RESET permission, RESET leaves actuator stopped, ON/PWM, OFF/PWM=0, cloud state synchronization. With Gateway unavailable verify START/RESET denied and STOP available; do not deliberately bypass protections. Verify FAN TinyML monitoring without new auto-lock and PUMP thermal/invalid-sensor protections remain as develop. DS18B20 intermittently failed under load in earlier real tests; record separately, no fix included here. Do not claim T07 hardware acceptance until evidence exists.

## Quick publishing helper

`publish_t07.ps1` can be run from the original repository root with Windows
PowerShell. It checks the remote develop commit, creates a fresh worktree
and branch `fix/t07-webserver-ble-v1`, checks exact source anchors, runs the
Python and embedded JavaScript tests, builds both firmware environments,
checks the complete staged path allowlist relative to develop, and only then
commits and pushes. Any failing command stops the script; no merge is done.
It requires Git, Python launcher `py`, Node.js and PlatformIO at the normal
user installation path. It does not upload firmware, move secrets, or touch
uncommitted files in the old worktree. If it stops, inspect its output and
continue in the new worktree manually rather than rerunning blindly.

Host JS test evidence was generated against `host_ui_fixture.cpp` (focused
post() fixture), not a fully integrated page. The publishing helper runs the
same checks against the actual integrated C++ source. Firmware compilation,
actual BLE callback behavior and real phone/PC operation remain unverified.
