"""Validate per-process DXGI usage. Never add GPU counters to private memory."""
import re

COUNTERS = ('localBytes', 'nonLocalBytes', 'localBudget', 'nonLocalBudget')


def gpu_usage(rows, enabled):
    if not enabled:
        if any('gpuMemory' in row for row in rows):
            raise ValueError('unexpected GPU diagnostics in timed run')
        return None
    pid, devices = None, {}
    for i, row in enumerate(rows):
        data = row.get('gpuMemory', {})
        adapters = data.get('adapters')
        if not i:
            pid = data.get('pid')
        if (type(pid) is not int or pid <= 0 or data.get('pid') != pid
                or not isinstance(adapters, list) or not adapters):
            raise ValueError('missing process or DXGI samples')
        current = set()
        for device in adapters:
            luid = device.get('luid', '')
            name = device.get('name')
            if (not re.fullmatch(r'0x[0-9a-f]{8}_0x[0-9a-f]{8}', luid) or luid in current
                    or not isinstance(name, str) or not name or device.get('node') != 0
                    or any(type(device.get(k)) is not int or device[k] < 0 for k in COUNTERS)):
                raise ValueError('invalid or repeated adapter, node or memory count')
            current.add(luid)
            if not i:
                devices[luid] = dict(name=name, values=[])
            if luid not in devices or name != devices[luid]['name']:
                raise ValueError('DXGI adapter changed')
            devices[luid]['values'].append({k: device[k] for k in COUNTERS})
        if current != set(devices):
            raise ValueError('missing DXGI adapter')
    if not devices:
        raise ValueError('no process memory samples')
    return dict(pid=pid, devices=devices)
