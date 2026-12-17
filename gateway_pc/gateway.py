import json
import math
import time
from datetime import datetime

node_states = {'fan': None, 'pump': None}
last_seen = dict.fromkeys(node_states, None)
node_stale = dict.fromkeys(node_states, False)
STALE_TIMEOUT = 3
message_count = dict.fromkeys(node_states, 0)
notify_since = dict.fromkeys(node_states, None)


def mark_notify_started(node_id):
    notify_since[node_id] = time.monotonic()
    last_seen[node_id] = None
    node_states[node_id] = None


def mark_disconnected(node_id):
    notify_since[node_id] = None
    last_seen[node_id] = None
    node_stale[node_id] = True


def telemetry_status(node_id):
    if node_stale[node_id]:
        return 'STALE'
    if last_seen[node_id] is None:
        return 'NO DATA'
    return 'FRESH' if time.monotonic() - last_seen[node_id] < STALE_TIMEOUT else 'STALE'


def process_message(raw_message):
    try:
        data = json.loads(raw_message)
        if not isinstance(data, dict):
            raise ValueError('JSON message must be an object')
        for field in ('id', 'temp', 'ax', 'ay', 'az', 'relay', 'ai'):
            if field not in data:
                raise ValueError(f'Missing field: {field}')
        node_id = data['id']
        if not isinstance(node_id, str) or node_id not in node_states:
            raise ValueError(f'Unknown device: {node_id}')
        for field in ('temp', 'ax', 'ay', 'az'):
            if type(data[field]) not in (int, float) or not math.isfinite(data[field]):
                raise ValueError(f'Invalid value: {field}')
        if type(data['relay']) is not int or data['relay'] not in (0, 1):
            raise ValueError('relay must be 0 or 1')
        if type(data['ai']) is not int:
            raise ValueError('Invalid ai')
        if 'pwm' in data and (type(data['pwm']) is not int or not 0 <= data['pwm'] <= 255):
            raise ValueError('Invalid pwm')
        for field in ('protection_locked', 'temp_valid'):
            if field in data and type(data[field]) is not bool:
                raise ValueError(f'Invalid Boolean: {field}')
        if node_id == 'fan':
            if data.get('temp_valid') is True and not -55 <= data['temp'] <= 125:
                raise ValueError('Temperature outside sensor range')
            if data.get('pwm', 0) > 0 and (data.get('protection_locked') or data.get('temp_valid') is False or data['temp'] >= 45):
                print('[FAN WARNING] Unsafe reported state; inspect device immediately')
        if node_id == 'pump':
            if not all(k in data for k in ('protection_locked', 'temp_valid')):
                raise ValueError('PUMP protection telemetry missing; update firmware')
            if data['temp_valid'] and not -55 <= data['temp'] <= 125:
                raise ValueError('Temperature outside sensor range')
            if data['relay'] == 1 and (data['protection_locked'] or not data['temp_valid'] or data['temp'] >= 45):
                print('[PUMP WARNING] Unsafe reported state; inspect device immediately')
        data['received_at'] = datetime.now().isoformat(timespec='seconds')
        node_states[node_id] = data
        last_seen[node_id] = time.monotonic()
        message_count[node_id] += 1
        if node_stale[node_id]:
            print(f'[RECOVERED] {node_id.upper()} is back online')
            node_stale[node_id] = False
        print(f"[OK] {node_id.upper()} | Temp: {data['temp']} C | Relay: {data['relay']} | AI: {data['ai']} | Locked: {data.get('protection_locked')} | Temp valid: {data.get('temp_valid')}")
        return True
    except (ValueError, TypeError, OverflowError, RecursionError) as exc:
        # Malformed samples must not leave a previously fresh pump state usable.
        # The BLE callback verifies the source node ID before calling this function.
        if isinstance(locals().get('data'), dict) and data.get('id') == 'pump':
            node_stale['pump'] = True
        print(f'[ERROR] Invalid data: {exc}')
        return False


def check_stale_nodes():
    now = time.monotonic()
    for node_id in node_states:
        reference = last_seen[node_id] if last_seen[node_id] is not None else notify_since[node_id]
        if reference is not None and now - reference >= STALE_TIMEOUT and not node_stale[node_id]:
            node_stale[node_id] = True
            print(f'[STALE] {node_id.upper()} has stopped sending data!')
