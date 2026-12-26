"""Run selected Zopana GUI checks on a separate Windows desktop in the current session."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import uuid

try:
    import win32con
    import win32event
    import win32process
    import win32service
except ImportError:
    sys.exit('The optional background runner requires Windows and pywin32.')

GUI = Path(__file__).resolve().parent


def command():
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_subparsers(dest='mode', required=True)
    tests = modes.add_parser('ctest', help='run the CTest background subset serially')
    tests.add_argument('build', type=Path)
    tests.add_argument('-R', '--regex', help='further restrict the background subset')
    tests.add_argument('--log', type=Path)
    tests.add_argument('--junit', type=Path)
    for name in ('framing', 'compare'):
        bench = modes.add_parser(name, help=f'run {name} benchmark with its PowerShell arguments')
        bench.add_argument('arguments', nargs=argparse.REMAINDER, help='pass script arguments after --')
    args = parser.parse_args()

    if args.mode == 'ctest':
        cmd = ['ctest', '--test-dir', str(args.build), '-j', '1', '-L', '^background$',
               '--no-tests=error', '--output-on-failure']
        if args.regex:
            cmd += ['-R', args.regex]
        if args.log:
            cmd += ['--output-log', str(args.log)]
        if args.junit:
            cmd += ['--output-junit', str(args.junit)]
    else:
        script = 'compare-framing.ps1' if args.mode == 'compare' else 'run-framing.ps1'
        options = args.arguments
        if options[:1] == ['--']:
            options = options[1:]
        cmd = ['pwsh', '-NoProfile', '-NonInteractive', '-File', str(GUI / 'benchmarks' / script), *options]
    exe = shutil.which(cmd[0])
    if not exe:
        parser.error(f'{cmd[0]} not found in PATH')
    cmd[0] = exe
    return cmd


def run(cmd):
    # Keep the native Qt window system and GL driver. Never switch the input desktop.
    access = (win32con.DESKTOP_CREATEWINDOW | win32con.DESKTOP_CREATEMENU
              | win32con.DESKTOP_READOBJECTS | win32con.DESKTOP_WRITEOBJECTS)
    station = win32service.GetUserObjectInformation(win32service.GetProcessWindowStation(), win32con.UOI_NAME)
    name = 'ZopanaTests-' + uuid.uuid4().hex
    desktop = win32service.CreateDesktop(name, 0, access, None)
    try:
        startup = win32process.STARTUPINFO()
        startup.lpDesktop = station + '\\' + name
        print(f'Test desktop {startup.lpDesktop}', flush=True)
        environment = dict(os.environ, ZOPANA_TEST_DESKTOP=name)
        process, thread, _, _ = win32process.CreateProcess(
            cmd[0], subprocess.list2cmdline(cmd), None, None, False, 0, environment, None, startup)
        thread.Close()
        try:
            win32event.WaitForSingleObject(process, win32event.INFINITE)
            return win32process.GetExitCodeProcess(process)
        finally:
            process.Close()
    finally:
        desktop.CloseDesktop()


if __name__ == '__main__':
    sys.exit(run(command()))
