#!/usr/bin/env python3
"""Run Exec allocation/capability/SMP tests in CHERI QEMU on a disposable disk."""
import argparse
from contextlib import ExitStack
import hashlib
import json
import math
from pathlib import Path
import shutil
import subprocess
import tempfile
import time
ROOT = Path(__file__).resolve().parent.parent

def missing_load_markers(text, markers):
    """Check each application invocation independently, even if a marker repeats."""
    _, first, runs = text.partition('Program: loaded /NewlibTest')
    test, second, returned = runs.partition('Program: loaded /NewlibReturn')
    if not first or not second:
        return ['missing or out-of-order NewlibTest and NewlibReturn loads']
    return [f'{name} missing {marker}' for name, output in
            [('NewlibTest', test), ('NewlibReturn', returned)]
            for marker in markers if marker not in output]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--qemu', default='/home/daleto/cheri/output/sdk/bin/qemu-system-riscv64cheri')
    parser.add_argument('--accel',default='tcg,thread=single')
    parser.add_argument('--timeout', type=float, default=90, help='Overall host timeout in seconds (default: 90)')
    parser.add_argument('--kernel', type=Path, default=ROOT / 'kernel-memory-test.elf')
    parser.add_argument('--disk', type=Path, default=ROOT / 'qemu-spicefs-v2.img')
    parser.add_argument('--output', type=Path, help='New directory in which to keep evidence')
    parser.add_argument('--require-marker', action='append', default=[],
                        help='Additional serial success marker required')
    parser.add_argument('--program', type=Path, help='Install the loaded newlib acceptance image as NewlibTest')
    parser.add_argument('--loaded-program-only', action='store_true',
                        help='Check startup and loaded application completion without kernel stress workers')
    parser.add_argument('--check-both-loads', action='store_true',
                        help='Require each serial marker in both loaded program invocations')
    parser.add_argument('--fresh-disk', action='store_true',
                        help='Use a fresh disposable filesystem instead of copying --disk')
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument('--webcore-http', action='store_true',
                       help='Verify WebCore CSS and PNG delivery and painting over loopback HTTP')
    modes.add_argument('--webcore-preview', action='store_true',
                        help='Open about:webkit and verify the displayed Cairo frame')
    args = parser.parse_args()
    if args.check_both_loads and not args.loaded_program_only:
        parser.error('--check-both-loads requires --loaded-program-only')
    if args.webcore_preview and not args.loaded_program_only:
        parser.error('--webcore-preview requires --loaded-program-only')
    if not math.isfinite(args.timeout) or args.timeout <= 0:
        parser.error('--timeout must be finite and positive')
    if args.loaded_program_only and not args.program:
        parser.error('--loaded-program-only requires --program')
    if args.webcore_http:
        if not args.loaded_program_only:
            parser.error('--webcore-http requires --loaded-program-only')
        args.require_marker.extend(['WebCore gzip CSS callbacks passed', 'WebCore binary PNG callbacks passed',
                                    'WebCore HTTP document loaded', 'WebCore external stylesheet and PNG paint passed',
                                    'WebCore external JavaScript passed', 'WebCore checkbox repaint passed',
                                    'WebCore mutable click closure passed'])
    with ExitStack() as stack, tempfile.TemporaryDirectory(prefix='exec-memory-') as temp:
        work = Path(temp)
        if args.output:
            args.output.mkdir(parents=True, exist_ok=False)
            work = args.output.resolve()
        disk = work / 'disk.img'
        serial = work / 'serial.log'
        if args.fresh_disk:
            payload_size = (ROOT / 'workbench.bin').stat().st_size
            if args.program:
                payload_size += 2 * args.program.stat().st_size
            if args.webcore_preview or args.webcore_http:
                payload_size += (ROOT / 'assets/fonts/DejaVuSans.ttf').stat().st_size + 320 * 180 * 4
            mib = 1024 * 1024
            with disk.open('wb') as stream:
                stream.truncate(max(16, 2 + payload_size // mib) * mib)
        else:
            shutil.copyfile(args.disk, disk)
        subprocess.run(['python3', str(ROOT / 'tools/install_workbench.py'), str(disk),
                        str(ROOT / 'workbench.bin')], check=True)
        if args.program:
            from install_workbench import install_entries
            program = args.program.read_bytes()
            entries = [('NewlibTest', program), ('NewlibReturn', program)]
            if args.webcore_preview or args.webcore_http:
                entries.append(('DejaVuSans.ttf', (ROOT / 'assets/fonts/DejaVuSans.ttf').read_bytes()))
            if args.webcore_http:
                from webcore_http_fixture import serve
                entries.append(('WebCoreHTTP.txt', stack.enter_context(serve())))
            install_entries(str(disk), entries)
        command = [args.qemu, '-M', 'virt', '-m', '1G', '-smp', '2', '-accel', args.accel, '-cpu', 'any', '-display', 'none',
                   '-monitor', 'none', '-serial', 'file:' + str(serial), '-bios', 'none',
                   '-kernel', str(args.kernel.resolve()), '-global', 'virtio-mmio.force-legacy=false',
                   '-drive', f'if=none,id=disk0,format=raw,file={disk}', '-device', 'virtio-blk-device,drive=disk0',
                   '-device', 'virtio-keyboard-device', '-device', 'virtio-gpu-device', '-device', 'virtio-mouse-device',
                   '-netdev', 'user,id=net0', '-device', 'virtio-net-device,netdev=net0',
                   '-object', 'rng-random,id=rng0,filename=/dev/urandom', '-device', 'virtio-rng-device,rng=rng0']
        if args.webcore_preview:
            command[command.index('-monitor') + 1] = 'stdio'
            command[command.index('virtio-gpu-device')] = 'virtio-gpu-device,xres=640,yres=480'
        with (work / 'qemu.log').open('w') as log:
            process = subprocess.Popen(command, stdout=log, stderr=log,
                                       stdin=subprocess.PIPE if args.webcore_preview else None)
            try:
                deadline = time.monotonic() + args.timeout
                verified = False
                while time.monotonic() < deadline:
                    text = serial.read_text(errors='replace') if serial.exists() else ''
                    if any(marker in text for marker in (
                        'FAILED', 'memory check failed:', 'newlib check failed:', 'TRAP ',
                        'newlib: Exec rejected allocator ownership',
                    )):
                        raise AssertionError(text)
                    if args.webcore_preview and not verified and 'WebCore live session ready' in text:
                        from webcore_preview import verify_preview
                        verify_preview(process, work, serial, deadline)
                        verified = True
                        continue
                    if args.loaded_program_only:
                        completed = 'newlib loaded startup, constructors, exit callbacks and stream cleanup passed' in text
                    else:
                        completed = (
                            text.count('SMP memory worker passed') == 2 and
                            text.count('all floating-point registers and rounding state survived preemption') == 2 and
                            'dos.library file, directory, and command tests passed' in text
                        )
                    if completed and args.check_both_loads:
                        missing = missing_load_markers(text, args.require_marker)
                        if missing:
                            raise AssertionError('\n'.join(missing))
                    if (completed and (not args.webcore_preview or verified) and 'memory API and CHERI bounds tests passed' in text and
                        'LVGL first frame presented' in text and
                        all(marker in text for marker in args.require_marker)):
                        (work / 'result.json').write_text(json.dumps({
                            'passed': True, 'kernel': str(args.kernel.resolve()),
                            'kernel_sha256': hashlib.sha256(args.kernel.read_bytes()).hexdigest(),
                            'accel': args.accel, 'harts': 2, 'host_timeout': args.timeout,
                            'loaded_program_only': args.loaded_program_only, 'webcore_live': verified,
                            'required_markers': args.require_marker,
                            'checked_both_loads': args.check_both_loads,
                            'program': str(args.program.resolve()) if args.program else None,
                            'program_sha256': hashlib.sha256(args.program.read_bytes()).hexdigest() if args.program else None,
                            'serial_log': str(serial),
                        }, indent=2) + '\n')
                        if args.loaded_program_only:
                            print('PASS: CHERI bounds, desktop startup, and loaded program completion')
                        else:
                            print('PASS: CHERI bounds/permissions, memory APIs, both hart workers, LVGL and DOS boot')
                        if args.output:
                            print('Evidence: ' + str(work))
                        return
                    if process.poll() is not None:
                        raise AssertionError((work / 'qemu.log').read_text() + '\n' + text)
                    time.sleep(.1)
                raise AssertionError('QEMU memory test timed out:\n' + text)
            finally:
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()
if __name__ == '__main__':
    main()
