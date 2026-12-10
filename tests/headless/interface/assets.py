"""Verify the pinned Lucide assets and their license."""
import hashlib
import json
from pathlib import Path

repo = Path(__file__).resolve().parents[3]

def check(name, passed):
    if not passed:
        raise SystemExit(f"FAIL {name}")
    print(f"PASS {name}")

sources = json.loads((repo / 'resources/icons/lucide/SOURCES.json').read_text(encoding='utf-8-sig'))
for asset in sources['files']:
    content = (repo / asset['local']).read_bytes()
    blob = hashlib.sha1(b'blob ' + str(len(content)).encode() + b'\0' + content).hexdigest()
    check('pinned asset ' + asset['upstream'], hashlib.sha256(content).hexdigest() == asset['sha256'] and blob == asset['gitBlob'])
license_text = (repo / 'packaging/notices/lucide-LICENSE.txt').read_text(encoding='utf-8')
check('complete ISC and Feather MIT retained', 'ISC License' in license_text and 'The MIT License' in license_text and 'Cole Bemis' in license_text)
