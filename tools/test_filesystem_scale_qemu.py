#!/usr/bin/env python3
"""Exercise native catalog growth, large ranged I/O and dynamic DOS handles across reboot."""
import argparse,subprocess,time,json
from pathlib import Path
from install_workbench import install_entries,load_directory
p=argparse.ArgumentParser(description=__doc__);p.add_argument('--qemu',required=True);p.add_argument('--output',type=Path,default=Path('build/filesystem-scale'))
a=p.parse_args();a.output.mkdir(parents=True,exist_ok=False);work=a.output.resolve();disk=work/'disk.img'
disk.write_bytes(bytes(64*1024*1024));install_entries(disk,[('Workbench',Path('workbench.bin').read_bytes())])
for boot in range(2):
    serial=work/f'serial-{boot}.log';log=(work/f'qemu-{boot}.log').open('w')
    cmd=[a.qemu,'-M','virt','-m','1G','-smp','2','-accel','tcg,thread=single','-cpu','any','-display','none','-monitor','none','-serial','file:'+str(serial),'-bios','none','-kernel','kernel-fs-scale-test.elf','-global','virtio-mmio.force-legacy=false','-drive',f'if=none,id=disk0,format=raw,file={disk}','-device','virtio-blk-device,drive=disk0','-device','virtio-keyboard-device','-device','virtio-gpu-device','-device','virtio-mouse-device','-netdev','user,id=net0','-device','virtio-net-device,netdev=net0','-object','rng-random,id=rng0,filename=/dev/urandom','-device','virtio-rng-device,rng=rng0']
    proc=subprocess.Popen(cmd,stdout=log,stderr=log)
    try:
        deadline=time.monotonic()+180
        while time.monotonic()<deadline:
            text=serial.read_text(errors='replace') if serial.exists() else ''
            if 'FAILED' in text or 'TRAP ' in text:raise AssertionError(text)
            if 'Filesystem scale: all checks passed' in text and 'LVGL first frame presented' in text:break
            if proc.poll() is not None:raise AssertionError(text)
            time.sleep(.1)
        else:raise AssertionError('Filesystem scale timeout:\n'+text)
    finally:
        proc.terminate()
        try:proc.wait(timeout=5)
        except subprocess.TimeoutExpired:proc.kill();proc.wait()
        log.close()
    image,active,_,_,entries=load_directory(disk)
    assert len(entries)>220
    for n in range(220):
        entry=next(e for e in entries if e['name']==f'Scale/file{n:03}')
        assert image[entry['start']*512:entry['start']*512+4]==(n*7919+13).to_bytes(4,'little')
    print('PASS: native filesystem scale checks, boot',boot,flush=True)
(work/'result.json').write_text(json.dumps({'passed':True,'boots':2,'file_count':220,'open_files':48,'open_directories':12,'sparse_offset':9*1024*1024+123},indent=2)+'\n')
