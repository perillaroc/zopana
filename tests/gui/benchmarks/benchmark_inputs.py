"""Validate inputs shared by isolated playback diagnostics."""
import json
import re


class Inputs:
    def __init__(self):
        self.hashes = {}
        self.config = {}

    def check(self, folder, expected, role='', **extra):
        meta = json.loads((folder / 'environment.json').read_text(encoding='utf-8-sig'))
        if meta['desktopMode'] != 'background' or not meta['testDesktop']:
            raise ValueError(f'{folder}: background capture required')
        items = meta['inputs']
        if len(items) != len(expected) or {item['name'] for item in items} != expected:
            raise ValueError(f'{folder}: missing or duplicate inputs')
        for item in items:
            name, sha = item['name'], item['sha256']
            if name == 'zopana.exe' and sha != meta['playerSha256']:
                raise ValueError(f'{folder}: player hash mismatch')
            label = f'{role}/{name}' if role and name.endswith('.exe') else name
            if not re.fullmatch(r'[0-9a-fA-F]{64}', sha) or self.hashes.setdefault(label, sha) != sha:
                raise ValueError(f'{folder}: invalid or changed {label}')
        fields = ('desktopMode', 'processors', 'graphics', 'qtLibraries', 'ffmpeg', 'ffprobe')
        for key, value in {**{k: meta[k] for k in fields}, **extra}.items():
            if not value or self.config.setdefault(key, value) != value:
                raise ValueError(f'{folder}: missing or different {key}')
