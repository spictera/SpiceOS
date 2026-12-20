#!/usr/bin/env python3
"""Boot LVGL on CHERI QEMU using a disposable SpiceFS image.

The default headless mode needs no desktop session or local sockets. Optional
--frontend-input tests use a private X display. Captures PPM screenshots and checks
real mouse, keyboard, filesystem, appearance and window interactions.
"""
import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parent.parent


def wait_for(predicate, description, timeout=40, interval=.1):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if predicate():
            return
        time.sleep(interval)
    raise AssertionError('Timed out: ' + description)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--qemu', default='/home/daleto/cheri/output/sdk/bin/qemu-system-riscv64cheri')
    parser.add_argument('--audio-backend', choices=['wav','sdl'], default='wav', help='Host audio backend; SDL is supported for menu/playback interaction tests')
    parser.add_argument('--frontend-input', choices=['gtk','sdl'], help='Test graphical input through XTest on a private X display')
    parser.add_argument('--fullscreen', action='store_true', help='Start the graphical frontend fullscreen on a matching private X display')
    parser.add_argument('--boot-timeout', type=float, default=40, help='Seconds allowed for guest startup')
    parser.add_argument('--icount',choices=['auto','0','1','2','3'],help='Instruction-count timebase; bounds single-thread TCG hart turns by timer deadlines')
    parser.add_argument('--accel', default='tcg,thread=single', help='QEMU accelerator (use tcg,thread=single for CHERI builds without MTTCG support)')
    parser.add_argument('--disk', type=Path, default=ROOT / 'qemu-spicefs-v2.img')
    parser.add_argument('--compress-captures',action='store_true',help='Store evidence screenshots as lossless .ppm.gz files')
    parser.add_argument('--output', type=Path, help='Keep logs and screenshots here (must be new)')
    parser.add_argument('--browser', action='store_true', help='Exercise the native browser preview')
    parser.add_argument('--browser-demo', action='store_true', help='Open the offline JavaScript demo and verify its repaint')
    parser.add_argument('--browser-network', action='store_true', help='Test HTTP/HTTPS using disposable loopback fixtures')
    parser.add_argument('--browser-network-smoke', action='store_true', help='Check local HTTP/gzip/HTTPS without 20,000-paragraph layout stress')
    parser.add_argument('--browser-css', action='store_true', help='Test stylesheet redirects/imports, cascade and styled flex layout')
    parser.add_argument('--browser-stack', action='store_true', help='Exercise deep styled DOM and a subsequent font request')
    parser.add_argument('--browser-engine', action='store_true', help='Test native grid, generated content and downloaded fonts')
    parser.add_argument('--browser-images', action='store_true', help='Test image fetching, decoding and navigation with local fixtures')
    parser.add_argument('--browser-live-timeout', type=int, default=120, help='Seconds allowed for live navigation, styles and web fonts')
    parser.add_argument('--browser-live-settle', type=float, default=2, help='Seconds to wait for scripts and paint after live loading')
    parser.add_argument('--browser-live-images', action='store_true', help='Wait for and verify images on the live page')
    parser.add_argument('--browser-live-complete', action='store_true', help='Wait for the live page resource queue to finish')
    parser.add_argument('--browser-live-plain', action='store_true', help='Capture the live page with author styles disabled')
    parser.add_argument('--browser-live-url', help='Also load a public HTTP/HTTPS page in QEMU')
    parser.add_argument('--modplayer-browser',action='store_true',help='Play WOMAD while starting the browser fetch worker')
    parser.add_argument('--audio-drag',action='store_true',help='Stress window dragging and release during MP3 audio playback')
    parser.add_argument('--latency-profile',action='store_true',help='Capture per-hart IRQ-off and per-lock latency counters')
    parser.add_argument('--video-drag',action='store_true',help='Check live dragging and resizing during MPEG audio/video')
    parser.add_argument('--video-performance', action='store_true', help='Measure eight seconds of MPEG playback under QEMU')
    parser.add_argument('--videoplayer',action='store_true',help='Test native MPEG video, pause/resume and audio')
    parser.add_argument('--mp3player',action='store_true',help='Test native MP3 playback, file picker and exclusive audio ownership')
    parser.add_argument('--modplayer',action='store_true',help='Test independently loaded MODPlayer UI and AC97 output')
    parser.add_argument('--drag-drop',action='store_true',help='Test marquee selection, group moves, Trash and persistent icon positions')
    parser.add_argument('--async-drawers',action='store_true',help='Test double-click icon drawers, asynchronous first-frame loading, cancellation and geometry')
    parser.add_argument('--cursor-busy',action='store_true',help='Verify cursor movement and animation while view construction blocks the UI')
    parser.add_argument('--desktop-settings',action='store_true',help='Exercise status indicators, network/audio/location preferences and native icons')
    parser.add_argument('--file-associations', action='store_true', help='Exercise editable MIME/program mappings and persistence')
    parser.add_argument('--keyboard', action='store_true', help='Test Swedish layout selection, typing and persistence')
    parser.add_argument('--browser-live-tls-only', action='store_true', help='Accept an unsupported/oversized body after verified live TLS')
    parser.add_argument('--legacy-layout',action='store_true',help='Boot a legacy 32-entry v2 directory after installing test files')
    parser.add_argument('--workbench-menu', action='store_true', help='Stress top-left Workbench menu clicks and rapid pointer motion')
    parser.add_argument('--display-only',action='store_true',help='Verify negotiated display mode and desktop framebuffer only')
    parser.add_argument('--wasm', action='store_true', help='Double-click the standalone Wasm game and test its canvas input')
    parser.add_argument('--display-size', default='640x480', help='Guest display mode, e.g. 1280x800')
    args = parser.parse_args()
    if args.frontend_input and not (args.workbench_menu or args.cursor_busy or args.async_drawers or args.drag_drop):
        parser.error('--frontend-input requires --workbench-menu, --cursor-busy, --async-drawers or --drag-drop')
    if args.fullscreen and not args.frontend_input:
        parser.error('--fullscreen requires --frontend-input')
    if args.audio_backend=='sdl' and not (args.workbench_menu and args.videoplayer):
        parser.error('--audio-backend sdl requires --workbench-menu --videoplayer')
    if args.browser_network_smoke:args.browser_network=True
    if args.video_drag or args.video_performance:args.videoplayer=True
    if args.audio_drag:args.mp3player=True
    if args.modplayer_browser or args.mp3player:args.modplayer=True
    width,height=map(int,args.display_size.split('x'))
    if args.browser_stack:args.browser_engine=True
    if args.browser_demo or args.browser_network or args.browser_live_url or args.browser_images or args.browser_css or args.browser_engine:
        args.browser = True
    temporary = tempfile.TemporaryDirectory(prefix='lvgl-test-')
    work = Path(temporary.name)
    if args.output:
        args.output.mkdir(parents=True, exist_ok=False)
        work = args.output.resolve()
    fixtures = None
    if args.browser_network or args.browser_images or args.browser_css or args.browser_engine or args.modplayer_browser:
        from browser_test_servers import BrowserServers
        fixtures = BrowserServers(work)
    disk = work / 'disk.img'
    serial = work / 'serial.log'
    if args.wasm or args.browser or args.keyboard or args.modplayer or args.videoplayer or args.file_associations or args.desktop_settings or args.cursor_busy or args.async_drawers or args.drag_drop:
        disk.write_bytes(bytes(16 * 1024 * 1024))
    else:
        shutil.copyfile(args.disk, disk)
    subprocess.run(['python3', str(ROOT / 'tools/install_workbench.py'), str(disk), str(ROOT / 'workbench.bin')], check=True)
    if args.wasm:
        from install_workbench import install_entries
        programs = [(name, (ROOT/'build/wasm'/name).read_bytes())
                    for name in ('doom.wasm', 'loop.wasm', 'probe.wasm')]
        install_entries(disk, programs + [('apps', None), ('apps/data', None), ('apps/data/note', b'SAOS')])
    if args.drag_drop:
        shutil.copyfile(ROOT/"workbench.elf",work/"workbench.elf")
        from install_workbench import install_entries
        install_entries(disk,[("Drag",None),("Drag/a.txt",b"A payload"),("Drag/b.txt",b"B payload"),("Drag/Folder",None),("Drag/Folder/child.dat",b"Nested payload"),("Drag/Dest",None),("Drag/Dest/a.txt",b"Keep existing"),("Drag/a.txt.info",(ROOT/"icons/native/def_mod.info").read_bytes()),("Drag/Folder.info",(ROOT/"icons/native/def_drawer.info").read_bytes()),("Other",None)])
    if args.async_drawers:
        shutil.copyfile(ROOT/"workbench.elf",work/"workbench.elf")
        from generate_cursor_fixture import populate
        from install_workbench import install_entries
        populate(disk,1024)
        install_entries(disk,[("Small",None),("Small/notes.txt",b"Asynchronous file preview works.\n"),("Small/notes.txt.info",(ROOT/"icons/native/def_mod.icon").read_bytes())])
    if args.cursor_busy:
        shutil.copyfile(ROOT/"kernel.elf",work/"kernel.elf")
        shutil.copyfile(ROOT/"workbench.elf",work/"workbench.elf")
        from install_workbench import install_entries
        from generate_cursor_fixture import populate
        populate(disk)
    if args.audio_drag or args.video_drag:shutil.copyfile(ROOT/'workbench.elf',work/'workbench.elf')
    if args.videoplayer:
        from install_workbench import install_entries
        # Put the application beyond the legacy 32-slot boundary.
        install_entries(disk,[(f'fixture{i:02}',b'capacity fixture') for i in range(32)])
        subprocess.run(['python3',str(ROOT/'tools/install_videoplayer.py'),str(disk),str(ROOT/'videoplayer.bin')],check=True)
        from install_workbench import install_entries
        if not args.video_performance:
            long_clip=work/'long.mpg'
            subprocess.run(['ffmpeg','-nostdin','-hide_banner','-loglevel','error','-stream_loop','4','-i',str(ROOT/'apps/videoplayer/samples/demo.mpg'),'-t','120','-c','copy','-f','mpeg',str(long_clip)],check=True)
            install_entries(disk,[('Videos/demo.mpg',long_clip.read_bytes())])
        silent=work/'second.mpeg'
        subprocess.run(['ffmpeg','-nostdin','-hide_banner','-loglevel','error','-i',str(ROOT/'apps/videoplayer/samples/demo.mpg'),'-t','2','-an','-c:v','copy','-f','mpeg',str(silent)],check=True)
        tiny=work/'short.mpg'
        subprocess.run(['ffmpeg','-nostdin','-hide_banner','-loglevel','error','-i',str(ROOT/'apps/videoplayer/samples/demo.mpg'),'-t','0.2','-c','copy','-f','mpeg',str(tiny)],check=True)
        install_entries(disk,[('Videos/second.mpeg',silent.read_bytes()),('Videos/short.mpg',tiny.read_bytes())])
    if args.desktop_settings:
        from install_workbench import install_entries
        from make_native_icons import KINDS
        icon_entries=[('ENVARC',None),('ENVARC/sys',None),('Types',None)]
        for name in ('song.mod','song.mp3','clip.mpg','notes.txt','picture.png','archive.lha','document.pdf','page.html','app.bin','unknown.xyz'):
            icon_entries.append(('Types/'+name,b'Icon fixture'))
        icon_entries.append(('Types/unknown.xyz.icon',(ROOT/'icons/native/def_mod.icon').read_bytes()))
        icon_entries += [('ENVARC/sys/def_'+kind+'.icon',(ROOT/'icons/native'/('def_'+kind+'.icon')).read_bytes()) for kind in KINDS]
        install_entries(disk,icon_entries)
    if args.file_associations:
        subprocess.run(['python3',str(ROOT/'tools/install_modplayer.py'),str(disk),str(ROOT/'modplayer.bin')],check=True)
        from install_workbench import install_entries
        from generate_mod_fixture import module
        install_entries(disk,[('Music/custom.TUNE',module('Associated tune'))])
    if args.modplayer:
        subprocess.run(['python3',str(ROOT/'tools/install_modplayer.py'),str(disk),str(ROOT/'modplayer.bin')],check=True)
        from install_workbench import install_entries
        from generate_mod_fixture import module
        install_entries(disk,[('Music/second.mod',module('Second tune'))])
        if args.mp3player:
            subprocess.run(['python3',str(ROOT/'tools/install_mp3player.py'),str(disk),str(ROOT/'mp3player.bin')],check=True)
            sample=ROOT/'apps/mp3player/samples/demo.mp3'
            if args.audio_drag:
                # Leave ample time for slow CHERI emulation and screenshots.
                sample=work/'drag-tone.mp3'
                subprocess.run(['ffmpeg','-nostdin','-hide_banner','-loglevel','error','-f','lavfi','-i','sine=frequency=440:duration=120:sample_rate=44100','-ac','2','-c:a','libmp3lame','-b:a','64k',str(sample)],check=True)
            install_entries(disk,[('Music/test.mp3',sample.read_bytes())])

    if args.browser:
        import sys
        sys.dont_write_bytecode = True
        from install_workbench import install_entries
        entries=[("example.html", (ROOT / "apps/browser/pages/example.html").read_bytes())]
        if fixtures:
            entries += [("SYS",None),("SYS/Prefs",None),("SYS/Prefs/browser-ca.pem",fixtures.ca)]
        install_entries(disk, entries)
    if args.legacy_layout:
        import struct
        from install_workbench import load_directory,checksum
        image,active,_,_,entries=load_directory(disk)
        assert not any(e['flags']&1 for e in entries[32:]),'Too many entries for legacy layout'
        legacy=bytearray(active[:3072])
        struct.pack_into('<I',legacy,20,checksum(legacy,20))
        image[512:7*512]=legacy;image[7*512:13*512]=legacy
        struct.pack_into('<QQQQ',image,24,1,7,6,13)
        struct.pack_into('<I',image,56,checksum(image[:512],56))
        disk.write_bytes(image)
    display_backend = 'gtk,show-menubar=off,show-tabs=off,zoom-to-fit=off' if args.frontend_input=='gtk' else ('sdl' if args.frontend_input=='sdl' else 'none')
    command = [args.qemu, '-M', 'virt', '-m', '1G', '-smp', '2', '-accel', args.accel, '-cpu', 'any', '-display', display_backend,
               '-monitor', 'stdio', '-serial', 'file:' + str(serial), '-bios', 'none',
               '-kernel', str(ROOT / 'kernel.elf'), '-global', 'virtio-mmio.force-legacy=false',
               '-drive', f'if=none,id=disk0,format=raw,file={disk}', '-device', 'virtio-blk-device,drive=disk0',
               '-device', 'virtio-keyboard-device', '-device', f'virtio-gpu-device,xres={width},yres={height}', '-device', 'virtio-tablet-device' if args.frontend_input else 'virtio-mouse-device',
               '-netdev', 'user,id=net0', '-device', 'virtio-net-device,netdev=net0',
               '-object', 'rng-random,id=rng0,filename=/dev/urandom', '-device', 'virtio-rng-device,rng=rng0']
    if args.fullscreen:
        command += ['-full-screen']
    if args.icount:command += ['-icount',f'shift={args.icount},align=off,sleep=on']
    if args.wasm or args.modplayer or args.videoplayer or args.desktop_settings or args.cursor_busy or args.async_drawers or args.drag_drop:
        audio_backend = 'sdl,id=modaudio' if args.audio_backend=='sdl' else f'wav,id=modaudio,path={work / "audio.wav"},out.frequency=44100,out.channels=2'
        command += ['-audiodev',audio_backend,'-device','AC97,audiodev=modaudio']
    with (work / 'monitor.log').open('w') as log:
        process = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=log, stderr=log, text=True)
        frontend_input = None
        try:
            def booted():
                if process.poll() is not None:
                    raise AssertionError('QEMU exited: ' + (work / 'monitor.log').read_text())
                return serial.exists() and 'LVGL first frame presented' in serial.read_text()
            try:
                wait_for(booted, 'LVGL first frame', timeout=args.boot_timeout)
            except Exception:
                if process.poll() is None:
                    process.stdin.write('cpu 0\ninfo registers\ncpu 1\ninfo registers\n');process.stdin.flush();time.sleep(.5)
                raise

            if args.frontend_input:
                from qemu_x11_input import QemuX11Input
                frontend_input = QemuX11Input(width, height, process.pid, absolute_motion=True)

            def hmp(text):
                if frontend_input and frontend_input.command(text):return
                process.stdin.write(text + '\n')
                process.stdin.flush()

            # Wait for simulated input/render work on slower CHERI emulators.
            def settle():
                time.sleep(2)

            def capture(name):
                target = work / (name + '.ppm')
                target.unlink(missing_ok=True)
                hmp('screendump ' + str(target))
                wait_for(lambda: target.exists() and target.stat().st_size >= width * height * 3,
                         'screenshot ' + name)
                raw=target.read_bytes()
                if args.compress_captures:
                    import gzip
                    target.with_suffix('.ppm.gz').write_bytes(gzip.compress(raw,compresslevel=1))
                    target.unlink()
                data = raw.split(b'\n', 3)
                assert data[:3] == [b'P6', f'{width} {height}'.encode(), b'255'], 'Unexpected display format'
                return data[3]

            cursor = [width//2, height//2]

            def move(x, y):
                hmp(f'mouse_move {x-cursor[0]} {y-cursor[1]}')
                cursor[:] = [x, y]
                settle()

            def click(x, y):
                move(x, y)
                hmp('mouse_button 1')
                time.sleep(.25)
                hmp('mouse_button 0')
                settle()

            def double_click(x,y):
                move(x,y)
                for _ in range(2):
                    hmp('mouse_button 1');time.sleep(.08);hmp('mouse_button 0');time.sleep(.08)
                settle()

            def pixel(data, x, y):
                offset = (y * width + x) * 3
                return data[offset:offset + 3]

            initial = capture('desktop')
            assert pixel(initial, 600, 200) != bytes(3), 'Blank framebuffer'
            if args.wasm:
                wait_for(lambda:'Workbench: directory /' in serial.read_text(),'root drawer')
                double_click(250,145)
                wait_for(lambda:'WASM: launched /doom.wasm' in serial.read_text(),'Wasm file association')
                first = capture('wasm-game')
                assert bytes.fromhex('132435') in first, 'Game canvas did not present'

                def canvas(frame):
                    return b''.join(frame[(y*width+225)*3:(y*width+415)*3]
                                    for y in range(225, 315))

                hmp('sendkey up 800')
                settle()
                moved = capture('wasm-game-moved')
                assert canvas(moved) != canvas(first), 'Game did not respond to keyboard input'
                click(384,250)
                assert canvas(capture('wasm-game-turned')) != canvas(moved), 'Game did not respond to mouse input'
                hmp('sendkey spc 250')
                audio = work / 'audio.wav'
                wait_for(lambda: audio.exists() and any(audio.read_bytes()[44:]), 'Wasm PCM output')

                double_click(250,145)
                wait_for(lambda:serial.read_text().count('WASM: launched /doom.wasm') == 2,
                         'second Wasm instance')
                click(422,194)
                wait_for(lambda:'WASM: window closed' in serial.read_text(),'close second Wasm instance')
                double_click(350,145)
                wait_for(lambda:'instruction limit exceeded' in serial.read_text(),'Wasm instruction limit')
                double_click(450,145)
                wait_for(lambda:'WASI fixture passed' in serial.read_text(),'WASI preopen, arguments and memory growth')
                wait_for(lambda:'WASM: launched /probe.wasm' in serial.read_text(),'Workbench recovery after trap')
                click(150,14)
                for key in ('w a s m r u n spc slash p r o b e dot w a s m spc t o k e n ret').split():
                    hmp('sendkey ' + key + ' 30')
                    time.sleep(.08)
                wait_for(lambda:'WASI CLI argument verified' in serial.read_text(),'SpiceShell WASMRUN arguments')
                assert serial.read_text().count('WASM: Exception:') == 1, 'Unexpected Wasm trap'
                assert 'TRAP  task=Workbench' not in serial.read_text(), 'Workbench trapped'
                print('PASS: Wasm double-click, canvas, input, PCM, concurrent instances, trap recovery, WASI and WASMRUN')
                return
            if args.drag_drop:
                from drag_drop_probe import exercise,verify_reboot
                exercise(work,width,height,hmp,capture,cursor,wait_for,serial,disk,
                         pointer_only=frontend_input is not None)
                process.terminate();process.wait(timeout=5)
                serial.rename(work/'serial-first-boot.log')
                process=subprocess.Popen(command,stdin=subprocess.PIPE,stdout=log,stderr=log,text=True)
                cursor[:]=[width//2,height//2]
                wait_for(booted,'drag/drop settings after reboot',timeout=args.boot_timeout)
                if frontend_input:
                    frontend_input.close()
                    frontend_input = QemuX11Input(width, height, process.pid, absolute_motion=True)
                verify_reboot(work,hmp,capture,cursor,wait_for,serial)
                print('PASS: animated marquee, persistent multi-selection, group preview, saved placement across reboot, safe group move, collision rejection and recoverable Trash',flush=True)
                print('Evidence: '+str(work));return
            if args.async_drawers:
                from async_drawer_probe import exercise
                exercise(work,width,height,hmp,capture,cursor,wait_for,serial)
                print('PASS: double-click icon drawers, empty shell before I/O, streamed loading, cancellation, .info icons, asynchronous preview and drag/resize during loading',flush=True)
                print('Evidence: '+str(work));return
            if args.cursor_busy:
                from cursor_busy_probe import exercise
                exercise(work,width,height,hmp,capture,cursor,wait_for,serial,frontend_input)
                print('PASS: cursor movement and UI progress during asynchronous drawer loading; arrow restored after presentation',flush=True)
                print('Evidence: '+str(work));return
            if args.desktop_settings:
                import struct
                from install_workbench import load_directory,SECTOR
                def saved_record(prefix):
                    image,_,_,_,records=load_directory(disk)
                    row=next(r for r in records if r['name'].startswith('ENVARC/sys/'+prefix) and r['name'].endswith('.prefs'))
                    return image[row['start']*SECTOR:row['start']*SECTOR+row['size']]
                def tabs(count):
                    for _ in range(count):hmp('sendkey tab 30');time.sleep(.2)
                    hmp('sendkey ret 30');settle()
                click(width-100,14)
                wait_for(lambda:'Workbench: network panel opened' in serial.read_text(),'network settings panel')
                wait_for(lambda:pixel(capture('network-settings'),85,110)==bytes([149]*3),'network panel painted')
                click(238,251);tabs(6)
                wait_for(lambda:'Workbench: network settings applied' in serial.read_text(),'network disabled and saved')
                assert struct.unpack_from('<II',saved_record('network.'))==(0x4e455431,2)
                capture('network-disabled')
                click(width-62,14)
                wait_for(lambda:'Workbench: audio panel opened' in serial.read_text(),'audio settings panel')
                settle();capture('audio-settings')
                click(238,229);tabs(2)
                wait_for(lambda:'Workbench: master audio applied' in serial.read_text(),'master mute saved')
                assert struct.unpack('<III',saved_record('audio-'))==(0x41554431,65536,1)
                capture('audio-muted')
                click(width-24,14)
                wait_for(lambda:'Workbench: location panel opened' in serial.read_text(),'location settings panel')
                settle();capture('location-settings')
                click(238,162);click(238,239);tabs(4)
                wait_for(lambda:'Workbench: location settings applied' in serial.read_text(),'manual location saved')
                assert struct.unpack('<IiiiiI',saved_record('location-'))==(0x4c4f4331,1,1,0,0,1000)
                capture('location-enabled')
                # Voice Control panel: scroll the preference sidebar to the last
                # subject and bind a command to a different desktop action.
                # The sidebar is scrolled to Location; wheel to the bottom,
                # where Voice Control is the last subject, and select it.
                move(141,180)
                for _ in range(16):hmp('mouse_move 0 0 -3');time.sleep(.05)
                settle()
                capture('voice-sidebar-bottom')
                click(141,196)
                wait_for(lambda:'Workbench: voice control panel opened' in serial.read_text(),'voice control panel')
                settle();capture('voice-preferences')
                # "open browser" is the first binding row: its Test button
                # runs the configured action (default: open SpiceNet).
                # Rebind "open browser" from Open SpiceNet to Open Notepad
                # (second list entry), scroll the panel to Save, and check
                # the per-user record written to /ENVARC/sys.
                click(420,290)
                settle();capture('voice-dropdown-open')
                click(390,140)
                settle();capture('voice-rebound')
                move(232,300)
                for _ in range(24):hmp('mouse_move 0 0 -3');time.sleep(.05)
                settle();capture('voice-panel-bottom')
                click(263,143)
                wait_for(lambda:'Workbench: voice preferences applied' in serial.read_text(),'voice preferences saved')
                voice_record=saved_record('voice-')
                # struct { uint32 magic; uint8 enabled; uint8 action[13]; } plus
                # 3 bytes of trailing alignment padding as stored on disk.
                assert len(voice_record)==20 and struct.unpack_from('<I',voice_record)[0]==0x564f4332
                assert voice_record[4]==0,'voice control must be opt-in via Preferences'
                assert voice_record[5:18]==bytes([2,2]+list(range(3,14))),voice_record[5:18]
                # Scroll back up and use Test: it must now run the saved
                # binding (Open Notepad) rather than the old default.
                for _ in range(24):hmp('mouse_move 0 0 3');time.sleep(.05)
                settle()
                click(516,290)
                wait_for(lambda:'VoiceControl: open notepad' in serial.read_text(),'voice rebound test action')
                assert 'VoiceControl: open browser' not in serial.read_text()
                move(232,300)
                for _ in range(24):hmp('mouse_move 0 0 -3');time.sleep(.05)
                settle();capture('voice-panel-bottom')
                click(263,113)
                wait_for(lambda:'Workbench: voice preferences applied' in serial.read_text(),'voice preferences saved')
                voice_record=saved_record('voice-')
                # struct { uint32 magic; uint8 enabled; uint8 action[13]; } plus
                # 3 bytes of trailing alignment padding as stored on disk.
                assert len(voice_record)==20 and struct.unpack_from('<I',voice_record)[0]==0x564f4332
                assert voice_record[4]==0,'voice control must be opt-in via Preferences'
                assert voice_record[5:18]==bytes([2,2]+list(range(3,14))),voice_record[5:18]
                # Scroll back up and use Test: it must now run the saved
                # binding (Open Notepad) rather than the old default.
                for _ in range(24):hmp('mouse_move 0 0 3');time.sleep(.05)
                settle()
                click(513,262)
                wait_for(lambda:'VoiceControl: open notepad' in serial.read_text(),'voice rebound test action')
                assert 'VoiceControl: open browser' not in serial.read_text()
                process.terminate();process.wait(timeout=5)
                serial.rename(work/'serial-first-boot.log')
                process=subprocess.Popen(command,stdin=subprocess.PIPE,stdout=log,stderr=log,text=True)
                cursor[:]=[width//2,height//2]
                wait_for(booted,'settings after reboot',timeout=args.boot_timeout)
                settle();rebooted=capture('settings-restored')
                def grey(rgb):return min(rgb)>70 and max(rgb)<190 and max(rgb)-min(rgb)<8
                assert grey(pixel(rebooted,width-100,7)),'Network disable did not restore'
                assert grey(pixel(rebooted,width-66,12)),'Audio mute did not restore'
                assert max(pixel(rebooted,width-24,5))<5,'Manual location did not restore'
                click(178,224);double_click(350,145)
                wait_for(lambda:'Workbench: directory /Types' in serial.read_text(),'type icon directory')
                settle();capture('file-type-icons')
                assert 'TRAP ' not in serial.read_text(),serial.read_text()
                print('PASS: status controls, network disable, master mute, manual location, voice action preferences, persisted state across reboot and native file icons',flush=True)
                print('Evidence: '+str(work));return
            if args.workbench_menu and not args.videoplayer:
                from workbench_menu_probe import exercise
                exercise(work, width, height, hmp, capture, cursor, wait_for, serial)
                print('PASS: Workbench menu open/close, rapid mouse movement and click bursts', flush=True)
                print('Evidence: ' + str(work))
                return
            if args.display_only:
                assert pixel(initial,width-2,height-2)!=bytes(3),'Blank lower framebuffer'
                assert 'TRAP ' not in serial.read_text(),serial.read_text()
                print(f'PASS: negotiated {width}x{height} guest framebuffer and LVGL desktop')
                return
            if args.file_associations:
                from install_workbench import load_directory, SECTOR

                def saved_mapping():
                    image,_,_,_,entries=load_directory(disk)
                    entry=next((e for e in entries if e['name'].startswith('ENVARC/sys/filetypes-')),None)
                    return None if entry is None else image[entry['start']*SECTOR:entry['start']*SECTOR+entry['size']]

                def type_keys(keys):
                    for key in keys:
                        hmp('sendkey '+key+' 30')
                        time.sleep(.08)

                def open_mime():
                    click(410,455)
                    click(140,255)

                def select_tune():
                    click(276,291)
                    type_keys(['t','u','n','e'])
                    click(280,207)

                def save_mime():
                    saved_count=serial.read_text().count('Workbench: file associations saved')
                    click(258,336)
                    wait_for(lambda:serial.read_text().count('Workbench: file associations saved')>saved_count,
                             'saved MIME database')

                open_mime()
                def tree_rows(frame):
                    return b''.join(frame[(y*width+228)*3:(y*width+540)*3] for y in range(194,269))

                expanded=tree_rows(capture('file-types-database'))
                click(238,182) # Collapse using the disclosure box.
                assert tree_rows(capture('file-types-collapsed')) != expanded
                click(238,182)
                assert tree_rows(capture('file-types-expanded')) == expanded
                click(366,291) # Add opens the separate editor.
                capture('file-types-editor')
                click(188,195)
                type_keys(['t','u','n','e'])
                click(188,171)
                type_keys(['a','u','d','i','o','slash','x','minus','m','o','d'])
                capture('file-types-edited')
                click(74,301) # Stage the edit.
                assert saved_mapping() is None,'Editor OK wrote to disk before Save'
                save_mime()
                assert b'tune\taudio/x-mod\tMODPlayer\n' in saved_mapping()
                capture('file-types-saved')

                process.terminate();process.wait(timeout=5)
                serial.rename(work/'serial-first-boot.log')
                process=subprocess.Popen(command,stdin=subprocess.PIPE,stdout=log,stderr=log,text=True)
                cursor[:]=[width//2,height//2]
                wait_for(booted,'file associations after reboot',timeout=args.boot_timeout)
                click(178,224) # Close Notes; keep the Files rows accessible.
                double_click(350,145) # Music is the third root icon.
                wait_for(lambda:'Workbench: directory /Music' in serial.read_text(),'Music populated')
                double_click(350,145) # custom.TUNE is the third Music icon.
                wait_for(lambda:'MODPlayer: playlist added /Music/custom.TUNE' in serial.read_text(),
                         'custom extension launches associated program')
                capture('file-types-associated-program')
                click(116,80) # Close MOD Player.

                open_mime()
                select_tune()
                click(420,291) # Edit the filtered row.
                click(210,263)
                type_keys(['down','down','down','ret'])
                capture('file-types-program-selection')
                click(74,301)
                click(385,336) # Use updates the session only.
                assert b'tune\taudio/x-mod\tMODPlayer\n' in saved_mapping()
                click(98,88)
                double_click(350,145)
                wait_for(lambda:'Workbench: preview loaded' in serial.read_text(),'session handler opens Notes')
                assert serial.read_text().count('MODPlayer: playlist added /Music/custom.TUNE')==1
                capture('file-types-notes-handler')

                open_mime()
                select_tune()
                click(482,291) # Stage removal.
                click(515,336) # Cancel the staged removal.
                open_mime()
                select_tune()
                click(482,291)
                save_mime()
                assert b'tune\t' not in saved_mapping()
                assert 'TRAP ' not in serial.read_text()
                capture('file-types-removed')
                print('PASS: grouped MIME database, separate editor, staged Save/Use/Cancel and reboot persistence')
                print('Evidence: '+str(work));return
            if args.videoplayer:
                import array,wave
                click(48,14);click(80,254)
                wait_for(lambda:'VideoPlayer: UI ready' in serial.read_text() or 'TRAP' in serial.read_text(),'video UI')
                assert 'TRAP' not in serial.read_text(),serial.read_text()
                frame_width=min(720,width-32)
                frame_x=min(100,width-frame_width-8)
                dock_height=112 if width>=1000 and height>=600 else 40 if height<360 else 76
                transport_y=min(480,height-dock_height-72)-20
                add_x=frame_x+((frame_width-28)*62//100)+42
                done_x=frame_x+frame_width-48
                settle()
                capture('video-open')
                click(frame_x+93,transport_y)
                wait_for(lambda:'VideoPlayer: playing /Videos/demo.mpg' in serial.read_text() or 'TRAP' in serial.read_text(),'MPEG playback')
                assert 'TRAP' not in serial.read_text(),serial.read_text()
                if args.video_performance:
                    wait_for(lambda: 'first frame displayed' in serial.read_text(), 'first presented video frame')
                    pcm = work / 'audio.wav'
                    before = pcm.stat().st_size
                    start = time.monotonic()
                    time.sleep(8)
                    elapsed = time.monotonic() - start
                    samples = (pcm.stat().st_size - before) // 4
                    click(frame_x+238, transport_y)
                    wait_for(lambda: 'VideoPlayer: timing ' in serial.read_text(), 'guest timing report')
                    report = next(line for line in serial.read_text().splitlines()
                                  if line.startswith('VideoPlayer: timing '))
                    print(report)
                    print(f'Host interval {elapsed:.2f}s, WAV output {samples / 44100:.2f}s ({samples / elapsed:.0f} frames/s)')
                    print('Evidence: ' + str(work))
                    return
                def picture(frame):
                    return b''.join(frame[(y*width+frame_x+110)*3:(y*width+frame_x+325)*3] for y in range(185,min(300,transport_y-85)))
                wait_for(lambda:any(picture(capture('video-frame-a'))),'first visible MPEG frame',timeout=25,interval=.25)
                first=picture(capture('video-frame-a'))
                time.sleep(.5)
                wait_for(lambda:sum(a!=b for a,b in zip(first,picture(capture('video-frame-b'))))>1000,'changing MPEG frames',timeout=30)
                if args.workbench_menu:
                    from workbench_menu_probe import exercise
                    exercise(work, width, height, hmp, capture, cursor, wait_for, serial)
                    after_menu = picture(capture('menu-video-alive-a'))
                    wait_for(lambda:sum(a!=b for a,b in zip(after_menu,picture(capture('menu-video-alive-b'))))>1000,
                             'video still advances after menu/input stress', timeout=30)
                    print('PASS: Workbench menu and input bursts during native MPEG playback', flush=True)
                    print('Evidence: ' + str(work))
                    return
                # Reserve the WAV pitch/dropout sample before introducing
                # fullscreen transitions, intentional pauses or a different clip.
                wait_for(lambda:(work/'audio.wav').stat().st_size >= 44 + 4*44100*4,
                         'four seconds of windowed audio',timeout=30)
                video_drag_range=None
                if args.video_drag:
                    from video_interaction_probe import exercise
                    video_drag_range=exercise(work,width,hmp,capture,cursor,wait_for,settle)
                click(frame_x+frame_width-70,124)
                wait_for(lambda:pixel(capture('video-fullscreen'),0,0)==bytes(3),'fullscreen',interval=.25)
                def fullscreen_picture(frame):
                    return b''.join(frame[(y*width+width//4)*3:(y*width+3*width//4)*3]
                                    for y in range(height//4,3*height//4))
                fullscreen_audio_start=max(0,((work/'audio.wav').stat().st_size-44)//4)
                steady_frame=fullscreen_picture(capture('video-fullscreen-steady-a'))
                wait_for(lambda:(work/'audio.wav').stat().st_size >= 44+(fullscreen_audio_start+10*44100)*4,
                         'ten seconds of uninterrupted fullscreen audio',timeout=25)
                wait_for(lambda:sum(a!=b for a,b in zip(steady_frame,fullscreen_picture(capture('video-fullscreen-steady-b'))))>1000,
                         'fullscreen playback advances beyond seven seconds',timeout=5)
                hmp('sendkey spc 40')
                wait_for(lambda:'VideoPlayer: paused' in serial.read_text(),'Space pauses video')
                settle()
                still=fullscreen_picture(capture('video-paused-a'));time.sleep(.5)
                assert still==fullscreen_picture(capture('video-paused-b')),'Video changed while paused'
                hmp('sendkey spc 40')
                wait_for(lambda:'VideoPlayer: resumed' in serial.read_text(),'Space resumes video')
                wait_for(lambda:sum(a!=b for a,b in zip(still,fullscreen_picture(capture('video-resumed'))))>1000,
                         'resumed fullscreen frames',timeout=30,interval=.25)
                hmp('sendkey esc 40')
                wait_for(lambda:pixel(capture('video-windowed'),0,0)!=bytes(3),'Escape exits fullscreen',interval=.25)
                click(frame_x+238,transport_y)
                wait_for(lambda:'VideoPlayer: stopped' in serial.read_text(),'video stop')
                stopped=picture(capture('video-stopped-a'));time.sleep(.5)
                assert stopped==picture(capture('video-stopped-b')),'Video changed after Stop'
                click(add_x,204);capture('video-picker')
                click(frame_x+60,214)
                wait_for(lambda:'VideoPlayer: playlist added /Videos/second.mpeg' in serial.read_text(),'MPEG file picker')
                click(done_x,128)
                click(frame_x+93,transport_y)
                wait_for(lambda:'VideoPlayer: playing /Videos/second.mpeg' in serial.read_text(),'video-only playback')
                wait_for(lambda:'VideoPlayer: track finished' in serial.read_text(),'video-only EOF')
                capture('video-finished')
                click(add_x,204);click(frame_x+60,248)
                wait_for(lambda:'VideoPlayer: playlist added /Videos/short.mpg' in serial.read_text(),'short MPEG selection')
                short_audio_before=max(0,((work/'audio.wav').stat().st_size-44)//4)
                click(done_x,128);click(frame_x+93,transport_y)
                wait_for(lambda:'VideoPlayer: playing /Videos/short.mpg' in serial.read_text(),'short MPEG playback')
                wait_for(lambda:serial.read_text().count('VideoPlayer: track finished')>=2,'short MP2 drain below startup threshold')
                assert 'TRAP' not in serial.read_text(),serial.read_text()
                if args.video_drag:
                    import struct
                    symbols=subprocess.check_output(['nm','-an',str(ROOT/'kernel.elf')],text=True)
                    address=int(next(line.split()[0] for line in symbols.splitlines() if line.endswith(' b ac97_underruns')),16)
                    path=work/'underruns.bin';hmp(f'pmemsave {address:#x} 4 "{path}"')
                    wait_for(lambda:path.exists() and path.stat().st_size==4,'audio underrun counter',interval=.001)
                    print('AC97 DMA underruns:',struct.unpack('<I',path.read_bytes())[0],flush=True)
                if args.latency_profile:
                    from latency_probe import capture as capture_latency
                    capture_latency(work,ROOT/'kernel.elf',hmp,wait_for)
                process.terminate();process.wait(timeout=5)
                with wave.open(str(work/'audio.wav'),'rb') as wav:
                    assert wav.getnchannels()==2 and wav.getsampwidth()==2 and wav.getframerate()==44100
                    pcm=array.array('h',wav.readframes(wav.getnframes()))
                assert len(pcm)>88200 and max(map(abs,pcm))>100,'MPEG audio was silent'
                assert len(pcm)//2-short_audio_before>4410,'Short clip did not start/drain its primed PCM queue'
                first_sound=next(i for i in range(0,len(pcm),2) if abs(pcm[i])>100)
                tone=pcm[first_sound:first_sound+88200:2]
                crossings=sum(a<=0<b for a,b in zip(tone,tone[1:]))
                assert 400<crossings<480,('MPEG audio pitch mismatch',crossings)
                longest=run=0
                for sample in pcm[first_sound:first_sound+3*88200:2]:
                    run=run+1 if abs(sample)<=8 else 0;longest=max(longest,run)
                assert longest<128,('MPEG audio dropout',longest,'frames')
                longest=run=0
                for sample in pcm[(fullscreen_audio_start+22050)*2:(fullscreen_audio_start+10*44100)*2:2]:
                    run=run+1 if abs(sample)<=8 else 0;longest=max(longest,run)
                assert longest<128,('Fullscreen MPEG audio dropout',longest,'frames')
                if video_drag_range:
                    start,end=video_drag_range;longest=run=0
                    for sample in pcm[start*2:min(end*2,len(pcm)):2]:
                        run=run+1 if abs(sample)<=8 else 0;longest=max(longest,run)
                    assert longest<128,('Audio dropout during video interaction',longest,'frames')
                    print('PASS: video window movement, release, resize and continuous audio',flush=True)
                print('PASS: native MPEG-1 moving pictures, MP2 stereo audio without dropouts, pause/resume, Stop, file picker and video-only EOF')
                print('Evidence: '+str(work));return
            if args.modplayer:
                player='MP3Player' if args.mp3player else 'MODPlayer'
                menu_y=226 if args.mp3player else 188
                click(48,14);click(80,menu_y)
                wait_for(lambda:player+': UI ready' in serial.read_text() or player+': program load failed' in serial.read_text(),'player launch')
                assert 'Program: loaded '+player in serial.read_text() and player+': UI ready' in serial.read_text(),serial.read_text()
                settle();capture('modplayer-open')
                click(150,122);capture('modplayer-picker')
                click(160,180);capture('modplayer-music')
                click(160,214 if args.modplayer_browser or args.mp3player else 248)  # WOMAD sample or test tune
                song='/Music/test.mp3' if args.mp3player else '/Music/spiceos_modern.mod' if args.modplayer_browser else '/Music/second.mod'
                wait_for(lambda:player+': playlist added '+song in serial.read_text(),'add audio file to playlist',timeout=10)
                click(527,128)
                click(245,122)
                wait_for(lambda:player+': playing ' in serial.read_text(),'audio playback',timeout=30)
                settle();capture('modplayer-playing')
                audio_drag_range=None
                if args.audio_drag:
                    # Inspect only pointer delivery to pace HMP injection. HMP can
                    # otherwise flood QEMU's 64-entry device before its vCPU runs.
                    symbols=subprocess.check_output(['nm','-S',str(work/'workbench.elf')],text=True)
                    mouse_address=int(next(line.split()[0] for line in symbols.splitlines() if line.endswith(' b mouse')),16)
                    presented_address=int(next(line.split()[0] for line in symbols.splitlines() if line.endswith(' b presented_pointer')),16)
                    import struct
                    def guest_pointer():
                        path=work/'pointer.bin';path.unlink(missing_ok=True)
                        hmp(f'pmemsave {mouse_address:#x} 0x1c "{path}"')
                        wait_for(lambda:path.exists() and path.stat().st_size==28,'pointer snapshot')
                        raw=path.read_bytes();x,y=struct.unpack_from('<ii',raw)
                        return x,y,struct.unpack_from('<I',raw,20)[0]
                    def presented(x,y,state):
                        path=work/'presented.bin';path.unlink(missing_ok=True)
                        hmp(f'pmemsave {presented_address:#x} 0x10 "{path}"')
                        wait_for(lambda:path.exists() and path.stat().st_size==16,'presentation snapshot')
                        return struct.unpack_from('<iiI',path.read_bytes())==(x,y,state)
                    def delivered(x,y,state):
                        wait_for(lambda:guest_pointer()==(x,y,state),'pointer event delivery',timeout=15)
                    start=max(0,((work/'audio.wav').stat().st_size-44)//4)
                    before=capture('audio-drag-before')
                    hmp(f'mouse_move {220-cursor[0]} {80-cursor[1]}');cursor[:]=[220,80]
                    delivered(220,80,0)
                    hmp('mouse_button 1');delivered(220,80,1)
                    live_latencies=[]
                    def window_patch(frame,dx,dy=0):
                        # Include the window edge and desktop outside it: a flat
                        # interior patch can match even when movement is reversed.
                        return b''.join(frame[((y*width+94+dx)*3):((y*width+170+dx)*3)] for y in range(58+dy,102+dy))
                    original_patch=window_patch(before,0)
                    for i in range(96):
                        dx,dy=((2,0),(0,2),(-2,0),(0,-2))[(i//8)%4]
                        hmp(f'mouse_move {dx} {dy}');cursor[0]+=dx;cursor[1]+=dy;time.sleep(.005)
                        if i%8==7:
                            delivered(cursor[0],cursor[1],1)
                            presentation_started=time.monotonic()
                            def live_window_visible(prefix='audio-drag-held'):
                                live=capture(f'{prefix}-{i}')
                                if pixel(live,cursor[0]+4,cursor[1]+7)!=bytes([0x50,0xb8,0xff]):return False
                                move_x,move_y=cursor[0]-220,cursor[1]-80
                                patch=window_patch(live,move_x,move_y)
                                error=sum(abs(a-b) for a,b in zip(patch,original_patch))/len(patch)
                                if error>=12:return False  # Allow shadow/focus repaint differences.
                                if move_x or move_y:
                                    opposite=window_patch(live,-move_x,-move_y)
                                    opposite_error=sum(abs(a-b) for a,b in zip(opposite,original_patch))/len(opposite)
                                    if error>=opposite_error*.65:return False
                                return True
                            # Avoid repeated screendumps during rendering: they
                            # hold QEMU's display lock and stall the vCPU. Probe
                            # the completed frame, then inspect its pixels once.
                            wait_for(lambda:presented(cursor[0],cursor[1],1),'drag frame presentation',timeout=5)
                            live_latencies.append(time.monotonic()-presentation_started)
                            assert live_window_visible(),'Window edge did not follow pointer direction'
                    print('Visible drag update after input delivery, worst:',round(max(live_latencies)*1000),'ms')
                    hmp('mouse_move 48 36');cursor[0]+=48;cursor[1]+=36
                    hmp('mouse_button 0');delivered(268,116,0);settle()
                    wait_for(lambda:pixel(capture('audio-drag-released'),272,123)==bytes([0x50,0xb8,0xff]),'released pointer repaint',timeout=30)
                    released=capture('audio-drag-released')
                    assert sum(a!=b for a,b in zip(before,released))>10000,'Window did not move under drag load'
                    hmp(f'mouse_move {80-cursor[0]} {220-cursor[1]}');cursor[:]=[80,220]
                    delivered(80,220,0);settle()
                    wait_for(lambda:pixel(capture('audio-drag-after-release'),84,227)==bytes([0x50,0xb8,0xff]),'free pointer repaint',timeout=30)
                    after=capture('audio-drag-after-release')
                    assert sum(a!=b for a,b in zip(released,after))<6000,'Window still follows pointer after mouse-up'
                    # Restore the window for the existing button-coordinate tests.
                    hmp(f'mouse_move {268-cursor[0]} {116-cursor[1]}');cursor[:]=[268,116]
                    delivered(268,116,0)
                    hmp('mouse_button 1');delivered(268,116,1)
                    hmp('mouse_move -48 -36');cursor[:]=[220,80]
                    hmp('mouse_button 0');delivered(220,80,0);settle()
                    end=max(0,((work/'audio.wav').stat().st_size-44)//4)
                    audio_drag_range=(start,end)
                if args.mp3player and not args.audio_drag:
                    click(48,14);click(80,188)
                    wait_for(lambda:'MODPlayer: UI ready' in serial.read_text(),'second player window')
                    click(245,122)
                    wait_for(lambda:'MODPlayer: playback error' in serial.read_text(),'audio busy detection')
                    click(48,14);click(80,226)
                if args.modplayer_browser:
                    # Repeated stop/start followed by opening Web mirrors the reported crash.
                    for _ in range(2):
                        plays=serial.read_text().count(player+': playing ')
                        stops=serial.read_text().count(player+': stopped')
                        click(315,122)
                        wait_for(lambda:serial.read_text().count(player+': stopped')>stops,'stop before browser')
                        click(245,122)
                        wait_for(lambda:serial.read_text().count(player+': playing ')>plays,'restart before browser')
                    click(48,338)
                    wait_for(lambda:'Browser: rendered about:welcome' in serial.read_text(),'browser with audio playing')
                    click(335,95);hmp('sendkey end')
                    for _ in range(24):
                        hmp('sendkey backspace 20');time.sleep(.08)
                    url='http://10.0.2.2:'+str(fixtures.http)+'/chunked'
                    for ch in url:
                        hmp('sendkey '+{':':'shift-semicolon','/':'slash','.':'dot','-':'minus'}.get(ch,ch)+' 20');time.sleep(.12)
                    hmp('sendkey ret')
                    def fetched_with_audio():
                        text=serial.read_text()
                        assert 'TRAP' not in text,text
                        return 'Browser: rendered '+url in text
                    wait_for(fetched_with_audio,'browser fetch during WOMAD playback',timeout=90)
                    capture('browser-with-modplayer')
                    click(48,14);click(80,188)  # bring the player back to the front
                click(203,350)
                wait_for(lambda:player+': muted' in serial.read_text(),'volume mute',timeout=10)
                settle();capture('modplayer-muted')
                if args.mp3player and not args.audio_drag:
                    wait_for(lambda:'MP3Player: track finished' in serial.read_text(),'MP3 EOF',timeout=60)
                    plays=serial.read_text().count('MP3Player: playing ')
                    click(245,122)
                    wait_for(lambda:serial.read_text().count('MP3Player: playing ')>plays,'MP3 restart after EOF')
                click(315,122)
                wait_for(lambda:player+': stopped' in serial.read_text(),'MOD stop',timeout=10)
                settle();capture('modplayer-stopped')
                if args.mp3player and not args.audio_drag:
                    click(48,14);click(80,188);click(245,122)
                    wait_for(lambda:'MODPlayer: playing ' in serial.read_text(),'audio ownership released to MOD player')
                    click(315,122)
                    wait_for(lambda:'MODPlayer: stopped' in serial.read_text(),'second player stop')
                if args.audio_drag:
                    # Compare the same GUI with audio stopped. This separates
                    # emulator rendering cost from audio-induced input stalls.
                    import statistics
                    hmp(f'mouse_move {220-cursor[0]} {80-cursor[1]}');cursor[:]=[220,80]
                    delivered(220,80,0);settle()
                    hmp('mouse_button 1');delivered(220,80,1)
                    idle_latencies=[]
                    for i in range(96):
                        dx,dy=((2,0),(0,2),(-2,0),(0,-2))[(i//8)%4]
                        hmp(f'mouse_move {dx} {dy}');cursor[0]+=dx;cursor[1]+=dy;time.sleep(.005)
                        if i%8==7:
                            delivered(cursor[0],cursor[1],1)
                            started=time.monotonic()
                            wait_for(lambda:presented(cursor[0],cursor[1],1),'idle drag presentation',timeout=5)
                            idle_latencies.append(time.monotonic()-started)
                            assert live_window_visible('audio-idle-held'),'Idle window edge did not follow pointer'
                    hmp('mouse_button 0');delivered(220,80,0);settle()
                    playing=statistics.median(live_latencies)
                    idle=statistics.median(idle_latencies)
                    print('Median drag presentation: audio playing',round(playing*1000),'ms; stopped',round(idle*1000),'ms')
                    # Monitor probes poll every 100 ms; compare at that
                    # resolution so a 1 ms boundary does not fail the test.
                    assert round(playing*10)<=round(idle*10)+2,('Audio stalls GUI presentation',playing,idle)
                    assert playing<.75,('Window drag presentation delayed',live_latencies)
                assert 'TRAP' not in serial.read_text(),serial.read_text()
                process.terminate();process.wait(timeout=5)
                import wave,array
                with wave.open(str(work/'audio.wav'),'rb') as wav:
                    assert wav.getnchannels()==2 and wav.getsampwidth()==2 and wav.getframerate()==44100
                    pcm=array.array('h',wav.readframes(wav.getnframes()))
                assert len(pcm)>44100 and max(map(abs,pcm))>100,'Audio output was silent'
                if audio_drag_range:
                    start,end=audio_drag_range
                    assert end-start>1024,'Audio did not advance during dragging'
                    longest=run=0
                    for i in range(start*2,min(end*2,len(pcm))-1,2):
                        run=run+1 if abs(pcm[i])<=8 and abs(pcm[i+1])<=8 else 0
                        longest=max(longest,run)
                    assert longest<128,('Audio dropout while dragging',longest,'frames')
                    print('PASS: rapid window drag/release and continuous audio; longest quiet run:',longest,'frames')
                if args.mp3player:
                    first=next(i for i in range(0,len(pcm),2) if abs(pcm[i])>100)
                    tone=pcm[first:first+44100*2:2]
                    assert len(tone)==44100,'Less than one second of MP3 PCM'
                    crossings=sum(a<=0<b for a,b in zip(tone,tone[1:]))
                    assert 400<crossings<480,('MP3 pitch mismatch',crossings)
                    print('PASS: native MP3 decode, playlist, play/stop, mute and stereo PCM pitch'+('' if args.audio_drag else '; exclusive audio ownership'))
                else:print('PASS: separate MODPlayer, playlist file picker, play/stop, mute and 44.1 kHz stereo AC97 audio')
                if args.modplayer_browser:print('PASS: repeated WOMAD playback and native browser fetch run together without traps')
                print('Evidence: '+str(work));return
            if args.keyboard:
                import sys
                sys.dont_write_bytecode=True
                from install_workbench import load_directory, SECTOR
                click(410,455)
                click(140,228)
                capture('keyboard-settings-us')
                click(440,183)  # Swedish
                selected=capture('keyboard-settings-se')
                image,_,_,_,entries=load_directory(disk)
                saved=[entry for entry in entries if entry['name'].startswith('ENVARC/sys/keymap-') and entry['name'].endswith('.prefs')]
                assert len(saved)==1, 'Per-user keyboard preference was not saved'
                entry=saved[0]
                assert image[entry['start']*SECTOR:entry['start']*SECTOR+entry['size']]==b'layout=se\n', 'Wrong persisted layout'
                click(330,270)
                for key_name in ['bracket_left','apostrophe','semicolon','spc','shift-bracket_left','shift-apostrophe','shift-semicolon','spc','alt_r-2','shift-dot','shift-7','spc','equal','e','spc','bracket_right','u']:
                    hmp('sendkey '+key_name+' 30')
                    time.sleep(.2)
                settle()
                typed=capture('keyboard-swedish-text')
                assert typed!=selected, 'Swedish typing did not update the test field'
                # Restart on the same disposable disk to verify preference loading.
                process.terminate();process.wait(timeout=5)
                serial.unlink()  # wait for the new boot, not the previous frame marker
                process=subprocess.Popen(command,stdin=subprocess.PIPE,stdout=log,stderr=log,text=True)
                cursor[:]=[320,240]
                wait_for(booted,'reboot with saved keymap')
                click(48,338)
                wait_for(lambda:'Browser: rendered about:welcome' in serial.read_text(),'browser after reboot')
                click(335,99);hmp('sendkey end');time.sleep(.2)
                for _ in range(40):
                    hmp('sendkey backspace 20');time.sleep(.08)
                for key_name in ['a','b','o','u','t','shift-dot','h','e','l','p']:
                    hmp('sendkey '+key_name+' 30');time.sleep(.2)
                hmp('sendkey ret')
                wait_for(lambda:'Browser: rendered about:help' in serial.read_text(),'Swedish colon mapping after reboot')
                settle();capture('keyboard-persisted-browser')
                assert 'TRAP' not in serial.read_text() and 'assertion' not in serial.read_text(),serial.read_text()
                print('PASS: Swedish Preferences, Unicode/AltGr typing, per-user save and mapping after reboot')
                if args.output:print('Evidence: '+str(work))
                return
            if args.browser:
                click(48, 338)  # Web desktop icon
                wait_for(lambda: 'Browser: rendered about:welcome' in serial.read_text(), 'browser welcome page')
                settle()  # parser completion can precede the next display flush
                wait_for(lambda: pixel(capture('browser-welcome'),450,95)==bytes([255,255,255]), 'browser window paint',timeout=40)
                welcome=capture('browser-welcome')
                assert pixel(welcome, 300, 180) != pixel(initial, 300, 180), 'Browser page did not repaint'

                def navigate(url, pause=True):
                    click(335, 95)
                    hmp('sendkey end')
                    time.sleep(.2)
                    for _ in range(60):
                        hmp('sendkey backspace 20')
                        time.sleep(.08)
                    for character in url:
                        key = ('shift-'+character.lower()) if 'A'<=character<='Z' else {':': 'shift-semicolon', '/': 'slash', '.': 'dot', '-': 'minus'}.get(character, character)
                        hmp('sendkey ' + key + ' 20')
                        time.sleep(.12)
                    hmp('sendkey ret')
                    if pause:
                        settle()

                if args.browser_demo:
                    click(160, 280)  # Try the JavaScript demo on the welcome page
                    wait_for(lambda: 'Browser: rendered about:javascript' in serial.read_text(), 'demo page rendered')
                    assert 'Apricote JavaScript demo run 1' in serial.read_text(), 'Demo script did not run'
                    before = capture('browser-javascript')
                    assert before.count(bytes.fromhex('c1e9d5')) > 500, 'Script did not paint the result'
                    button = [(i // 3 % width, i // 3 // width) for i in range(0, len(before), 3)
                              if before[i:i+3] == bytes.fromhex('1a67a8')]
                    assert button, 'Run again link did not paint'
                    click(min(x for x, _ in button) + 42,
                          (min(y for _, y in button) + max(y for _, y in button)) // 2)
                    wait_for(lambda: 'Apricote JavaScript demo run 2' in serial.read_text(), 'JavaScript click handler')
                    wait_for(lambda: capture('browser-javascript-result').count(bytes.fromhex('f6daa2')) > 500,
                             'JavaScript DOM repaint')
                    click(218, 95)  # Plain view
                    wait_for(lambda: capture('browser-plain-view').count(bytes.fromhex('f6daa2')) == 0,
                             'author styles disabled')
                    click(218, 95)
                    wait_for(lambda: capture('browser-styles-restored').count(bytes.fromhex('f6daa2')) > 500,
                             'author styles restored without losing the script result')
                    assert 'TRAP' not in serial.read_text(), serial.read_text()
                    print('PASS: Workbench browser, offline JavaScript, interactive DOM repaint and Plain view')
                    if args.output:
                        print('Evidence: ' + str(work))
                    return

                if args.browser_live_url:
                    assert not fixtures, 'Use the live probe separately from test roots'
                    if args.browser_live_plain:
                        before_plain=serial.read_text().count('Browser: rendered about:welcome')
                        click(218,95)
                        wait_for(lambda: serial.read_text().count('Browser: rendered about:welcome')>before_plain,
                                 'plain view enabled before navigation')
                    before=serial.read_text().count(' with NetSurf Hubbub')
                    navigate(args.browser_live_url)
                    wait_for(lambda: serial.read_text().count(' with NetSurf Hubbub')>before or 'Browser: fetch failed:' in serial.read_text(), 'live page response',timeout=args.browser_live_timeout)
                    if args.browser_live_tls_only:
                        assert 'Browser: verified HTTPS connection to ' in serial.read_text(),serial.read_text()
                    else:
                        assert 'Browser: fetch failed:' not in serial.read_text(), serial.read_text()
                    if args.browser_live_complete or args.browser_live_images or args.browser_live_plain:
                        wait_for(lambda: 'Browser: image loading complete' in serial.read_text().split('Browser: fetching '+args.browser_live_url,1)[-1], 'live image loading',timeout=240)
                    if args.browser_live_images:
                        assert 'Browser: displayed image ' in serial.read_text(),serial.read_text()
                        if 'spictera.com' in args.browser_live_url:
                            assert any('Browser: displayed image ' in line and '.jpg' in line for line in serial.read_text().splitlines()), 'Spictera JPEG photos did not load'
                            assert 'Browser: image failed ' not in serial.read_text(),serial.read_text()
                    time.sleep(args.browser_live_settle)  # completion logging can precede the next framebuffer flush
                    live=capture('browser-live-plain' if args.browser_live_plain else 'browser-live')
                    assert args.browser_live_tls_only or any(live[(y*width+90)*3:(y*width+575)*3] != welcome[(y*width+90)*3:(y*width+575)*3] for y in range(130,365)), 'Fetched page did not repaint the content area'
                    if args.browser_live_plain:
                        page_log=serial.read_text().split('Browser: fetching '+args.browser_live_url,1)[-1]
                        assert 'Browser: fetching JavaScript ' not in page_log, 'Plain view fetched a script'
                        assert 'Browser: fetching stylesheet ' not in page_log, 'Plain view fetched author CSS'
                    assert 'TRAP' not in serial.read_text() and 'assertion' not in serial.read_text(), serial.read_text()
                    print(('PASS: verified live TLS ' if args.browser_live_tls_only else 'PASS: live network page ')+args.browser_live_url)
                    if args.output:
                        print('Evidence: '+str(work))
                    return
                if args.browser_engine:
                    origin='http://10.0.2.2:'+str(fixtures.http)
                    engine_path='/deep-render' if args.browser_stack else '/render-engine'
                    navigate(origin+engine_path)
                    wait_for(lambda:'Browser: rendered '+origin+engine_path+' with NetSurf' in serial.read_text() or 'TRAP' in serial.read_text(),'native grid and web-font render',timeout=150)
                    assert 'TRAP' not in serial.read_text(),serial.read_text()
                    assert 'Browser: fetching web font '+origin+'/must-not-fetch.eot' not in serial.read_text(),serial.read_text()
                    assert 'Browser: web font failed '+origin+'/bad-cmap-font.ttf' in serial.read_text(),serial.read_text()
                    assert 'Browser: web font failed '+origin+'/bad-font' in serial.read_text(),serial.read_text()
                    assert 'Browser: loaded web font '+origin+'/web-font.woff2' in serial.read_text(),serial.read_text()
                    assert 'native script fixture passed inline,external,last' in serial.read_text(),serial.read_text()
                    assert 'JavaScript exception' not in serial.read_text(),serial.read_text()
                    settle();pixels=capture('browser-native-engine')
                    def bounds(color):
                        points=[(i//3%width,i//3//width) for i in range(0,len(pixels),3) if pixels[i:i+3]==bytes(color)]
                        assert points,('Missing native rendering color',color)
                        return min(x for x,y in points),min(y for x,y in points),max(x for x,y in points),max(y for x,y in points),len(points)
                    red,blue,green=bounds((192,16,32)),bounds((32,48,192)),bounds((32,128,48))
                    assert red[2]-red[0]+1==100 and blue[2]-blue[0]+1==210,(red,blue)
                    assert blue[0]-red[0]==110 and blue[1]==red[1],(red,blue)
                    assert green[2]-green[0]+1==320 and green[1]-red[1]==50,(red,green)
                    before,after=bounds((119,51,153)),bounds((128,64,32))
                    assert before[2]-before[0]+1==30 and after[2]-after[0]+1==60,(before,after)
                    text=bounds((17,34,68));assert text[4]>80,text
                    probe=bounds((238,221,17));assert 110<=probe[2]-probe[0]+1<=114 and probe[3]-probe[1]+1==36,probe
                    assert bounds((106,43,124))[4]>40,'Arabic shaping did not paint glyphs'
                    assert bounds((37,123,73))[4]>40,'Mixed direction fallback text did not paint glyphs'
                    marker=bounds((26,123,206));assert marker[2]-marker[0]+1==8 and marker[3]-marker[1]+1==8,marker
                    rendered_before=serial.read_text().count('Browser: rendered '+origin+engine_path+' with NetSurf')
                    click(marker[0]+3,marker[1]+3)
                    wait_for(lambda:'native click timer passed' in serial.read_text() or 'TRAP' in serial.read_text(),'JavaScript click/timer callback')
                    wait_for(lambda:serial.read_text().count('Browser: rendered '+origin+engine_path+' with NetSurf')>rendered_before or 'TRAP' in serial.read_text(),'script mutation repaint',timeout=150)
                    assert 'TRAP' not in serial.read_text(),serial.read_text()
                    move(580,370);settle()
                    pixels=capture('browser-javascript-repaint');assert bounds((206,123,26))[4]==64,'Timer mutation did not change the painted DOM'
                    font_loads=serial.read_text().count('Browser: loaded web font '+origin+'/web-font.woff2')
                    navigate('about:help');wait_for(lambda:'Browser: rendered about:help' in serial.read_text(),'leave native font page')
                    navigate(origin+engine_path)
                    wait_for(lambda:serial.read_text().count('Browser: loaded web font '+origin+'/web-font.woff2')>font_loads,'native font reload',timeout=150)
                    wait_for(lambda:serial.read_text().count('Browser: rendered '+origin+engine_path+' with NetSurf')>=rendered_before+2,'native grid reload')
                    assert 'TRAP' not in serial.read_text() and 'assertion' not in serial.read_text(),serial.read_text()
                    print('PASS: named grid areas, generated content, WOFF2, Arabic/mixed text, JavaScript click/timer repaint and reload')
                    if args.output:print('Evidence: '+str(work))
                    return
                if args.browser_css:
                    origin='http://10.0.2.2:'+str(fixtures.http)
                    navigate(origin+'/style-page')
                    wait_for(lambda: 'Browser: rendered '+origin+'/style-page with NetSurf' in serial.read_text(), 'CSS page rendering',timeout=100)
                    wait_for(lambda: 'Browser: displayed image /test.png' in serial.read_text(), 'CSS-sized image',timeout=60)
                    settle();pixels=capture('browser-css')
                    locations=[(i//3%width,i//3//width) for i in range(0,len(pixels),3) if pixels[i:i+3]==bytes([202,18,52])]
                    assert len(locations)>4000, 'External/imported CSS did not paint both tiles'
                    assert max(x for x,y in locations)-min(x for x,y in locations)>140, 'Flex items did not form a row'
                    assert max(x for x,y in locations)-min(x for x,y in locations)==147, 'Whitespace created an extra anonymous flex item or changed the 8px gap'
                    assert max(y for x,y in locations)-min(y for x,y in locations)<45, 'Flex items stacked vertically'
                    assert pixels.count(bytes([18,69,120]))>1000, 'Styled block background missing'
                    assert pixels.count(bytes([119,51,153]))>=1500, 'Inline flex item did not stretch across its column'
                    assert pixels.count(bytes([255,0,255]))==0, 'Media query did not hide desktop content'
                    assert 'Browser: fetching stylesheet '+origin+'/styles/colors.css' in serial.read_text(), 'Relative import used the wrong stylesheet base URL'
                    secure='https://10.0.2.2:'+str(fixtures.good)+'/style-page'
                    navigate(secure)
                    wait_for(lambda: 'Browser: rendered '+secure+' with NetSurf' in serial.read_text(), 'verified HTTPS styles and imports',timeout=100)
                    assert 'Browser: verified HTTPS connection to 10.0.2.2' in serial.read_text(),serial.read_text()
                    capture('browser-css-https')
                    navigate('about:help')
                    wait_for(lambda: 'Browser: rendered about:help' in serial.read_text(), 'navigation away from styled DOM')
                    navigate(origin+'/style-page')
                    wait_for(lambda: serial.read_text().count('Browser: rendered '+origin+'/style-page')>=2, 'CSS reload')
                    assert 'TRAP' not in serial.read_text() and 'assertion' not in serial.read_text(),serial.read_text()
                    print('PASS: CSS MIME, redirect-relative imports, cascade, backgrounds, flex rows, media hiding, image sizing and navigation/reload')
                    if args.output:print('Evidence: '+str(work))
                    return
                if args.browser_images:
                    origin='http://10.0.2.2:'+str(fixtures.http)
                    navigate(origin+'/images')
                    wait_for(lambda: 'Browser: rendered '+origin+'/images' in serial.read_text(), 'image page HTML')
                    wait_for(lambda: serial.read_text().count('Browser: displayed image ')>=5, 'PNG, JPEG and lazy responsive images',timeout=100)
                    wait_for(lambda: 'Browser: image loading complete' in serial.read_text().split('Browser: rendered '+origin+'/images')[-1], 'corrupt image fallback completes')
                    assert serial.read_text().count('Browser: displayed image ')==5,serial.read_text()
                    assert 'Browser: image failed /image-bad' in serial.read_text().splitlines(),serial.read_text()
                    settle();pixels=capture('browser-images')
                    assert sum(pixels[i:i+3]==bytes([255,0,0]) for i in range(0,len(pixels),3))>=500, 'PNG red pixels were not painted'
                    assert sum(pixels[i:i+3]==bytes([0,255,0]) for i in range(0,len(pixels),3))>=500, 'PNG green pixels were not painted'
                    move(115,175);before_scroll=capture('browser-images-before-scroll')
                    hmp('mouse_move 0 0 3');settle();after_scroll=capture('browser-images-scrolled')
                    assert any(before_scroll[(y*width+90)*3:(y*width+300)*3]!=after_scroll[(y*width+90)*3:(y*width+300)*3] for y in range(130,153)), 'Wheel over an image did not scroll the page'
                    navigate('about:help')
                    wait_for(lambda: 'Browser: rendered about:help' in serial.read_text(), 'navigation releases image resources')
                    navigate(origin+'/images')
                    wait_for(lambda: serial.read_text().count('Browser: displayed image ')>=10, 'image reload after navigation',timeout=100)
                    wait_for(lambda: serial.read_text().splitlines().count('Browser: image failed /image-bad')==2, 'corrupt-image fallback after reload')
                    settle();capture('browser-images-reloaded')
                    assert 'TRAP' not in serial.read_text() and 'assertion' not in serial.read_text(),serial.read_text()
                    print('PASS: PNG, baseline/progressive JPEG, lazy srcset/fallback, relative image URLs, corrupt-image fallback and navigation/reload')
                    if args.output:print('Evidence: '+str(work))
                    return
                # Simultaneous letter presses reproduce fast typing with key rollover.
                click(335,95)
                hmp('sendkey end');time.sleep(.2)
                for _ in range(60):
                    hmp('sendkey backspace 20');time.sleep(.08)
                for chord in ['a-b','o-u','t','shift-semicolon','h-e-l-p']:
                    hmp('sendkey '+chord+' 40');time.sleep(.2)
                hmp('sendkey ret')
                wait_for(lambda: 'Browser: rendered about:help' in serial.read_text(), 'overlapping key presses preserve every character')
                print('PASS: overlapping letter keys navigate to the exact typed URL')
                wait_for(lambda: 'Browser: rendered about:help' in serial.read_text(), 'address field Enter navigation')
                help_page = capture('browser-help')
                assert help_page != welcome, 'Help page did not change'
                click(91, 95)  # Back
                settle()
                assert serial.read_text().count('Browser: rendered about:welcome') >= 2, 'Back failed'
                click(123, 95)  # Forward
                settle()
                assert serial.read_text().count('Browser: rendered about:help') >= 2, 'Forward failed'
                click(166, 95)  # Reload
                settle()
                assert serial.read_text().count('Browser: rendered about:help') >= 3, 'Reload failed'
                navigate('file:/example.html')
                wait_for(lambda: 'Browser: rendered file:/example.html' in serial.read_text(), 'SpiceFS local HTML')
                local = capture('browser-local')
                assert local != help_page, 'Local page did not repaint'
                click(150, 379)  # relative link
                wait_for(lambda: serial.read_text().count('Browser: rendered file:/example.html') >= 2, 'relative link')
                click(150, 329)  # help link
                wait_for(lambda: serial.read_text().count('Browser: rendered about:help') >= 4, 'help link')
                capture('browser-link')
                navigate('ftp://example.com')
                rejected = capture('browser-unsupported')
                assert rejected != local, 'Unsupported scheme has no visible status'
                # Check actual pressed feedback before releasing the Go arrow.
                move(600, 99)
                normal_button = capture('browser-go-normal')
                hmp('mouse_button 1')
                settle()
                pressed_button = capture('browser-go-pressed')
                assert pixel(pressed_button, 590, 93) != pixel(normal_button, 590, 93), 'Go icon has no pressed feedback'
                hmp('mouse_button 0')
                settle()
                if fixtures:
                    origin='http://10.0.2.2:'+str(fixtures.http)
                    navigate(origin+'/redirect')
                    wait_for(lambda: 'Browser: rendered '+origin+'/chunked' in serial.read_text(), 'HTTP redirect and chunk decoding')
                    # Resource completion precedes LVGL presentation. Locate
                    # this fixture's one blue link in the completed page.
                    link=[]
                    def network_link_painted():
                        page=capture('browser-http')
                        link[:]=[(x,y) for y in range(130,min(height-80,400))
                                 for x in range(90,width-32)
                                 if pixel(page,x,y)==bytes.fromhex('1659b6')]
                        return bool(link)
                    wait_for(network_link_painted,'relative HTTP link paint')
                    click((min(x for x,y in link)+max(x for x,y in link))//2,
                          (min(y for x,y in link)+max(y for x,y in link))//2)
                    wait_for(lambda: 'Browser: rendered '+origin+'/next' in serial.read_text(), 'relative HTTP link')
                    for suffix in ['/gzip','/gzip-chunked']:
                        navigate(origin+suffix)
                        wait_for(lambda: 'Browser: rendered '+origin+suffix+' with NetSurf' in serial.read_text(), 'gzip HTTP '+suffix)
                        settle()
                        capture('browser'+suffix.replace('/','-'))
                    before=serial.read_text().count('Browser: fetch failed: Invalid, truncated or corrupt gzip')
                    navigate(origin+'/gzip-bad')
                    wait_for(lambda: serial.read_text().count('Browser: fetch failed: Invalid, truncated or corrupt gzip')>before, 'corrupt gzip rejection')
                    if not args.browser_network_smoke:
                        navigate(origin+'/gzip-large')
                        wait_for(lambda: 'Browser: rendered '+origin+'/gzip-large with NetSurf' in serial.read_text(), 'large gzip page')
                    secure='https://10.0.2.2:'+str(fixtures.good)+'/'
                    navigate(secure)
                    wait_for(lambda: 'Browser: rendered '+secure in serial.read_text(), 'verified HTTPS page')
                    capture('browser-https')
                    for name,port in [('wrong',fixtures.wrong),('expired',fixtures.expired)]:
                        before=serial.read_text().count('Browser: fetch failed: TLS')
                        navigate('https://10.0.2.2:'+str(port)+'/')
                        wait_for(lambda: serial.read_text().count('Browser: fetch failed: TLS')>before, name+' certificate rejection')
                    if not args.browser_network_smoke:
                        navigate(origin+'/large')
                        wait_for(lambda: 'Browser: rendered '+origin+'/large with NetSurf' in serial.read_text(), 'large uncompressed page')
                    navigate(origin+'/slow',pause=False)
                    wait_for(lambda: 'Browser: fetching '+origin+'/slow' in serial.read_text(), 'slow HTTP request started')
                    # The window must still close while the worker waits for a response.
                    click(609,62)
                    hidden=capture('browser-loading-hidden')
                    assert pixel(hidden,300,140)!=pixel(local,300,140), 'Browser GUI froze during fetch'
                    click(48,338)
                    wait_for(lambda: 'Browser: rendered '+origin+'/slow' in serial.read_text(), 'slow response completion')
                    capture('browser-http-complete')
                    if args.browser_network_smoke:
                        print('PASS: local HTTP redirects/chunking, gzip integrity, relative links, HTTPS verification and navigation')
                    else:
                        print('PASS: HTTP redirects/chunking, gzip decoding/integrity and growing page buffers, relative links, HTTPS verification and responsive UI')
                text = serial.read_text()
                assert 'Browser: unsupported URL rejected' in text, 'Unsupported URL was not rejected'
                assert 'TRAP' not in text and 'assertion' not in text, text
                print('PASS: browser welcome, address entry, history, reload, local HTML, unsupported URL status')
                if args.output:
                    print('Evidence: ' + str(work))
                return
            click(495, 223)  # close Notes
            closed = capture('notes-closed')
            assert pixel(initial, 200, 280) != pixel(closed, 200, 280), 'Notes did not close'
            click(250, 180)  # docs on the supplied repository disk image
            directory = capture('directory')
            assert directory != closed, 'Directory navigation did not repaint'
            click(410, 455)  # preferences dock item
            appearance = capture('preferences')
            assert pixel(appearance, 220, 310) != pixel(directory, 220, 310), 'Preferences did not open'
            click(470, 161)  # Forest appearance
            themed = capture('theme')
            assert pixel(themed, 620, 200) != pixel(appearance, 620, 200), 'Appearance did not apply'
            click(140, 174)  # Windows preference panel
            windows = capture('window-settings')
            assert windows != themed, 'Preferences panel did not change'
            # Move Preferences by its title bar, then resize its lower right handle.
            move(280, 86)
            hmp('mouse_button 1')
            time.sleep(.3)
            move(300, 106)
            hmp('mouse_button 0')
            settle()
            moved = capture('window-moved')
            assert pixel(moved, 85, 95) != pixel(windows, 85, 95), 'Window drag failed'
            move(578, 410)
            hmp('mouse_button 1')
            time.sleep(.3)
            move(600, 420)
            hmp('mouse_button 0')
            settle()
            resized = capture('window-resized')
            assert resized != moved, 'Window resize did not repaint'
            click(598, 106)  # close moved/resized preferences
            click(410, 455)  # restore it, then maximize and restore
            click(572, 106)
            maximized = capture('window-maximized')
            assert pixel(maximized, 620, 200) != pixel(resized, 620, 200), 'Maximize failed'
            click(598, 42)
            restored = capture('window-restored')
            assert pixel(restored, 620, 200) == pixel(resized, 620, 200), 'Restore failed'
            click(598, 106)
            click(295, 455)  # reopen Notes
            click(230, 285)  # focus textarea
            hmp('sendkey a')
            settle()
            typed = capture('keyboard')
            hmp('sendkey shift-b')
            settle()
            assert capture('keyboard-more') != typed, 'Keyboard did not update Notes'
            log_text = serial.read_text()
            assert 'LVGL assertion' not in log_text and 'TRAP' not in log_text, log_text
            print('PASS: boot, framebuffer, close/reopen, directory navigation, preferences, theme, drag, resize, keyboard')
            if args.output:
                print('Evidence: ' + str(work))
        except Exception:
            if args.latency_profile and process.poll() is None and 'hmp' in locals():
                from latency_probe import capture as capture_latency
                capture_latency(work,ROOT/'kernel.elf',hmp,wait_for)
            if process.poll() is None and 'capture' in locals():
                capture('test-failed')
                if args.modplayer:
                    import struct
                    symbols=subprocess.check_output(['nm','-an',str(ROOT/'workbench.elf')],text=True)
                    address=int(next(line.split()[0] for line in symbols.splitlines() if line.split()[-1:]==['mouse']),16)
                    target=work/'failed-pointer.bin';hmp(f'pmemsave {address:#x} 28 "{target}"')
                    wait_for(lambda:target.exists() and target.stat().st_size==28,'failed pointer dump')
                hmp('cpu 0');hmp('info registers');hmp('cpu 1');hmp('info registers');time.sleep(.5)
            raise
        finally:
            if frontend_input:frontend_input.close()
            if process.poll() is None:
                process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
            if fixtures:
                fixtures.close()
                fixtures = None
    if fixtures:
        fixtures.close()
    temporary.cleanup()


if __name__ == '__main__':
    main()
