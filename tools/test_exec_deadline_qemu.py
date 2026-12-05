#!/usr/bin/env python3
"""Prove timed Exec waits wake otherwise idle harts, without device/service tasks."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile
import time


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--kernel',type=Path,required=True)
    parser.add_argument('--qemu',required=True)
    parser.add_argument('--output',type=Path)
    args=parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='exec-deadline-') as temporary:
        out=args.output.resolve() if args.output else Path(temporary)
        if args.output:out.mkdir(parents=True,exist_ok=False)
        serial=out/'serial.log'
        command=[args.qemu,'-M','virt','-m','1G','-smp','2','-accel','tcg,thread=single',
                 '-cpu','any','-display','none','-monitor','none','-serial','file:'+str(serial),
                 '-bios','none','-kernel',str(args.kernel.resolve())]
        markers=['Exec deadline: idle waiter resumed after deadline',
                 'Exec deadline: both-idle timeout and record cleanup passed',
                 'Exec detach: stack and task allocations reclaimed after retirement',
                 'Exec interruptible wait: secondary wake and record cleanup passed']
        with (out/'qemu.log').open('w') as log:
            process=subprocess.Popen(command,stdout=log,stderr=log)
            try:
                deadline=time.monotonic()+60
                while time.monotonic()<deadline:
                    text=serial.read_text(errors='replace') if serial.exists() else ''
                    if 'FAILED' in text or 'TRAP ' in text:raise AssertionError(text)
                    if all(marker in text for marker in markers):
                        (out/'result.json').write_text(json.dumps({'passed':True,'harts':2,
                            'kernel':str(args.kernel.resolve()),
                            'kernel_sha256':hashlib.sha256(args.kernel.read_bytes()).hexdigest(),
                            'command':command,'serial_log':str(serial),'required_markers':markers},indent=2)+'\n')
                        print('PASS: isolated Exec deadlines wake both otherwise idle harts')
                        if args.output:print('Evidence: '+str(out))
                        return
                    if process.poll() is not None:raise AssertionError((out/'qemu.log').read_text()+'\n'+text)
                    time.sleep(.1)
                raise AssertionError('Deadline test timed out:\n'+text)
            finally:
                process.terminate()
                try:process.wait(timeout=5)
                except subprocess.TimeoutExpired:process.kill();process.wait()


if __name__=='__main__':main()
