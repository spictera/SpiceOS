"""Check menu rendering and burst input without changing the persistent disk."""
import time

def exercise(work, width, height, hmp, capture, cursor, wait_for, serial):
    def healthy():
        text = serial.read_text()
        assert 'TRAP ' not in text and 'LVGL assertion' not in text, text
        return True
    def move(x, y):
        hmp(f'mouse_move {x-cursor[0]} {y-cursor[1]}')
        cursor[:] = [x, y]
    def edge(state, delay=.08):
        hmp(f'mouse_button {state}')
        time.sleep(delay)
    def click(hold=.08):
        move(48, 14); edge(1, hold); edge(0); healthy()
    def patch(frame):
        return b''.join(frame[(y*width+8)*3:(y*width+88)*3] for y in range(34, 200))
    move(48, 14); time.sleep(.3)
    baseline = patch(capture('menu-baseline'))
    for hold in [.005, .03, .08, .25, .8, .005, .08, .25]:
        click(hold)
        wait_for(lambda: healthy() and sum(a!=b for a,b in zip(baseline,patch(capture('menu-open'))))>10000,
                 'Workbench menu appeared', timeout=20)
        click(hold)
        wait_for(lambda: healthy() and patch(capture('menu-closed'))==baseline,
                 'Workbench menu closed', timeout=20)
    # Release after dragging away from the button, then regain a known state.
    move(48,14);edge(1);move(width-30,height-80);edge(0)
    edge(1);edge(0)
    wait_for(lambda: healthy() and patch(capture('menu-drag-away'))==baseline,
             'menu after drag-away release', timeout=20)
    move(48,14)
    for i in range(128):
        move(50 if i%2==0 else 48,14);time.sleep(.002)
    healthy()
    # Each press/release edge remains meaningful even amid motion IRQs.
    for round in range(32):
        for x,y in [(width-30,height-80),(30,height-80),(width-30,40),(48,14)]:
            move(x,y);time.sleep(.002)
        edge(1);edge(0)
        healthy()
    time.sleep(2)
    healthy();capture('menu-after-burst')
    # Finish with a known visible menu, proving callbacks still run.
    move(width-30,height-80);edge(1);edge(0);time.sleep(.5)
    click()
    wait_for(lambda: healthy() and sum(a!=b for a,b in zip(baseline,patch(capture('menu-final-open'))))>10000,
             'Workbench menu after input burst', timeout=20)
    previous=serial.read_text().count('Input debug:')
    hmp('sendkey f12 30')
    wait_for(lambda: healthy() and serial.read_text().count('Input debug:')>previous,
             'F12 input diagnostic', timeout=20)
