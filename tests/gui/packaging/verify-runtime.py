"""Exercise the packaged runtime from a fresh extraction with a system-only PATH."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import zipfile

build, archive_path, fixture, report_dir = (Path(argument).resolve() for argument in sys.argv[1:])
report_dir.mkdir(parents=True)
with zipfile.ZipFile(archive_path) as archive:
    archive.extractall(report_dir)
stage = report_dir / 'zopana-windows-x64'
test = stage / '_portable-smoke.exe'
if test.exists():
    raise SystemExit('Temporary validation executable already exists; investigate before rerunning.')
shutil.copy2(build / 'zopana_portable_smoke.exe', test)
environment = {key: value for key, value in os.environ.items()
               if not key.upper().startswith('QT_') and key.upper() != 'CMAKE_PREFIX_PATH'}
environment['PATH'] = os.environ['SystemRoot'] + '\\System32;' + os.environ['SystemRoot']
try:
    with (report_dir / 'portable-smoke.log').open('w', encoding='utf-8') as log:
        result = subprocess.run([str(test), str(fixture), str(report_dir / 'portable-smoke.json')],
                                env=environment, stdout=log, stderr=subprocess.STDOUT, timeout=20,
                                creationflags=subprocess.CREATE_NO_WINDOW)
    report = json.loads((report_dir / 'portable-smoke.json').read_text(encoding='utf-8'))
    report.update(exitCode=result.returncode, restrictedPath=True, qtEnvironmentRemoved=True)
    report['modulePathsVerified'] = all(Path(path).parent == stage and Path(path).name == name
                                        for name, path in report['modules'].items())
    report['passed'] = report['passed'] and result.returncode == 0 and report['modulePathsVerified']
    (report_dir / 'portable-smoke.json').write_text(json.dumps(report, indent=2), encoding='utf-8')
    print(json.dumps(dict(runtimePassed=report['passed'], exitCode=result.returncode)))
    if not report['passed']:
        raise SystemExit('Deployed runtime smoke test failed')
finally:
    test.unlink(missing_ok=True)
