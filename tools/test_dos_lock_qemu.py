#!/usr/bin/env python3
"""Prove DOS contention blocks a high-priority caller instead of starving its owner."""
import argparse,hashlib,json,subprocess,tempfile,time
from pathlib import Path
p=argparse.ArgumentParser(description=__doc__)
p.add_argument('--kernel',type=Path,required=True)
p.add_argument('--qemu',required=True)
p.add_argument('--output',type=Path)
p.add_argument('--timeout',type=float,default=30)
a=p.parse_args()
with tempfile.TemporaryDirectory(prefix='dos-lock-test-') as temporary:
    work=a.output.resolve() if a.output else Path(temporary)
    if a.output:work.mkdir(parents=True,exist_ok=False)
    serial=work/'serial.log'
    command=[a.qemu,'-M','virt','-m','1G','-smp','2','-accel','tcg,thread=single','-cpu','any',
             '-display','none','-monitor','none','-serial','file:'+str(serial),'-bios','none','-kernel',str(a.kernel.resolve())]
    with (work/'qemu.log').open('w') as log:
        process=subprocess.Popen(command,stdout=log,stderr=log)
        try:
            deadline=time.monotonic()+a.timeout
            while time.monotonic()<deadline:
                text=serial.read_text(errors='replace') if serial.exists() else ''
                if 'FAILED' in text or 'TRAP ' in text:raise AssertionError(text)
                if 'DOS lock: 32 same-hart mixed-priority handoffs passed' in text:
                    (work/'result.json').write_text(json.dumps({'passed':True,'command':command,
                        'kernel_sha256':hashlib.sha256(a.kernel.read_bytes()).hexdigest()},indent=2)+'\n')
                    print('PASS: high-priority DOS waiter sleeps; lower-priority owner resumes and releases, 32 handoffs')
                    print('Evidence:',work);break
                if process.poll() is not None:raise AssertionError((work/'qemu.log').read_text()+'\n'+text)
                time.sleep(.05)
            else:raise AssertionError('DOS lock handoff timed out:\n'+text)
        finally:
            process.terminate()
            try:process.wait(timeout=5)
            except subprocess.TimeoutExpired:process.kill();process.wait()
