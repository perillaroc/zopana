"""Run selected Zopana GUI checks on a separate Windows desktop in the current session."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import uuid

from background_batch import run_batch

try:
    import win32con
    import win32event
    import win32job
    import win32process
    import win32service
except ImportError:
    sys.exit('The optional background runner requires Windows and pywin32.')

GUI = Path(__file__).resolve().parent


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_subparsers(dest='mode', required=True)
    tests = modes.add_parser('ctest', help='run the CTest background subset serially')
    tests.add_argument('build', type=Path)
    tests.add_argument('-R', '--regex', help='further restrict the background subset')
    tests.add_argument('--leave-pending', metavar='NAME', action='append', default=[],
                       help='keep a registered case untested for this batch, including resumes (repeatable)')
    tests.add_argument('--stop-on-failure', action='store_true',
                       help='stop this batch after the first failed case, including on resumes and retries')
    tests.add_argument('--log', type=Path)
    tests.add_argument('--junit', type=Path)
    batch = tests.add_mutually_exclusive_group()
    batch.add_argument('--batch', type=Path, help='new directory for checkpoints and individual logs')
    batch.add_argument('--resume', type=Path, help='run interrupted and pending cases in this batch')
    batch.add_argument('--retry-failed', type=Path, help='retest only the failed cases in this batch')
    scripts = {'framing': 'benchmarks/run-framing.ps1', 'compare': 'benchmarks/compare-framing.ps1',
               'navigation': 'benchmarks/run-navigation.ps1', 'stalls': 'benchmarks/run-stalls.ps1',
               'inspection': 'benchmarks/run-inspection.ps1', 'trace': 'benchmarks/run-trace.ps1',
               'presentation': 'presentation/run-presentation.ps1',
               'stress': 'playback/run-integration.ps1', 'steps': 'playback/run-frame-step.ps1'}
    for name in scripts:
        bench = modes.add_parser(name, help=f'run {name} benchmark with its PowerShell arguments')
        bench.add_argument('arguments', nargs=argparse.REMAINDER, help='pass script arguments after --')
    args = parser.parse_args()

    if args.mode == 'ctest':
        if (args.regex or args.leave_pending) and (args.resume or args.retry_failed):
            parser.error('A resumed batch already has its own test selection')
        return run_batch(args, run)
    script = scripts[args.mode]
    options = args.arguments
    if options[:1] == ['--']:
        options = options[1:]
    return run(['pwsh', '-NoProfile', '-NonInteractive', '-File', str(GUI / script), *options])


def run(cmd):
    exe = shutil.which(cmd[0])
    if not exe:
        raise ValueError(f'{cmd[0]} not found in PATH')
    cmd[0] = exe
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
        # Close the entire test tree on cancellation. Otherwise a stranded child
        # can keep the desktop mutex while the next invocation tries to resume.
        job = win32job.CreateJobObject(None, name + '-job')
        try:
            info = win32job.QueryInformationJobObject(job, win32job.JobObjectExtendedLimitInformation)
            info['BasicLimitInformation']['LimitFlags'] |= win32job.JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
            win32job.SetInformationJobObject(job, win32job.JobObjectExtendedLimitInformation, info)
            process, thread, _, _ = win32process.CreateProcess(
                exe, subprocess.list2cmdline(cmd), None, None, False, win32con.CREATE_SUSPENDED,
                environment, None, startup)
            try:
                try:
                    win32job.AssignProcessToJobObject(job, process)
                except Exception:
                    win32process.TerminateProcess(process, 1)
                    raise
                win32process.ResumeThread(thread)
                while win32event.WaitForSingleObject(process, 250) == win32event.WAIT_TIMEOUT:
                    pass  # allow KeyboardInterrupt between waits
                return win32process.GetExitCodeProcess(process)
            finally:
                thread.Close()
                process.Close()
        finally:
            job.Close()
    finally:
        desktop.CloseDesktop()


if __name__ == '__main__':
    try:
        sys.exit(main())
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))
    except KeyboardInterrupt:
        sys.exit(130)
