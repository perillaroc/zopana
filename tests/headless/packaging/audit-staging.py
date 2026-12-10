"""Compare the portable ZIP byte-for-byte with staging and the linked application."""
import hashlib
import json
from pathlib import Path
import sys
import zipfile

build, zip_path, report_dir = (Path(argument).resolve() for argument in sys.argv[1:])
stage = zip_path.parent / 'zopana-windows-x64'
repo = Path(__file__).resolve().parents[3]
report_dir.mkdir(parents=True, exist_ok=True)
sha = lambda path: hashlib.sha256(path.read_bytes()).hexdigest()
with zipfile.ZipFile(zip_path) as archive:
    entries = [name for name in archive.namelist() if not name.endswith('/')]
    staging_files = {path.relative_to(stage.parent).as_posix() for path in stage.rglob('*') if path.is_file()}
    matches = (len(entries) == len(staging_files) and set(entries) == staging_files
               and all(archive.read(name) == (stage.parent / name).read_bytes() for name in entries))
    lowercase_exe = [name for name in entries if name.lower().endswith('.exe')] == ['zopana-windows-x64/zopana.exe']
audit = dict(entries=len(entries), zipSHA256=sha(zip_path), exeSHA256=sha(build / 'zopana.exe'),
             zipChecksumMatches=sha(zip_path) == zip_path.with_suffix('.zip.sha256').read_text(encoding='ascii').split()[0],
             lowercaseExe=lowercase_exe, extractedRuntime=False, runtimeDirectory=str(stage),
             allZipEntriesMatchStaging=matches, exeMatches=sha(stage / 'zopana.exe') == sha(build / 'zopana.exe'),
             qtSvgIncluded=(stage / 'Qt6Svg.dll').is_file(),
             lucideLicenseMatches=sha(stage / 'notices/lucide-LICENSE.txt') == sha(repo / 'packaging/notices/lucide-LICENSE.txt'))
audit['passed'] = all(audit[key] for key in ('zipChecksumMatches', 'lowercaseExe', 'allZipEntriesMatchStaging',
                                           'exeMatches', 'qtSvgIncluded', 'lucideLicenseMatches'))
(report_dir / 'package-audit.json').write_text(json.dumps(audit, indent=2), encoding='utf-8')
if not audit['passed']:
    raise SystemExit('Package audit failed')
