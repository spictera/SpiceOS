"""Exercise marquee selection, group drags, persisted layout and safe moves."""
import json,struct,subprocess,time

def exercise(work,width,height,hmp,capture,cursor,wait_for,serial,disk,*,pointer_only=False):
    from install_workbench import load_directory,SECTOR,checksum
    symbols=subprocess.check_output(['nm','-an',str(work/'workbench.elf')],text=True)
    def read(name):
        address=int(next(s.split()[0] for s in symbols.splitlines() if s.split()[-1:]==[name]),16)
        file=work/(name+'.bin');file.unlink(missing_ok=True);hmp(f'pmemsave {address:#x} 32 "{file}"')
        wait_for(lambda:file.exists() and file.stat().st_size==32,name,timeout=10,interval=.01)
        return struct.unpack('<8i',file.read_bytes())
    def state():return read('wb_drag_diagnostics')
    def records():return load_directory(disk)
    def data(name):
        image,_,_,_,entries=records();entry=next((e for e in entries if e['name']==name),None)
        return None if not entry else bytes(image[entry['start']*SECTOR:entry['start']*SECTOR+entry['size']])
    def move(x,y):hmp(f'mouse_move {x-cursor[0]} {y-cursor[1]}');cursor[:]=[x,y]
    def edge(value):hmp(f'mouse_button {value}');time.sleep(.09)
    def click(x,y):move(x,y);time.sleep(.08);edge(1);edge(0)
    def double(x,y):click(x,y);time.sleep(.08);edge(1);edge(0)
    def listing(path,count=1):wait_for(lambda:serial.read_text().count('Workbench: directory '+path+'\n')>=count,'directory '+path,timeout=70)
    def marquee(right,bottom,expected,prefix):
        click(530,330);time.sleep(.15)
        move(106,125);edge(1);move(right,bottom)
        wait_for(lambda:state()[0]==1 and state()[1]==expected,'marquee selection')
        def selected_painted():
            frame=capture(prefix+'-ants-a');offset=(160*width+115)*3
            rgb=frame[offset:offset+3];return len(rgb)==3 and rgb[2]>rgb[0]+20
        wait_for(selected_painted,'selection highlight painted',timeout=15)
        a=capture(prefix+'-ants-a')
        wait_for(lambda:capture(prefix+'-ants-b')!=a,'animated dotted selection border',timeout=10,interval=.13)
        edge(0);wait_for(lambda:state()[0]==0 and state()[5]==0 and state()[1]==expected,'released marquee preserves selection')
        capture(prefix+'-selected')
    def drag(x,y,to_x,to_y,prefix):
        move(x,y);edge(1);move(to_x,to_y)
        wait_for(lambda:state()[0]==3 and state()[5]==1,'visible group drag')
        gx=min(to_x+14,width-220);gy=min(to_y+14,height-76)
        def preview_painted():
            frame=capture(prefix+'-ghost');offset=((gy+20)*width+gx)*3
            rgb=frame[offset:offset+3]
            return len(rgb)==3 and rgb[1]>rgb[0]+25 and rgb[1]>rgb[2]+20
        wait_for(preview_painted,'group preview painted',timeout=20)
        edge(0)
    listing('/');click(178,224);time.sleep(.3);double(250,145);listing('/Drag')
    marquee(400,200,3,'mixed-files-drawer')
    marquee(320,200,2,'ignores-empty-cell-padding')
    marquee(300,200,2,'two-files')
    saves=state()[3];drag(152,145,152,235,'arrange')
    wait_for(lambda:state()[3]>saves,'layout saved',timeout=60)
    layout=data('Drag/.wb-icons');assert layout and layout[:8]==b'WBICON1\0'
    _,n,stored,_=struct.unpack_from('<IIII',layout,8);assert stored==checksum(layout,16)
    positions={name.split(b'\0')[0].decode():(x,y) for name,x,y in struct.iter_unpack('<64sii',layout[24:])}
    assert positions['a.txt']==(0,90) and positions['b.txt']==(100,90),positions
    assert positions['Folder']==(200,0) and positions['Dest']==(300,0),positions
    capture('arranged-icons')
    click(124,102);listing('/',2);time.sleep(.6);double(250,145);listing('/Drag',2)
    click(152,235);wait_for(lambda:state()[1]==1,'restored position is clickable')
    # Re-select the pair at its saved coordinates.
    click(530,330);move(106,210);edge(1);move(300,300)
    wait_for(lambda:state()[1]==2,'selection at saved positions');edge(0)
    before=state()[2];drag(152,235,452,145,'collision')
    wait_for(lambda:state()[4]==-5,'collision rejected',timeout=60)
    assert state()[2]==before and data('Drag/a.txt')==b'A payload' and data('Drag/b.txt')==b'B payload'
    assert data('Drag/Dest/a.txt')==b'Keep existing' and data('Drag/Dest/b.txt') is None
    capture('collision-keeps-files')
    if pointer_only:
        drag(152,235,352,145,'drop-on-drawer')
        wait_for(lambda:state()[2]>before,'drop onto a directory',timeout=60)
        assert data('Drag/Folder/a.txt')==b'A payload' and data('Drag/Folder/b.txt')==b'B payload'
        assert data('Drag/a.txt') is None and data('Drag/Folder/a.txt.info') is not None
    else:
        # Move the selected files to an arbitrary path with the toolbar action.
        click(182,102);time.sleep(.5);capture('move-to-dialog')
        click(220,174);hmp('sendkey end 30')
        for _ in range(8):hmp('sendkey backspace 20');time.sleep(.06)
        for key in ['slash','shift-o','t','h','e','r']:hmp('sendkey '+key+' 30');time.sleep(.08)
        capture('move-to-path');click(180,200)
        wait_for(lambda:state()[2]>before,'arbitrary path move',timeout=60)
        assert data('Other/a.txt')==b'A payload' and data('Other/b.txt')==b'B payload'
        assert data('Other/a.txt.info') is not None and data('Drag/a.txt') is None
    listing('/Drag',3);time.sleep(.4)
    moved=state()[2];drag(352,145,width-48,height-66,'trash-folder')
    wait_for(lambda:state()[2]>moved,'directory moved to Trash',timeout=60)
    assert data('Trash/Folder/child.dat')==b'Nested payload' and data('Trash/Folder.info') is not None
    assert data('Drag/Folder/child.dat') is None
    time.sleep(.6);double(width-48,height-66);listing('/Trash')
    capture('trash-recovers-directory')
    moved=state()[2];drag(152,145,48,68,'recover-to-system')
    wait_for(lambda:state()[2]>moved,'recover directory from Trash',timeout=60)
    assert data('Folder/child.dat')==b'Nested payload' and data('Trash/Folder/child.dat') is None
    assert 'TRAP ' not in serial.read_text(),serial.read_text()
    result={'passed':True,'positions':positions,'final_drag_state':state(),'trash_was_reversible':True,'group_collision_left_sources_unchanged':True}
    (work/'drag-drop-result.json').write_text(json.dumps(result,indent=2)+'\n')


def verify_reboot(work,hmp,capture,cursor,wait_for,serial):
    symbols=subprocess.check_output(['nm','-an',str(work/'workbench.elf')],text=True)
    address=int(next(s.split()[0] for s in symbols.splitlines() if s.split()[-1:]==['wb_drag_diagnostics']),16)
    def selected():
        p=work/'reboot-drag.bin';p.unlink(missing_ok=True);hmp(f'pmemsave {address:#x} 32 "{p}"')
        wait_for(lambda:p.exists() and p.stat().st_size==32,'restored selection');return struct.unpack('<8i',p.read_bytes())[1]
    def click(x,y):
        hmp(f'mouse_move {x-cursor[0]} {y-cursor[1]}');cursor[:]=[x,y];time.sleep(.1);hmp('mouse_button 1');time.sleep(.09);hmp('mouse_button 0');time.sleep(.1)
    wait_for(lambda:'Workbench: directory /\n' in serial.read_text(),'root after reboot',timeout=60)
    click(178,224);click(250,145);hmp('mouse_button 1');time.sleep(.09);hmp('mouse_button 0')
    wait_for(lambda:'Workbench: directory /Drag' in serial.read_text(),'saved drawer reopened',timeout=60)
    click(452,145);wait_for(lambda:selected()==1,'saved Dest position restored after reboot')
    capture('positions-after-reboot')
