#!/usr/bin/env python3
"""Relink a private CHERI QEMU with a short single-threaded SMP timeslice.

Reads an existing Ninja build; writes only the requested workspace output.
Does not modify the upstream source, objects, or installed SDK executable.
"""
from pathlib import Path
import argparse,difflib,shlex,subprocess,json
p=argparse.ArgumentParser(description=__doc__)
p.add_argument('--build',type=Path,default=Path.home()/'cheri/build/qemu-build')
p.add_argument('--target',default='qemu-system-riscv64xcheri')
p.add_argument('--output',type=Path,default=Path(__file__).resolve().parent.parent/'build/qemu-low-latency')
p.add_argument('--quantum-us',type=int,default=1000)
a=p.parse_args()
if not 100<=a.quantum_us<=100000:p.error('quantum must be 100..100000 microseconds')
b=a.build.resolve();out=a.output.resolve();out.mkdir(parents=True,exist_ok=True)
commands=subprocess.check_output(['ninja','-C',str(b),'-t','commands',a.target],text=True).splitlines()
compile_cmd=shlex.split(next(c for c in commands if c.endswith('tcg-accel-ops-rr.c')))
link_cmd=shlex.split(next(c for c in reversed(commands) if f' -o {a.target} ' in c))
source=(b/compile_cmd[-1]).resolve();header=source.with_suffix('.h')
original=header.read_text();old='#define TCG_KICK_PERIOD (NANOSECONDS_PER_SECOND / 10)'
if old not in original:p.error('unrecognized upstream RR timeslice definition')
modified=original.replace(old,f'#define TCG_KICK_PERIOD ({a.quantum_us}LL * 1000)')
(out/header.name).write_text(modified);(out/source.name).write_text(source.read_text())
(out/'timeslice.patch').write_text(''.join(difflib.unified_diff(original.splitlines(True),modified.splitlines(True),fromfile='a/accel/tcg/'+header.name,tofile='b/accel/tcg/'+header.name)))
old_object=compile_cmd[compile_cmd.index('-o')+1];obj=out/'rr.o'
for flag,name in [('-o',obj),('-MF',out/'rr.d'),('-MQ',obj)]:
    if flag in compile_cmd:compile_cmd[compile_cmd.index(flag)+1]=str(name)
compile_cmd[-1]=str(out/source.name);compile_cmd+=['-I',str(source.parent)]
link_cmd[link_cmd.index('-o')+1]=str(out/a.target)
if old_object not in link_cmd:p.error('RR object is not directly present in target link command')
link_cmd=[str(obj) if item==old_object else item for item in link_cmd]
link_cmd+=['-Wl,--threads=2','-Wl,--lto-partitions=2']
(out/'commands.json').write_text(json.dumps({'compile':compile_cmd,'link':link_cmd},indent=2)+'\n')
print('Compiling private RR object:',obj,flush=True)
subprocess.run(compile_cmd,cwd=b,check=True)
print('Linking private emulator; original SDK is unchanged',flush=True)
subprocess.run(link_cmd,cwd=b,check=True)
print('Built',out/a.target,'with',a.quantum_us,'us SMP timeslice',flush=True)
