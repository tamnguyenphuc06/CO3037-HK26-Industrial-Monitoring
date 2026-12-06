"""Optional same-origin ESP32 Webserver control via a separate BLE mailbox.
No browser-to-PC HTTP, no change to existing telemetry, no automatic retry.
"""
import asyncio
import struct
import time

WEB_UUID = "c7170700-2a84-4bc9-9c5f-11a5e0700700"
PHASES = {"NORMAL": 1, "WAIT_RESET": 2, "LOCK_REQUESTED": 3, "RESET_ACK_PENDING_CLOUD": 4}


FLAG_KEYS = ("known", "start", "reset", "busy", "requested", "alarm")

def decode_request(raw):
    if len(raw) != 7:
        raise ValueError("Invalid T07 request size")
    version, ident, action, value = struct.unpack("<BIBB", raw)
    if version != 1 or (not ident and (action or value)):
        raise ValueError("Invalid T07 request version/body")
    return dict(id=ident, action=action, value=value)

def encode_policy(packet):
    flags = sum(int(bool(packet[k])) << i for i,k in enumerate(FLAG_KEYS))
    ack = packet.get("ack", 0)
    if ack and packet.get("ok") is True:
        flags |= 64
    return struct.pack("<BBBBI", 1, flags, packet["phase"], 0, ack)


class WebControl:
    def __init__(self, bridge, locks, pump_ready, states, telemetry_status):
        self.bridge, self.locks, self.pump_ready = bridge, locks, pump_ready
        self.states, self.telemetry_status = states, telemetry_status
        self.active = set()

    def status(self, node):
        shared = self.bridge.protection_snapshot(node)
        state = self.states.get(node) or {}
        known = bool(self.bridge.connected.is_set() and shared is not None
                     and self.telemetry_status(node) == "FRESH")
        shared = shared or {}
        busy = node in self.active or self.locks[node].locked()
        if node == "fan":
            start = (known and shared.get("protection_requested") is False
                     and shared.get("protection_phase") == "NORMAL"
                     and shared.get("protection_alarm_active") is False
                     and state.get("protection_locked") is False)
            reset = (known and shared.get("protection_requested") is True
                     and shared.get("protection_phase") == "WAIT_RESET"
                     and shared.get("protection_alarm_active") is False
                     and state.get("protection_locked") is True and state.get("pwm") == 0)
        else:
            start = known and self.pump_ready(self.bridge)
            reset = known and self.pump_ready(self.bridge, reset=True)
        return dict(known=known, start=bool(start and not busy), reset=bool(reset and not busy),
                    busy=busy, phase=PHASES.get(shared.get("protection_phase"), 0),
                    requested=shared.get("protection_requested") is True,
                    alarm=shared.get("protection_alarm_active") is True)

    async def execute(self, node, body, received_at):
        if time.monotonic()-received_at > 2 or not isinstance(body, dict):
            return False
        status = self.status(node)
        action, value = body.get("action"), body.get("value")
        if type(action) is not int or status["busy"]:
            return False
        if action == 1 and status["start"] and type(value) is int:
            if node == "fan" and 1 <= value <= 255:
                method = "setFanPWM"
            elif node == "pump" and value == 1:
                method, value = "setRelay", True
            else:
                return False
        elif action == 2 and status["reset"] and type(value) is int and value == 0:
            method = "resetFanProtection" if node == "fan" else "resetPumpProtection"
            value = None
        else:
            return False
        self.active.add(node)
        try:
            result = await self.bridge.execute_rpc(node, value, method=method)
            return isinstance(result, dict) and result.get("success") is True
        finally:
            self.active.discard(node)

    async def session(self, node, client):
        # One poller per BLE connection; never replay an observed request.
        last_id = 0
        while client.is_connected:
            try:
                packet = self.status(node)
                raw = await asyncio.wait_for(client.read_gatt_char(WEB_UUID), 2)
                received = time.monotonic()
                body = decode_request(bytes(raw))
                ident = body.get("id") if isinstance(body, dict) else None
                if type(ident) is int and 0 < ident <= 0xFFFFFFFF and ident != last_id:
                    last_id = ident  # mark before execution, even on failure
                    ok = False
                    try:
                        if client.is_connected:
                            ok = await self.execute(node, body, received)
                    except Exception as exc:
                        print(f"[T07 {node}] command not confirmed: {exc}")
                    packet = self.status(node)
                    packet.update(ack=ident, ok=ok)
                    print(f"[T07 {node}] request {ident}: {'CONFIRMED' if ok else 'NOT CONFIRMED'}")
                if client.is_connected:
                    await asyncio.wait_for(client.write_gatt_char(WEB_UUID, encode_policy(packet), response=True), 2)
            except asyncio.CancelledError:
                raise
            except Exception as exc:
                # An unavailable optional mailbox never disconnects legacy BLE telemetry.
                print(f"[T07 {node}] mailbox unavailable: {exc}")
                await asyncio.sleep(2)
            await asyncio.sleep(0.5)
