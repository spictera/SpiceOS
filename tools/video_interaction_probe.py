"""Exercise live movement, release and resize while MPEG audio/video run."""
import struct,subprocess,time

def exercise(work,width,hmp,capture,cursor,wait_for,settle):
    symbols=subprocess.check_output(['nm','-an',str(work/'workbench.elf')],text=True)
    def symbol(name):return int(next(line.split()[0] for line in symbols.splitlines() if line.endswith(' b '+name)),16)
    mouse=symbol('mouse');presented=symbol('presented_pointer')
    def probe(address,size,name):
        p=work/(name+'.bin');p.unlink(missing_ok=True)
        hmp(f'pmemsave {address:#x} {size:#x} "{p}"')
        wait_for(lambda:p.exists() and p.stat().st_size==size,name,interval=.001)
        return p.read_bytes()
    def delivered(x,y,state):
        def check():
            data=probe(mouse,28,'mouse')
            return struct.unpack_from('<ii',data)==(x,y) and struct.unpack_from('<I',data,20)[0]==state
        wait_for(check,'video pointer delivery',timeout=10)
    def shown(x,y,state):return struct.unpack_from('<iiI',probe(presented,16,'presented'))==(x,y,state)
    def move(x,y,state):
        hmp(f'mouse_move {x-cursor[0]} {y-cursor[1]}');cursor[:]=[x,y];delivered(x,y,state)
    move(220,80,0);hmp('mouse_button 1');delivered(220,80,1)
    latencies=[]
    before=capture('video-drag-before')
    start=max(0,((work/'audio.wav').stat().st_size-44)//4)
    for i in range(160):
        dx,dy=((2,0),(0,2),(-2,0),(0,-2))[(i//8)%4]
        hmp(f'mouse_move {dx} {dy}');cursor[0]+=dx;cursor[1]+=dy;time.sleep(.005)
        if i%8==7:
            delivered(*cursor,1);began=time.monotonic()
            wait_for(lambda:shown(*cursor,1),'video drag presentation',timeout=3,interval=.005)
            latencies.append(time.monotonic()-began)
            if i==15:
                held=capture('video-drag-held')
                def edge(frame,dx,dy):
                    return b''.join(frame[((y+dy)*width+98+dx)*3:((y+dy)*width+200+dx)*3] for y in range(60,76))
                original=edge(before,0,0);moved=edge(held,16,16);unmoved=edge(held,0,0)
                error=lambda p:sum(abs(a-b) for a,b in zip(original,p))/len(p)
                assert error(moved)<12 and error(moved)<error(unmoved)*.65,'Video window did not follow held pointer'
    hmp('mouse_button 0');delivered(*cursor,0);settle()
    released=capture('video-drag-released')
    move(80,250,0);settle();free=capture('video-drag-free')
    # Title and border remain at their released position; video below may change.
    def header(frame):return b''.join(frame[(y*width+98)*3:(y*width+200)*3] for y in range(60,98))
    assert header(released)==header(free),'Video window followed mouse after release'
    # Resize from 720x480 to 752x504 and restore, checking the visible corner.
    def pixel(data,x,y):return data[(y*width+x)*3:(y*width+x+1)*3]
    before=capture('video-resize-before')
    move(810,536,0);hmp('mouse_button 1');delivered(*cursor,1)
    move(842,560,1);hmp('mouse_button 0');delivered(*cursor,0);settle()
    enlarged=capture('video-resize-larger')
    assert sum(a!=b for a,b in zip(before,enlarged))>10000,'Video window did not resize'
    assert pixel(before,832,515)!=pixel(enlarged,832,515),'Resized edge was not presented'
    move(842,560,0);hmp('mouse_button 1');delivered(*cursor,1)
    move(810,536,1);hmp('mouse_button 0');delivered(*cursor,0);settle()
    capture('video-resize-restored')
    end=max(0,((work/'audio.wav').stat().st_size-44)//4)
    assert max(latencies)<.75,('Unresponsive video window',latencies)
    print('Video drag presentation: median',round(sorted(latencies)[len(latencies)//2]*1000),'ms; worst',round(max(latencies)*1000),'ms',flush=True)
    return start,end
