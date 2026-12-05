"""Exercise first-frame ordering, asynchronous icon drawers and geometry input."""
import json,struct,subprocess,time

def exercise(work,width,height,hmp,capture,cursor,wait_for,serial):
    symbols=subprocess.check_output(['nm','-an',str(work/'workbench.elf')],text=True)
    def address(name):return int(next(s.split()[0] for s in symbols.splitlines() if s.split()[-1:]==[name]),16)
    def read(name,fmt):
        file=work/(name+'.bin');file.unlink(missing_ok=True);size=struct.calcsize(fmt)
        hmp(f'pmemsave {address(name):#x} {size} "{file}"')
        wait_for(lambda:file.exists() and file.stat().st_size==size,name,timeout=10,interval=.01)
        return struct.unpack(fmt,file.read_bytes())
    def stats():return read('wb_drawer_diagnostics','<9I')
    def geometry():return read('wb_window_geometry','<5i')
    def move(x,y):hmp(f'mouse_move {x-cursor[0]} {y-cursor[1]}');cursor[:]=[x,y]
    def edge(state):hmp(f'mouse_button {state}');time.sleep(.07)
    def click(x,y):move(x,y);time.sleep(.08);edge(1);edge(0)
    def double(x,y):click(x,y);time.sleep(.08);edge(1);edge(0)
    wait_for(lambda:'Workbench: directory /\n' in serial.read_text(),'initial asynchronous root',timeout=120)
    capture('root-ready');click(178,224);time.sleep(.5) # Hide Notes to expose the drawer.
    before=stats()[0];click(250,145);time.sleep(.2)
    assert stats()[0]==before,'Single click activated a drawer'
    time.sleep(.6);double(250,145)
    wait_for(lambda:'Workbench: drawer shell /Busy' in serial.read_text(),'Busy shell appeared')
    wait_for(lambda:stats()[5]>8,'streamed directory entries',timeout=60)
    timing=read('wb_drawer_timing','<4Q');assert timing[0]<=timing[1]<timing[2],timing
    assert stats()[6]==0,'Filesystem results arrived before the empty drawer was presented'
    start=read('wb_input_diagnostics','<5I')[0]
    wait_for(lambda:read('wb_input_diagnostics','<5I')[0]>start,
             'UI loop progress during enumeration',timeout=5,interval=.1)
    capture('drawer-loading-grid')
    old=geometry();move(old[0]+200,old[1]+14);edge(1);move(old[0]+230,old[1]+34);time.sleep(.15);edge(0)
    wait_for(lambda:geometry()[:2]==(old[0]+30,old[1]+20),'drag while enumeration runs')
    moved=geometry();move(moved[0]+moved[2]-10,moved[1]+moved[3]-8);edge(1)
    move(cursor[0]+40,cursor[1]+20);time.sleep(.15);edge(0)
    wait_for(lambda:geometry()[2:4]==(moved[2]+40,moved[3]+20),'resize while enumeration runs')
    resized=geometry();assert resized[4]&3==0,'Drag/resize retained its grab after release'
    move(width-20,height-20);time.sleep(.15);assert geometry()[:4]==resized[:4],'Released geometry follows the pointer'
    capture('drawer-resized-grid')
    # Cancel a potentially unfinished large listing and ensure stale entries do not return.
    click(resized[0]+28,resized[1]+46)
    wait_for(lambda:serial.read_text().count('Workbench: directory /\n')>=2,'cancelled listing/root navigation',timeout=100)
    time.sleep(.4);assert stats()[5]==4,stats() # Workbench, Busy, Small and DOS smoke-test docs.
    assert stats()[3]<=((resized[2]//100)+1)*((resized[3]//82)+2),'One widget was allocated for every file'
    # The third root icon is the small drawer; load its classic .info sidecar.
    double(resized[0]+254,resized[1]+89)
    wait_for(lambda:'Workbench: directory /Small' in serial.read_text(),'small drawer',timeout=60)
    wait_for(lambda:stats()[7]>0 and stats()[8]==2,'classic .info sidecar',timeout=60)
    assert stats()[5]==1,'Icon sidecar is exposed as a data-file icon'
    capture('drawer-info-icon')
    time.sleep(.6);double(resized[0]+54,resized[1]+89)
    wait_for(lambda:'Workbench: preview loaded' in serial.read_text(),'asynchronous file preview',timeout=60)
    preview=read('wb_preview_timing','<3Q');assert preview[0]<=preview[1]<preview[2],preview
    capture('drawer-file-preview')
    text=serial.read_text();assert 'TRAP ' not in text and 'LVGL assertion' not in text,text
    (work/'async-drawer-result.json').write_text(json.dumps({'passed':True,'directory_timing_ticks':timing,'preview_timing_ticks':preview,'geometry_after_resize':resized,'final_stats':stats()},indent=2)+'\n')
