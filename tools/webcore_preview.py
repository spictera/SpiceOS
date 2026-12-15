"""Exercise the SpiceNet preview in a 640x480 Workbench guest via the QEMU monitor."""

import time


def verify_preview(process, work, serial, deadline):
    def command(text, delay=.2):
        process.stdin.write((text + '\n').encode())
        process.stdin.flush()
        time.sleep(delay)

    def wait_for(marker, count=1):
        while time.monotonic() < deadline and process.poll() is None:
            log = serial.read_text(errors='replace')
            if 'TRAP ' in log or 'FAILED' in log:
                raise AssertionError(log)
            if log.count(marker) >= count:
                return
            time.sleep(.2)
        raise AssertionError(f'Waiting for {marker} failed\n{serial.read_text(errors="replace")}')

    def click(dx, dy):
        command(f'mouse_move {dx} {dy}', 2)
        command('mouse_button 1', .25)
        command('mouse_button 0', 2)

    click(554 - 320, 432 - 240)
    wait_for('Browser: rendered about:welcome')
    click(335 - 554, 95 - 432)
    command('sendkey end')
    for _ in 'about:welcome':
        command('sendkey backspace 20', .12)
    for char in 'about:webkit':
        key = 'shift-semicolon' if char == ':' else char
        command(f'sendkey {key} 20', .15)
    command('sendkey ret', 2)
    target = work / 'webcore.ppm'
    displayed = 'Browser: displayed WebCore Cairo frame'
    wait_for(displayed)
    command(f'screendump "{target}"', 1)
    header, size, maximum, rgb = target.read_bytes().split(b'\n', 3)
    if (header, size, maximum, len(rgb)) != (b'P6', b'640 480', b'255', 640 * 480 * 3):
        raise AssertionError('Unexpected QEMU screenshot format')

    # Locate the blue 50%-width block, then check the chart relative to it.
    start = rgb.find(bytes.fromhex('2468ac') * 160)
    if start < 0 or start % 3:
        raise AssertionError('WebCore header missing from Workbench screenshot')
    # Light glyph pixels must appear inside the header, away from its edges.
    ink = sum(min(rgb[i:i + 3]) > 200 for y in range(4, 28) for x in range(20, 140)
              for i in [start + (640 * y + x) * 3])
    if ink < 40:
        raise AssertionError('No visible WebCore label in the blue header')
    for x, y, color in [(4, 60, '102845'), (28, 140, '40cdb5'), (248, 80, 'ffc85c')]:
        offset = start + (y * 640 + x) * 3
        if rgb[offset:offset + 3] != bytes.fromhex(color):
            raise AssertionError(f'WebCore preview pixel mismatch at {x + 12},{y}')
    click(168 - 335, 101 - 95)  # Reload
    wait_for(displayed, 2)
    click(94 - 168, 0)  # Back to the regular browser engine
    wait_for('Browser: rendered about:welcome', 2)
    click(126 - 94, 0)  # Forward to the saved frame
    wait_for(displayed, 3)
    print('PASS: SpiceNet displayed the WebCore frame in Workbench')
