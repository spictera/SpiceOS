#!/usr/bin/env python3
"""Exercise native network, mixer and location controls on a disposable disk."""
import argparse,json,subprocess,time
from pathlib import Path
from install_workbench import install_entries
p=argparse.ArgumentParser(description=__doc__);p.add_argument('--qemu',required=True);p.add_argument('--output',type=Path,default=Path('build')/('desktop-settings-'+str(time.time_ns())))
a=p.parse_args();a.output.mkdir(parents=True,exist_ok=False);work=a.output.resolve();disk=work/'disk.img';disk.write_bytes(bytes(32*1024*1024));install_entries(disk,[('Workbench',Path('workbench.bin').read_bytes())]);serial=work/'serial.log'
cmd=[a.qemu,'-M','virt','-m','1G','-smp','2','-accel','tcg,thread=single','-cpu','any','-display','none','-monitor','none','-serial','file:'+str(serial),'-bios','none','-kernel','kernel-desktop-settings-test.elf','-global','virtio-mmio.force-legacy=false','-drive',f'if=none,id=disk0,format=raw,file={disk}','-device','virtio-blk-device,drive=disk0','-device','virtio-keyboard-device','-device','virtio-gpu-device','-device','virtio-mouse-device','-netdev','user,id=net0','-device','virtio-net-device,netdev=net0','-object','rng-random,id=rng0,filename=/dev/urandom','-device','virtio-rng-device,rng=rng0','-audiodev','wav,id=audio,path='+str(work/'audio.wav'),'-device','AC97,audiodev=audio']
with (work/'qemu.log').open('w') as log:
 proc=subprocess.Popen(cmd,stdout=log,stderr=log)
 try:
  deadline=time.monotonic()+180
  while time.monotonic()<deadline:
   text=serial.read_text(errors='replace') if serial.exists() else ''
   if 'FAILED' in text or 'TRAP ' in text:raise AssertionError(text)
   if 'Desktop settings: all checks passed' in text and 'LVGL first frame presented' in text:break
   if proc.poll() is not None:raise AssertionError(text)
   time.sleep(.1)
  else:raise AssertionError('Timed out:\n'+text)
 finally:
  proc.terminate()
  try:proc.wait(timeout=5)
  except subprocess.TimeoutExpired:proc.kill();proc.wait()
(work/'result.json').write_text(json.dumps({'passed':True,'checks':['network enable/disable','static IP/DNS','DHCP restart','invalid netmask','independent master mixer','mute vs player volume','control handle close','location default-off','manual fix','location disable']},indent=2)+'\n')
print('PASS: native network, independent mixer and location settings');print('Evidence:',work)
