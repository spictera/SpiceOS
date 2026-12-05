"""Read kernel latency telemetry without adding printing to IRQ/lock paths."""
import struct,subprocess,json

def capture(work,kernel,hmp,wait_for):
    listing=subprocess.check_output(['nm','-an',str(kernel)],text=True)
    symbols={line.split()[-1]:int(line.split()[0],16) for line in listing.splitlines() if len(line.split())>=3}
    names=sorted((value,key) for key,value in symbols.items())
    def name(address):return next((key for value,key in reversed(names) if value==address),hex(address))
    def read(symbol,size):
        target=work/(symbol+'.bin');target.unlink(missing_ok=True)
        hmp(f'pmemsave {symbols[symbol]:#x} {size:#x} "{target}"')
        wait_for(lambda:target.exists() and target.stat().st_size==size,symbol,interval=.001)
        return target.read_bytes()
    harts=read('ExecLatencyHarts',2*64)
    keys=struct.unpack('<128Q',read('ExecLatencyLockKeys',128*8))
    locks=read('ExecLatencyLocks',2*128*64)
    report={'timebase_hz':10000000,'harts':[],'locks':[]}
    for hart in range(2):
        start,maximum,count,trap_max,trap_start,preempt_start,preempt_max=struct.unpack_from('<7Q',harts,hart*64)
        report['harts'].append({'hart':hart,'irq_off_max_us':maximum/10,'trap_max_us':trap_max/10,'irq_intervals':count,'preempt_off_max_us':preempt_max/10})
        for slot,key in enumerate(keys):
            if not key:continue
            acquired,wait,hold,calls,owner=struct.unpack_from('<5Q',locks,(hart*128+slot)*64)
            if calls:report['locks'].append({'hart':hart,'lock':name(key),'wait_max_us':wait/10,'hold_max_us':hold/10,'calls':calls})
    if 'VirtioInputIRQStats' in symbols:
        data=read('VirtioInputIRQStats',2*64)
        report['input_irqs']=[dict(zip(['claims','completions','unknown','last_source','critical_claims'],struct.unpack_from('<5Q',data,h*64)),hart=h) for h in range(2)]
        print('Input IRQ routing:',report['input_irqs'],flush=True)
    report['locks'].sort(key=lambda x:max(x['wait_max_us'],x['hold_max_us']),reverse=True)
    (work/'latency.json').write_text(json.dumps(report,indent=2)+'\n')
    print('Kernel latency:',report['harts'],flush=True)
    print('Worst locks:',report['locks'][:6],flush=True)
    return report
