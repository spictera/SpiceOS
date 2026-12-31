#!/usr/bin/env python3
"""Boot SpiceNet on a new SpiceFS disk with WebCore or the built-in engine."""
import argparse
import json
import re
from pathlib import Path
import shutil
import subprocess
import time

from install_workbench import install_entries
from webcore_preview import verify_preview


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--qemu', required=True)
    parser.add_argument('--desktop', type=Path, default=Path('build/spicenet'))
    parser.add_argument('--harts', type=int, choices=(2, 4), default=2,
                        help='Guest harts. Match the kernel build in --desktop. CHERI uses one host CPU thread.')
    engine = parser.add_mutually_exclusive_group(required=True)
    engine.add_argument('--renderer', type=Path)
    engine.add_argument('--installed', type=Path, help='Test a full desktop disk with WebCore installed')
    engine.add_argument('--builtin', type=Path, help='Standard Workbench binary for the NetSurf comparison')
    parser.add_argument('--output', type=Path, required=True, help='New directory for the disk and screenshots')
    parser.add_argument('--timeout', type=int, default=900)
    parser.add_argument('--qemu-option', action='append', default=[],
                        help='Extra QEMU argument, for example a TCG plugin. Repeatable.')
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--frontend-input', action='store_true', help='Test the SDL desktop shortcut under xvfb-run')
    mode.add_argument('--parallel-only', action='store_true', help='Check concurrent WebCore loading on a cold navigation')
    mode.add_argument('--idle-check', action='store_true',
                      help='Check idle desktop and WebCore frames with --desktop . and --renderer')
    mode.add_argument('--layout-profile', action='store_true', help='Exercise tree construction and containment on 160 local cards')
    mode.add_argument('--image-formats', action='store_true', help='Verify WebP and GIF pixels on a local page')
    mode.add_argument('--early-frame', action='store_true', help='Verify a visible frame before a blocked script completes')
    mode.add_argument('--rejected-script', action='store_true', help='Verify cancellation of a cross-origin response')
    mode.add_argument('--live-host', help='Navigate to a bare hostname and capture the first WebCore paint')
    mode.add_argument('--interactive', action='store_true', help='Open QEMU for manual browsing')
    args = parser.parse_args()
    if args.idle_check and not args.renderer:
        parser.error('--idle-check needs --renderer and a normal desktop with matching workbench.elf')
    if args.image_formats and args.builtin:
        parser.error('--image-formats requires WebCore')
    if args.early_frame and args.builtin:
        parser.error('--early-frame requires WebCore')
    if args.rejected_script and args.builtin:
        parser.error('--rejected-script requires WebCore')
    if args.live_host is not None:
        if args.builtin or not re.fullmatch(r'[a-z0-9][a-z0-9.-]{0,244}', args.live_host):
            parser.error('--live-host requires WebCore and a lowercase hostname')
    if (args.parallel_only or args.layout_profile) and args.builtin:
        parser.error('--parallel-only and --layout-profile require WebCore')
    if args.frontend_input and args.builtin:
        parser.error('--frontend-input tests the WebKit desktop')
    pointer = 'virtio-tablet-device' if args.interactive or args.frontend_input else 'virtio-mouse-device'
    work = args.output.resolve()
    work.mkdir(parents=True, exist_ok=False)
    disk = work / 'disk.img'
    serial = work / 'serial.log'
    if args.interactive:
        print(f'Preparing a fresh SpiceNet disk in {work}', flush=True)
    if args.installed:
        if args.interactive:
            shutil.copyfile(args.installed, disk)
        else:
            # Automated runs discard guest writes. Avoid copying a 256 MiB
            # desktop image for every run on the same host.
            disk = args.installed.resolve()
    else:
        with disk.open('xb') as stream:
            stream.truncate(160 * 1024 * 1024)
        entries = [
            ('Workbench', (args.builtin or args.desktop / 'workbench.bin').read_bytes()),
            ('DejaVuSans.ttf', Path('assets/fonts/DejaVuSans.ttf').read_bytes()),
        ]
        if args.renderer:
            entries.extend([('System', None), ('System/WebCore', args.renderer.read_bytes())])
        install_entries(str(disk), entries)
    command = [args.qemu, '-M', 'virt', '-m', '1G', '-smp', str(args.harts), '-accel', 'tcg,thread=single',
               '-cpu', 'any', '-monitor', 'stdio', '-serial', 'file:' + str(serial),
               '-bios', 'none', '-kernel', str(args.desktop / 'kernel.elf'), '-global', 'virtio-mmio.force-legacy=false',
               '-drive', f'if=none,id=disk0,format=raw,file={disk}', '-device', 'virtio-blk-device,drive=disk0',
               '-device', 'virtio-keyboard-device', '-device', 'virtio-gpu-device,xres=640,yres=480',
               '-device', pointer, '-netdev', 'user,id=net0', '-device', 'virtio-net-device,netdev=net0',
               '-object', 'rng-random,id=rng0,filename=/dev/urandom', '-device', 'virtio-rng-device,rng=rng0',
               *args.qemu_option]
    if args.installed and not args.interactive:
        command.append('-snapshot')
    serial.touch()
    command.extend(['-display', 'sdl' if args.interactive or args.frontend_input else 'none'])
    if args.interactive:
        if args.renderer:
            print('SpiceNet opens automatically. You can enter a URL while WebCore starts.', flush=True)
        print(f'Guest log at {serial}', flush=True)
        subprocess.run(command, check=True)
        return
    with (work / 'qemu.log').open('w') as log:
        process = subprocess.Popen(command, stdout=log, stderr=log, stdin=subprocess.PIPE)
        frontend = None
        deadline = time.monotonic() + args.timeout
        try:
            if args.frontend_input:
                from qemu_x11_input import QemuX11Input
                # SDL replaces its initial window when the guest GPU comes up.
                # Attach XTest only once the final display is presenting frames.
                while 'Workbench: LVGL first frame presented' not in serial.read_text(errors='replace'):
                    if process.poll() is not None or time.monotonic() >= deadline:
                        raise AssertionError(f'No Workbench frame. See {serial}')
                    time.sleep(.2)
                frontend = QemuX11Input(640, 480, process.pid, absolute_motion=True)
            verify_preview(process, work, serial, deadline, standalone=True,
                           builtin=args.builtin is not None, installed=args.installed is not None or args.idle_check, frontend=frontend,
                           idle_elf=args.desktop / 'workbench.elf' if args.idle_check else None,
                           parallel_only=args.parallel_only, layout_profile=args.layout_profile,
                           image_formats=args.image_formats, early_frame=args.early_frame, live_host=args.live_host, rejected_script=args.rejected_script)
        finally:
            if frontend:
                frontend.close()
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
    (work / 'result.json').write_text(json.dumps({'passed': True, 'renderer': str(args.renderer.resolve()) if args.renderer else ('installed' if args.installed else 'builtin'),
                                                 'idle_check': args.idle_check, 'layout_profile': args.layout_profile, 'live_host': args.live_host, 'rejected_script': args.rejected_script,
                                                 'guest_harts': args.harts, 'serial_log': str(serial)}, indent=2) + '\n')


if __name__ == '__main__':
    main()
