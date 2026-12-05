"""Verify independent cursor delivery during asynchronous drawer population."""
import json,struct,subprocess,time,hashlib

def exercise(work,width,height,hmp,capture,cursor,wait_for,serial,frontend=None):
    def symbol(binary,name):
        text=subprocess.check_output(['nm','-an',str(binary)],text=True)
        return int(next(line.split()[0] for line in text.splitlines() if line.split()[-1:]==[name]),16)
    gpu=symbol(work/'kernel.elf','gpu_cursor_diagnostics');ui=symbol(work/'workbench.elf','wb_input_diagnostics')
    def words(address,name):
        file=work/(name+'.bin');file.unlink(missing_ok=True);hmp(f'pmemsave {address:#x} 20 "{file}"')
        wait_for(lambda:file.exists() and file.stat().st_size==20,name,timeout=10,interval=.01)
        return struct.unpack('<IIIII',file.read_bytes())
    def move(x,y):hmp(f'mouse_move {x-cursor[0]} {y-cursor[1]}');cursor[:]=[x,y]
    def click(x,y):move(x,y);time.sleep(.06);hmp('mouse_button 1');time.sleep(.08);hmp('mouse_button 0');time.sleep(.08)
    def double(x,y):click(x,y);hmp('mouse_button 1');time.sleep(.08);hmp('mouse_button 0')
    def normal():
        g=words(gpu,'gpu');return g[2]==0 and g[3]==g[4]
    wait_for(normal,'initial arrow',timeout=120)
    wait_for(lambda:'Workbench: directory /\n' in serial.read_text(),'root icons populated',timeout=120)
    busy_frames=words(ui,'ui')[3]
    for x in (280,width-40,280,width-40):
        move(x,height-45);time.sleep(.3)
    assert normal(), 'Ordinary pointer movement changed the arrow'
    assert words(ui,'ui')[3]==busy_frames, 'Hourglass appeared during ordinary pointer movement'
    click(178,224);time.sleep(.4)
    transitions=[]
    def transition(name,activate,complete):
        activate();samples=[];deadline=time.monotonic()+100;visible=set()
        while time.monotonic()<deadline:
            move(280 if len(samples)%2 else width-40,height-45);time.sleep(.045)
            g=words(gpu,'gpu');u=words(ui,'ui');sample={'gpu':g,'ui':u};samples.append(sample)
            if frontend:
                sprite=frontend.cursor_image();key=hashlib.sha256(sprite['pixels']).hexdigest()
                sample['visible_cursor']={'hash':key,'hotspot':sprite['hotspot']}
                if sprite['hotspot']==[12,12] and key not in visible:
                    from PIL import Image
                    Image.frombytes('RGBA',(sprite['width'],sprite['height']),sprite['pixels']).save(work/(name.lower()+'-hourglass-'+str(len(visible))+'.png'));visible.add(key)
            if len(samples)>=20 and u[0]-samples[0]['ui'][0]>=3 and complete() and normal():break
        else:raise AssertionError(name+': view did not finish')
        moves=sum(a['gpu'][:2]!=b['gpu'][:2] and b['gpu'][4]>a['gpu'][4] for a,b in zip(samples,samples[1:]))
        progress=samples[-1]['ui'][0]-samples[0]['ui'][0]
        assert moves>=2,name+': cursor commands stopped completing'
        assert progress>=3,name+': asynchronous loading blocked UI progress'
        assert samples[-1]['ui'][2]==0,name+': input backlog overflow'
        wait_for(normal,name+': arrow restored',timeout=15)
        if frontend:wait_for(lambda:frontend.cursor_image()['hotspot']==[0,0],name+': visible arrow restored',timeout=15)
        capture('cursor-after-'+name.lower());transitions.append({'view':name,'moves':moves,'ui_progress':progress,'samples':samples})
    transition('Preferences',lambda:click(410,height-25),lambda:True)
    click(98,88);time.sleep(.5);wait_for(normal,'Preferences closed',timeout=20)
    transition('Directory',lambda:double(250,145),lambda:'Workbench: directory /Busy' in serial.read_text())
    mouse=symbol(work/'workbench.elf','mouse')
    wait_for(lambda:words(mouse,'ui-pointer')[:2]==words(gpu,'gpu')[:2],'UI pointer matches hardware cursor',timeout=20)
    text=serial.read_text();assert 'TRAP ' not in text and 'LVGL assertion' not in text,text
    (work/'cursor-result.json').write_text(json.dumps({'passed':True,'transitions':transitions},indent=2)+'\n')
