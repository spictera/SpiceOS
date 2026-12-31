"""Exercise the SpiceNet preview in a 640x480 Workbench guest via the QEMU monitor."""

import time
import threading


def check_parallel_sharing(trace, expected):
    # Ready prefetches bypass the reply queue. Count the decoded fixture
    # bodies so every byte must be shared under either scheduling order.
    profiles = [line for line in trace.splitlines()
                if line.startswith('WebCore profile ') and 'shared_bytes=' in line]
    if profiles:
        shared = sum(int(line.split('shared_bytes=')[1].split()[0]) for line in profiles)
        if not expected or shared != expected:
            raise AssertionError(f'WebCore shared {shared} of {expected} parallel response bytes')


def check_live_frame(path):
    # Inspect the content area in the 640x480 guest, excluding the chrome
    # and scrollbar. A successful paint marker alone can cover a blank page.
    pixels = path.read_bytes().split(b'\n', 3)[-1]
    if len(pixels) != 640 * 480 * 3:
        raise AssertionError(f'Unexpected screenshot dimensions in {path}')
    first = (150 * 640 + 100) * 3
    solid_row = pixels[first:first + 3] * 480
    if all(pixels[(y * 640 + 100) * 3:(y * 640 + 580) * 3] == solid_row for y in range(150, 360)):
        raise AssertionError(f'Live viewport is a single solid color in {path}')


def verify_preview(process, work, serial, deadline, *, standalone=False, builtin=False, installed=False, frontend=None, parallel_only=False, layout_profile=False, image_formats=False, early_frame=False, live_host=None, rejected_script=False, idle_elf=None):
    cursor = [320, 240]

    def command(text, delay=.2):
        if frontend and text.startswith('mouse_'):
            frontend.command(text)
            time.sleep(delay)
            return
        process.stdin.write((text + '\n').encode())
        process.stdin.flush()
        time.sleep(delay)

    def wait_for(marker, count=1):
        while time.monotonic() < deadline and process.poll() is None:
            log = serial.read_text(errors='replace')
            if 'TRAP ' in log or 'FAILED' in log or 'newlib check failed:' in log:
                raise AssertionError(log)
            if log.splitlines().count(marker) >= count or (marker.endswith('about:welcome') and log.count(marker) >= count):
                return
            time.sleep(.2)
        raise AssertionError(f'Waiting for {marker} failed\n{serial.read_text(errors="replace")}')

    def check_idle(phase):
        # The Workbench image is fixed-address. Sample existing diagnostics
        # without touching LVGL or waking the guest through a test callback.
        import subprocess
        symbols = subprocess.check_output(['nm', '-an', str(idle_elf)], text=True)
        addresses = {}
        for line in symbols.splitlines():
            fields = line.split()
            if len(fields) == 3 and fields[2] in ('presented_pointer', 'wb_input_diagnostics'):
                addresses[fields[2]] = int(fields[0], 16)
        if len(addresses) != 2:
            raise AssertionError(f'Missing Workbench diagnostics in {idle_elf}')

        def read(name, offset, sample):
            path = work / f'{phase}-{name}-{sample}.bin'
            command(f'pmemsave {addresses[name] + offset:#x} 4 "{path}"', .05)
            until = min(deadline, time.monotonic() + 5)
            while process.poll() is None and time.monotonic() < until:
                if path.exists() and path.stat().st_size == 4:
                    return int.from_bytes(path.read_bytes(), 'little')
                time.sleep(.05)
            raise AssertionError(f'No {phase} sample for {name}')

        def sample(label):
            # presented_pointer is {x, y, state, serial}, all 32-bit.
            return read('presented_pointer', 12, label), read('wb_input_diagnostics', 0, label)

        before = sample('start')
        time.sleep(6)
        after = sample('end')
        frames, polls = ((b - a) % (1 << 32) for a, b in zip(before, after))
        if not before[0] or frames or polls < 2:
            raise AssertionError(f'{phase} idle check failed: {frames} frames, {polls} UI polls')
        print(f'PASS: {phase} idle for 6 s, {polls} UI polls, no display frames', flush=True)

    def move(x, y):
        command(f'mouse_move {x - cursor[0]} {y - cursor[1]}', 1)
        cursor[:] = [x, y]

    def click(dx, dy):
        move(cursor[0] + dx, cursor[1] + dy)
        command('mouse_button 1', .25)
        command('mouse_button 0', 2)

    def navigate(previous, url):
        move(335, 95)
        command('mouse_button 1', .25)
        command('mouse_button 0', .25)
        # A click can leave the caret mid-URL until LVGL processes focus.
        # Repeat End after its key-up so Backspace also clears the suffix.
        command('sendkey end 40', .35)
        command('sendkey end 40', .35)
        for _ in previous:
            command('sendkey backspace 20', .12)
        for char in url:
            key = {':': 'shift-semicolon', '/': 'slash', '.': 'dot', '-': 'minus'}.get(char, char)
            command(f'sendkey {key} 20', .15)
        command('sendkey ret', 2)

    from webcore_http_fixture import serve

    if standalone:
        wait_for('Workbench: directory /')
        if idle_elf:
            wait_for('networking.service: DHCP address acquired')
            time.sleep(3)  # Allow the 2 s network indicator update to reach the display.
            check_idle('desktop')
        else:
            time.sleep(2)
    if standalone and not builtin:
        if installed:
            # Standard Workbench starts the browser on demand from the dock.
            if 'Workbench: opening SpiceNet' in serial.read_text(errors='replace'):
                raise AssertionError('SpiceNet launched before desktop input')
            click(554 - cursor[0], 432 - cursor[1])
        wait_for('Workbench: opening SpiceNet')
        wait_for('Browser: rendered about:welcome with native LVGL controls')
        first_frame = 'launched' if installed else 'autostart'
        command(f'screendump "{work}/{first_frame}.ppm"', 1)
        if frontend:
            # Close and reopen with one desktop click during renderer startup.
            click(91 - cursor[0], 62 - cursor[1])
            command(f'screendump "{work}/desktop.ppm"', 1)
            click(48 - cursor[0], 330 - cursor[1])
            wait_for('Workbench: opening SpiceNet', 2)
            command(f'screendump "{work}/opened.ppm"', 1)
            click(91 - cursor[0], 62 - cursor[1])
            click(554 - cursor[0], 432 - cursor[1])
            wait_for('Workbench: opening SpiceNet', 3)
    else:
        click(554 - 320, 432 - 240)
        wait_for('Browser: rendered about:welcome')
    if builtin:
        # The standard desktop has no renderer startup delay. Wait for
        # networking and the welcome page before entering the fixture URL.
        wait_for('networking.service: DHCP address acquired')
        wait_for('Browser: image loading complete')
        time.sleep(1)
        with serve() as metadata:
            origin = f'http://10.0.2.2:{int(metadata.split()[0])}'
            navigate('about:welcome', origin + '/start')
            command(f'screendump "{work}/navigation.ppm"', 1)
            wait_for('Browser: image loading complete', 2)
            log = serial.read_text(errors='replace')
            marker = f'Browser: rendered {origin}/page/index.html with NetSurf'
            counters = [line for line in log.splitlines() if line.startswith('Browser: NetSurf page realloc=')]
            if marker not in log or len(counters) != 2 or 'Browser: displayed image image.png' not in log:
                raise AssertionError(log)
            print('PASS: built-in HTTP page and image loaded')
            print(counters[-1])
            timing = next(line for line in log.splitlines() if line.startswith('Browser: NetSurf navigation '))
            phases = dict(item.split('=') for item in timing.split()[3:])
            if not int(phases['document_ms']) <= int(phases['layout_ms']) <= int(phases['complete_ms']):
                raise AssertionError(timing)
            print(timing)
        return
    if frontend:
        # Click the native demo button during startup.
        welcome = work / 'welcome.ppm'
        command(f'screendump "{welcome}"', 1)
        frame = welcome.read_bytes().split(b'\n', 3)[-1]
        button = bytes.fromhex('175ca0')
        offset = frame.find(button * 100)
        if offset < 0 or offset % 3:
            raise AssertionError('No WebKit demo button in the welcome window')
        y, x = divmod(offset // 3, 640)
        click(x + 50 - cursor[0], y + 18 - cursor[1])
        command(f'screendump "{work}/queued.ppm"', 1)
    if standalone:
        wait_for('Program: loaded /System/WebCore')
        wait_for('WebCore live session ready')

    def check_navigation(address, expected):
        wait_for('networking.service: DHCP address acquired')
        navigate('about:welcome', address)
        while time.monotonic() < deadline and process.poll() is None:
            log = serial.read_text(errors='replace')
            if 'TRAP ' in log or 'WebCore page failed' in log or 'FAILED' in log:
                break
            if live_host and 'Browser: WebCore snapshot_ms=' in log and not (work / 'loading.ppm').exists():
                time.sleep(1)
                command(f'screendump "{work}/loading.ppm"', 1)
            if 'Browser: WebCore painted ' + expected in log:
                # The serial marker precedes LVGL's next display flush.
                # A monitor dump taken immediately can still show the preview.
                if live_host:
                    time.sleep(2)
                command(f'screendump "{work}/painted.ppm"', 1)
                if live_host and 'WebCore background loads pending' in log:
                    until = min(deadline, time.monotonic() + 60)
                    while time.monotonic() < until and process.poll() is None:
                        log = serial.read_text(errors='replace')
                        if 'TRAP ' in log or 'FAILED' in log:
                            raise AssertionError(f'Background load failed. See {serial}')
                        if 'WebCore background repaint callbacks=' in log:
                            time.sleep(2)
                            command(f'screendump "{work}/updated.ppm"', 1)
                            break
                        if 'WebCore async submitted=' in log:
                            break
                        time.sleep(.5)
                if live_host:
                    check_live_frame(work / ('updated.ppm' if (work / 'updated.ppm').exists() else 'painted.ppm'))
                return
            time.sleep(.5)
        if process.poll() is None:
            command(f'screendump "{work}/failed.ppm"', 1)
        raise AssertionError(f'No WebCore paint for {address}. See {serial}')

    def scroll_down():
        move(200, 350)
        command('mouse_button 1', .25)
        command('mouse_move 0 -180', .3)
        command('mouse_move 0 -80', .3)
        cursor[:] = [200, 90]
        command('mouse_button 0', .25)
        time.sleep(1)


    if image_formats:
        requests = []
        release = threading.Event()
        entered = threading.Event()
        expired = threading.Event()

        def hold_image():
            entered.set()
            if not release.wait(40):
                expired.set()

        with serve(requests, hold_image=hold_image) as metadata:
            url = f'http://10.0.2.2:{int(metadata.split()[0])}/pictures'
            try:
                check_navigation(url, url)
                if not entered.wait(10) or expired.is_set():
                    raise AssertionError('Expected first paint while the WebP request was blocked')
                # The renderer publishes before LVGL transfers the frame.
                until = min(deadline, time.monotonic() + 15)
                while time.monotonic() < until:
                    command(f'screendump "{work}/painted.ppm"', 1)
                    pixels = (work / 'painted.ppm').read_bytes().split(b'\n', 3)[-1]
                    if bytes.fromhex('43a054') * 120 in pixels:
                        break
                else:
                    raise AssertionError('No visible page content while the WebP request was blocked')
                if expired.is_set() or bytes.fromhex('e42a96') * 50 in pixels:
                    raise AssertionError('WebP was released before the initial content appeared')
                # This solid strip sits above both images and never moves.
                # A replacement frame must retain it at the same position.
                strip = bytes.fromhex('43a054') * 120
                strip_offset = pixels.index(strip)
            finally:
                release.set()
            until = min(deadline, time.monotonic() + 60)
            while time.monotonic() < until:
                command(f'screendump "{work}/updated.ppm"', 1)
                pixels = (work / 'updated.ppm').read_bytes().split(b'\n', 3)[-1]
                if not pixels.startswith(strip, strip_offset):
                    raise AssertionError('Static content disappeared during the image repaint')
                if all(bytes.fromhex(rgb) * 50 in pixels for rgb in ('e42a96', '178dba', 'edaa27')):
                    break
            else:
                raise AssertionError(f'Late image repaint failed, requests={requests}')
            images = ['/pink.webp', '/blue.gif', '/amber.gif', '/below.gif'] + [f'/small{i}.gif' for i in range(1, 5)]
            if any(requests.count(path) != 1 for path in images):
                raise AssertionError(f'Unexpected image requests={requests}')
            if '/unsupported.woff' in requests or 'reason=unsupported transport' not in serial.read_text(errors='replace'):
                raise AssertionError(f'Expected font fallback without an unsupported fetch, requests={requests}')
            # This image starts below WebCore's 480px viewport. A taller
            # surface alone cannot expose it if painting clips to the view.
            marker = bytes.fromhex('874abc') * 120
            if marker in pixels:
                raise AssertionError('Offscreen image was visible before scrolling')
            for _ in range(3):
                scroll_down()
                command(f'screendump "{work}/below.ppm"', 1)
                if marker in (work / 'below.ppm').read_bytes():
                    break
            else:
                raise AssertionError(f'No image below the viewport after scrolling, requests={requests}')
            # The vertical stripe spans all bands. The orange block
            # begins beyond the first 1,200 rows and requires a new band.
            for i in range(6):
                scroll_down()
                command(f'screendump "{work}/band{i}.ppm"', 1)
                pixels = (work / f'band{i}.ppm').read_bytes().split(b'\n', 3)[-1]
                if bytes.fromhex('158461') * 40 not in pixels:
                    raise AssertionError('Blank viewport during band transition')
                if bytes.fromhex('bd482a') * 120 in pixels:
                    break
            else:
                raise AssertionError('Scrolling did not expose a new WebCore band')
            print('PASS: scrolling crossed the first cached band with the stripe visible')
            print('PASS: decoded GIF below the original viewport visible after scrolling')
            print('PASS: first paint before WebP reply, then WebP and seventh image visible without reload')
        return
    if early_frame:
        wait_for('networking.service: DHCP address acquired')
        entered = threading.Event()
        release = threading.Event()
        expired = threading.Event()

        def hold_response():
            entered.set()
            if not release.wait(38):
                expired.set()

        def check_color(name, rgb):
            path = work / (name + '.ppm')
            until = min(deadline, time.monotonic() + 8)
            while time.monotonic() < until:
                command(f'screendump "{path}"', 1)
                if bytes.fromhex(rgb) * 240 in path.read_bytes().split(b'\n', 3)[-1]:
                    return
            raise AssertionError(f'Expected {rgb} in {path}')

        with serve(hold_script=hold_response) as metadata:
            url = f'http://10.0.2.2:{int(metadata.split()[0])}/early'
            try:
                navigate('about:welcome', url)
                if not entered.wait(90):
                    raise AssertionError('The script was never requested')
                check_color('loading', 'a84336')
                log = serial.read_text(errors='replace')
                if expired.is_set() or 'Browser: WebCore snapshot_ms=' not in log or 'Browser: WebCore painted ' + url in log:
                    raise AssertionError('No provisional frame during the outstanding request')
            finally:
                release.set()
            wait_for('Browser: WebCore painted ' + url)
            check_color('painted', '318c67')
            completion = serial.read_text(errors='replace').split('Browser: WebCore painted ' + url)[0]
            if completion.count('WebCore render slices completion=1 ') != 1:
                raise AssertionError('Expected exactly one parser handoff after the blocked script')
            for line in completion.splitlines():
                if line.startswith('WebCore delivery script ') and ' document_ms=0 ' not in line:
                    raise AssertionError('Document completion ran inside script delivery')
            if bytes.fromhex('a84336') * 240 in (work / 'painted.ppm').read_bytes():
                raise AssertionError('Generated content survived removal of its matching class')
            print('PASS: provisional frame visible during download and updated by the script')
            full = url.removesuffix('/early') + '/fullpreview'
            before = len(serial.read_text(errors='replace'))
            navigate(url, full)
            wait_for('Browser: WebCore painted ' + full)
            check_color('fullpreview', '4169ad')
            log = serial.read_text(errors='replace')[before:]
            if 'WebCore retaining full article preview until paint' not in log or 'WebCore snapshot offset=' in log:
                raise AssertionError('Expected full article preview without intermediate layout')
            print('PASS: full article preview retained until final graphical paint')
        return
    if live_host:
        return check_navigation(live_host, 'https://')
    if rejected_script:
        requests = []
        with serve(requests) as other, serve(script_port=int(other.split()[0])) as main:
            url = f'http://10.0.2.2:{int(main.split()[0])}/reject'
            check_navigation(url, url)
            pixels = (work / 'painted.ppm').read_bytes().split(b'\n', 3)[-1]
            # The serial paint notification can precede LVGL's display flush.
            # Wait for the static box independently of the script result.
            flush_deadline = min(deadline, time.monotonic() + 8)
            while bytes.fromhex('0000ff') * 30 not in pixels and time.monotonic() < flush_deadline:
                command(f'screendump "{work}/painted.ppm"', 1)
                pixels = (work / 'painted.ppm').read_bytes().split(b'\n', 3)[-1]
            if requests.count('/denied.js') != 1 or bytes.fromhex('318c67') * 240 not in pixels:
                raise AssertionError(f'Expected one rejected script and continued parsing: {requests}')
            if bytes.fromhex('0000ff') * 30 not in pixels:
                raise AssertionError('The rotated blue box was not painted')
            print('PASS: rejected script did not run, next script painted green and Cairo painted the blue box')
            return

    def check_parallel(previous):
        # The first response stays blocked until a freed slot starts the
        # seventh request. Waiting for the first stylesheet would deadlock.
        arrivals = set()
        barrier = threading.Barrier(6, timeout=4)
        demand = threading.Barrier(2, timeout=5)
        seventh = threading.Event()
        refilled = threading.Event()
        request_log = []

        peers = []

        response_sizes = {}

        def hold_parallel(path, peer, decoded_size):
            response_sizes[path] = decoded_size
            peers.append(peer)
            if path in ('/demand1.css', '/demand2.css'):
                try:
                    demand.wait()
                except threading.BrokenBarrierError:
                    pass
                return
            if path == '/finish.js':
                seventh.set()
                return
            arrivals.add(path)
            try:
                barrier.wait()
                if path == '/first.css' and len(arrivals) == 6 and seventh.wait(4):
                    refilled.set()
            except threading.BrokenBarrierError:
                pass

        with serve(request_log, parallel=hold_parallel, layout_profile=layout_profile) as metadata:
            origin = f'http://10.0.2.2:{int(metadata.split()[0])}'
            parallel_url = origin + '/parallel'
            navigate(previous, parallel_url)
            wait_for('Browser: WebCore painted ' + parallel_url)
            trace = serial.read_text(errors='replace').rsplit('WebCore ordinary HTML route passed', 1)[-1]
            if not refilled.is_set() or any(request_log.count(path) != 1 for path in arrivals | {'/finish.js'}):
                raise AssertionError(f'Expected six simultaneous requests and refill before first.css finished, without retries: {request_log}')
            if demand.broken or any(request_log.count(f'/demand{i}.css') != 1 for i in (1, 2)):
                raise AssertionError(f'Demand stylesheets did not overlap exactly once: {request_log}')
            if len(set(peers)) >= len(peers):
                raise AssertionError(f'No persistent HTTP socket was reused: {peers}')
            queues = [dict(item.split('=', 1) for item in line.split()[2:])
                      for line in trace.splitlines() if line.startswith('WebCore async submitted=')]
            if len(queues) != 1:
                raise AssertionError(f'Expected one renderer queue: {trace[-900:]}')
            counts = queues[0]
            expected = 2 + int(counts.get('joined', 0))
            if (int(counts['submitted']) != expected or int(counts['completed']) != expected
                    or int(counts['failed']) or int(counts['discarded'])):
                raise AssertionError(f'Expected two demand completions plus joined prefetches: {counts}')
            check_parallel_sharing(trace, sum(response_sizes.values()))
            if 'WebCore speculative started=7 reused=7 ' not in trace:
                raise AssertionError(f'Parallel resources were not all reused: {trace[-800:]}')
            time.sleep(1)
            command(f'screendump "{work}/parallel.ppm"', 1)
            pixels = (work / 'parallel.ppm').read_bytes().split(b'\n', 3)[-1]
            if bytes.fromhex('318c67') * 240 not in pixels:
                raise AssertionError('Stylesheets and deferred script did not render together')
            # The absolute child starts halfway across its containing block.
            # Paint containment clips its final 60 pixels.
            for color in ('a655c1', '278fad'):
                if pixels.count(bytes.fromhex(color)) != 120 * 24:
                    raise AssertionError(f'Unexpected containing block or clipping for {color}')
            print(f'PASS: six concurrent fetches, queue refill and two demand loads over {len(set(peers))} sockets')
            return parallel_url

    if parallel_only or layout_profile:
        wait_for('networking.service: DHCP address acquired')
        final = check_parallel('about:welcome')
        navigate(final, 'about:webkit/stop')
        wait_for('Browser: closed WebCore session')
        return
    if not frontend:
        navigate('about:welcome', 'about:webkit')
    target = work / 'webcore.ppm'
    displayed = 'Browser: WebCore painted about:webkit'
    wait_for(displayed)
    time.sleep(2)
    command(f'screendump "{target}"', 1)
    header, size, maximum, rgb = target.read_bytes().split(b'\n', 3)
    if (header, size, maximum, len(rgb)) != (b'P6', b'640 480', b'255', 640 * 480 * 3):
        raise AssertionError('Unexpected QEMU screenshot format')

    # Locate the blue 50%-width block, then check the chart relative to it.
    start = rgb.find(bytes.fromhex('2468ac') * 160)
    if start < 0 or start % 3:
        raise AssertionError('WebCore header missing from Workbench screenshot')
    blue = bytes.fromhex('2468ac')
    width = 0
    while rgb[start + width * 3:start + (width + 1) * 3] == blue:
        width += 1
    # The 640px desktop leaves over 480px of content width inside SpiceNet.
    if not 240 < width < 300:
        raise AssertionError(f'Unexpected 50% CSS header width: {width}px')
    # Light glyph pixels must appear inside the header, away from its edges.
    ink = sum(min(rgb[i:i + 3]) > 200 for y in range(4, 28) for x in range(20, width - 20)
              for i in [start + (640 * y + x) * 3])
    if ink < 40:
        raise AssertionError('No visible WebCore label in the blue header')
    for x, y, color in [(4, 60, '102845'), (2 * width - 28, 60, '102845'), (28, 140, '40cdb5'), (248, 80, 'ffc85c')]:
        offset = start + (y * 640 + x) * 3
        if rgb[offset:offset + 3] != bytes.fromhex(color):
            raise AssertionError(f'WebCore preview pixel mismatch at {x + 12},{y}')
    if idle_elf:
        check_idle('webcore')
        return
    # Maximize and restore without navigating. The frame grows by 88px.
    for name, x, y, expected in [('maximized', 581, 64, width + 44), ('restored', 597, 44, width)]:
        click(x - cursor[0], y - cursor[1])
        screenshot = work / f'{name}.ppm'
        # Window geometry can change before the worker finishes painting.
        # Wait for the CSS width to settle, keeping the exact pixel check.
        resize_deadline = min(deadline, time.monotonic() + 15)
        while time.monotonic() < resize_deadline:
            command(f'screendump "{screenshot}"', 1)
            frame = screenshot.read_bytes().split(b'\n', 3)[-1]
            if blue * expected in frame and blue * (expected + 1) not in frame:
                break
        else:
            raise AssertionError(f'Expected a {expected}px WebCore header when {name}')
    click(168 - cursor[0], 101 - cursor[1])  # Reload
    wait_for(displayed, 2)
    click(94 - 168, 0)  # Back to the regular browser engine
    wait_for('Browser: rendered about:welcome', 2)
    click(126 - 94, 0)  # Forward to the live renderer
    wait_for(displayed, 3)
    # Hit the anchor in the rendered document, then return via history.
    chart_link_y = start // (640 * 3) + 200
    click(159 - 126, chart_link_y - 101)
    wait_for('Browser: WebCore painted about:webkit/details')
    command(f'screendump "{work}/details.ppm"', 1)
    click(94 - 159, 101 - chart_link_y)
    wait_for(displayed, 4)
    scroll_down()
    scrolled = work / 'scrolled.ppm'
    command(f'screendump "{scrolled}"', 1)
    data = scrolled.read_bytes().split(b'\n', 3)[-1]
    if bytes.fromhex('2468ac') * 160 in data:
        raise AssertionError('The live viewport did not scroll')
    # The session control is below the fold. Confirm its blue text remains reachable.
    rows = [y for y in range(260, 387)
            if bytes.fromhex('175ca0') in data[(640*y + 90)*3:(640*y + 300)*3]]
    if not rows:
        raise AssertionError('End session link missing after scroll')
    request_log = []
    startup = serial.read_text(errors='replace')
    streaming = 'WebCore streaming preview ready' in startup and 'Browser: WebCore early preview ready' in startup
    article = streaming and 'WebCore article preview ready' in startup
    preview_before_tail = False

    def hold_tail():
        nonlocal preview_before_tail
        until = min(deadline, time.monotonic() + 15)
        while time.monotonic() < until:
            marker = 'Browser: WebCore article_ms=' if article else 'Browser: WebCore preview_ms='
            if marker in serial.read_text(errors='replace'):
                preview_before_tail = True
                return
            time.sleep(.1)

    compressed = streaming and 'WebCore gzip preview ready' in startup
    links = 'Browser: WebCore preview links supported' in startup and 'WebCore article links ready' in startup

    def hold_script():
        # Keep the first render in flight until Workbench handles the click.
        until = min(deadline, time.monotonic() + 12)
        while time.monotonic() < until:
            if 'Browser: WebCore article selected' in serial.read_text(errors='replace'):
                return
            time.sleep(.1)

    with serve(request_log, hold_tail if streaming else None, gzip_document=compressed,
               hold_script=hold_script if links else None) as metadata:
        port = int(metadata.split()[0])
        origin = f'http://10.0.2.2:{port}'
        navigate('about:webkit', origin + '/start')
        final = origin + '/page/index.html'
        wait_for('Browser: WebCore painted ' + final)
        log = serial.read_text(errors='replace')
        timing = next(line for line in log.splitlines() if line.startswith('Browser: WebCore navigation '))
        print(timing)
        if 'Browser: WebCore early preview ready' in log:
            preview = next(line for line in log.splitlines() if line.startswith('Browser: WebCore preview_ms='))
            if log.index(preview) >= log.index(timing) or request_log.count('/page/index.html') != 1:
                raise AssertionError('Expected an early preview from the same document')
            if streaming and not preview_before_tail:
                raise AssertionError('No preview while the document tail was withheld')
            if compressed and 'WebCore HTML encoding=gzip ' not in log:
                raise AssertionError('Expected a streamed gzip document')
            if article:
                updates = [s for s in log.splitlines() if s.startswith('Browser: WebCore article_ms=')]
                if len(updates) < 2 or not updates[0].endswith(' rows=1') or not updates[-1].endswith(' rows=2'):
                    raise AssertionError(f'Expected a heading then a paragraph, got {updates}')
                if 'WebCore speculative stylesheet reused' not in log or request_log.count('/page/style.css') != 1:
                    raise AssertionError(f'Stylesheet was not reused exactly once: {request_log}')
                print('PASS: article grew after the gzip tail and the stylesheet was reused')
            print(preview)
        if 'WebCore slices calls=' in log:
            line = log.rsplit('WebCore slices ', 1)[1].splitlines()[0]
            stats = dict(item.split('=', 1) for item in line.split())
            if int(stats['calls']) < 3 or int(stats['over_100ms']) > int(stats['calls']):
                raise AssertionError(f'Unexpected parser slices for 34 KiB page: {stats}')
            if ' gzip_calls=' in log and not all('WebCore profile ' + phase in log
                                                for phase in ('parser-insert ', 'parser-end ')):
                raise AssertionError('Missing separate insertion and completion profiles')
            print('PASS: adaptive parser checkpoints', line)
        if ' gzip_calls=' in log:
            # One document (including its redirect), CSS, image and script.
            # The buffered decoder handles CSS. Streamed HTML bypasses that counter.
            phases = log.rsplit('WebCore ordinary HTML route passed', 1)[-1]
            samples = [dict(item.split('=', 1) for item in line.split()[3:])
                       for line in phases.splitlines() if line.startswith('WebCore profile ')]
            requests = sum(int(sample['requests']) for sample in samples)
            # Pool workers call __real_spiceOSFetchURL directly. Only the
            # renderer's synchronous calls enter the phase counter.
            for line in phases.splitlines():
                if line.startswith('WebCore async submitted='):
                    counts = dict(item.split('=', 1) for item in line.split()[2:])
                    if int(counts['failed']) or int(counts['discarded']):
                        raise AssertionError(f'Incomplete asynchronous fixture loads: {line}')
                    requests += int(counts['completed'])
            for path in ('/page/index.html', '/page/style.css', '/page/image.png', '/page/toggle.js'):
                if request_log.count(path) != 1:
                    raise AssertionError(f'Expected exactly one request for {path}: {request_log}')
            inflates = sum(int(sample['gzip_calls']) for sample in samples)
            if (requests, inflates) != (4, 1):
                raise AssertionError(f'Unexpected HTTP profile: {requests} fetches, {inflates} gzip calls')
            if ' shared_bytes=' in phases:
                # The decoded stylesheet contains 140,000 bytes of comment
                # text and the incompressible PNG exceeds 32 KiB.
                shared = sum(int(sample['shared_bytes']) for sample in samples)
                if shared < 140000 + 32768:
                    raise AssertionError(f'Expected shared stylesheet and PNG bodies, got {shared} bytes')
                print(f'PASS: handed {shared} subresource bytes to WebCore without copying')
            if 'WebCore stages ' in log:
                stages = [line for line in phases.splitlines() if line.startswith('WebCore stages ')]
                if not any(line.startswith('WebCore stages parser-end ') for line in stages):
                    raise AssertionError('Document completion was not observed')
                for key in ('style_calls', 'tree_calls'):
                    if not any(int(dict(item.split('=', 1) for item in line.split()[3:])[key])
                               for line in stages):
                        raise AssertionError(f'Missing WebCore profiling activity for {key}')
        time.sleep(1)
        network = work / 'network.ppm'
        command(f'screendump "{network}"', 1)
        frame = network.read_bytes().split(b'\n', 3)[-1]
        if bytes.fromhex('2468ac') * 200 not in frame or bytes.fromhex('da651b') not in frame:
            raise AssertionError('Downloaded page background or PNG missing in Workbench')
        # Locate the checkbox from the pixels painted by the external script.
        offset = frame.find(bytes.fromhex('17b890') * 80)
        if offset < 0 or offset % 3:
            raise AssertionError('Script-styled checkbox missing from Workbench')
        y, x = divmod(offset // 3, 640)
        repaint = 'Browser: WebCore interaction repainted'
        previous = serial.read_text(errors='replace').splitlines().count(repaint)
        for index, (name, color) in enumerate([('clicked', 'ef6a35'), ('unclicked', '9256db')], 1):
            click(x + 40 - cursor[0], y + 20 - cursor[1])
            wait_for(repaint, previous + index)
            screenshot = work / f'{name}.ppm'
            command(f'screendump "{screenshot}"', 1)
            updated = screenshot.read_bytes().split(b'\n', 3)[-1]
            if updated[offset:offset + 240] != bytes.fromhex(color) * 80:
                raise AssertionError(f'Checkbox click {index} did not paint #{color}')
        if 'Browser: WebCore keyboard ready' in serial.read_text(errors='replace'):
            field = frame.find(bytes.fromhex('d04daa') * 80)
            if field < 0 or field % 3:
                raise AssertionError('Text field missing from WebCore page')
            fy, fx = divmod(field // 3, 640)
            click(fx + 40 - cursor[0], fy + 20 - cursor[1])
            wait_for(repaint, previous + 3)
            for count, (key, color) in enumerate([('a', '95cd32'), ('backspace', 'd04daa')], 4):
                command(f'sendkey {key} 20')
                wait_for(repaint, previous + count)
                screenshot = work / f'field-{key}.ppm'
                # The renderer reports completion before LVGL presents the frame.
                paint_deadline = min(deadline, time.monotonic() + 12)
                while time.monotonic() < paint_deadline:
                    command(f'screendump "{screenshot}"', 1)
                    pixels = screenshot.read_bytes().split(b'\n', 3)[-1]
                    if bytes.fromhex(color) * 80 in pixels:
                        break
                else:
                    raise AssertionError(f'Field did not update after {key}')
        # The second checkbox is below the maximum 768px backing surface.
        for _ in range(6):
            scroll_down()
            bottom = work / 'bottom.ppm'
            command(f'screendump "{bottom}"', 1)
            pixels = bottom.read_bytes().split(b'\n', 3)[-1]
            offset = pixels.find(bytes.fromhex('f3be26') * 80)
            if offset >= 0 and offset % 3 == 0 and offset // 1920 < 350:
                # The last drag can still be settling when LVGL presents
                # the first visible frame. Establish the final position.
                for _ in range(6):
                    command(f'screendump "{bottom}"', 1)
                    pixels = bottom.read_bytes().split(b'\n', 3)[-1]
                    current = pixels.find(bytes.fromhex('f3be26') * 80)
                    if current == offset and current >= 0 and current % 3 == 0 and current // 1920 < 350:
                        break
                    offset = current
                else:
                    continue
                break
        else:
            raise AssertionError('Could not scroll to the checkbox at 1100px')
        y, x = divmod(offset // 3, 640)
        click(x + 40 - cursor[0], y + 20 - cursor[1])
        checked = work / 'bottom-checked.ppm'
        paint_deadline = min(deadline, time.monotonic() + 12)
        while time.monotonic() < paint_deadline:
            command(f'screendump "{checked}"', 1)
            pixels = checked.read_bytes().split(b'\n', 3)[-1]
            if pixels[offset:offset + 240] == bytes.fromhex('14cedb') * 80:
                break
        else:
            raise AssertionError('Scrolled checkbox did not toggle in place')
        if links:
            source = origin + '/news/index.html'
            story = origin + '/news/editions/one?x=1&y=2'
            navigate(final, origin + '/newsstart')
            until = min(deadline, time.monotonic() + 10)
            while time.monotonic() < until:
                if 'Browser: WebCore article links=2 ' in serial.read_text(errors='replace'):
                    break
                time.sleep(.1)
            else:
                raise AssertionError('Expected exactly two safe links on the article preview')
            command(f'screendump "{work}/links.ppm"', .3)
            click(142 - cursor[0], 184 - cursor[1])
            wait_for('Browser: WebCore painted ' + story)
            trace = serial.read_text(errors='replace')
            # Selection can interrupt a writer slice or the queue wait
            # immediately after the final slice, with hold.js still pending.
            selection = trace.rsplit('Browser: WebCore article selected', 1)
            after_click = selection[-1].split('Browser: WebCore painted ' + story, 1)[0]
            dropped_script = any(line.startswith('WebCore async submitted=1 completed=0 ')
                                 and 'discarded=1' in line.split() for line in after_click.splitlines())
            if (len(selection) != 2 or 'Browser: WebCore painted ' + source in trace
                    or ('WebCore superseded at offset=' not in after_click and not dropped_script)):
                raise AssertionError('Selected link did not supersede the loading page')
            if request_log.count('/news/editions/one?x=1&y=2') != 1:
                raise AssertionError('Wrong number of article requests')
            click(94 - cursor[0], 101 - cursor[1])
            wait_for('Browser: WebCore painted ' + source)
            final = source
            print('PASS: article click cancelled parsing and Back restored the redirected source')
        if 'WebCore feed visibility ready' in startup:
            feed = origin + '/feed'
            navigate(final, feed)
            wait_for('Browser: WebCore painted ' + feed)
            if 'observed=1' not in serial.read_text(errors='replace').rsplit('WebCore feed layout_ms=', 1)[-1]:
                raise AssertionError('Feed cards were not observed')
            time.sleep(1)
            command(f'screendump "{work}/feed.ppm"', 1)
            pixels = (work / 'feed.ppm').read_bytes().split(b'\n', 3)[-1]
            if bytes.fromhex('cb4f82') * 120 not in pixels or bytes.fromhex('18ad76') * 120 in pixels:
                raise AssertionError('Unexpected first card on the feed')
            for _ in range(5):
                scroll_down()
                command(f'screendump "{work}/feed-scroll.ppm"', 1)
                pixels = (work / 'feed-scroll.ppm').read_bytes().split(b'\n', 3)[-1]
                if bytes.fromhex('18ad76') * 120 in pixels:
                    break
            else:
                raise AssertionError('Feed card missing after scroll')
            final = feed
            print('PASS: observed feed cards painted initially and after scrolling')
        if 'WebCore parallel resources ready' in startup:
            final = check_parallel(final)
        if 'WebCore style-pass ' in log:
            containers = origin + '/containers'
            navigate(final, containers)
            wait_for('Browser: WebCore painted ' + containers)
            time.sleep(1)
            command(f'screendump "{work}/containers.ppm"', 1)
            frame = (work / 'containers.ppm').read_bytes().split(b'\n', 3)[-1]
            if bytes.fromhex('9c4cba') * 160 not in frame or bytes.fromhex('139374') * 320 not in frame:
                raise AssertionError('Narrow and wide CSS containers did not paint their expected colors')
            for color in ('de7524', '2168c3'):
                pixel = bytes.fromhex(color)
                if pixel * 200 not in frame or pixel * 201 in frame:
                    raise AssertionError(f'Nested CSS rule failed to paint its 200px strip in {color}')
            print('PASS: sibling nested CSS rules kept distinct declarations and parent width')
            final = containers
            print('PASS: container query selected different styles at 180px and 340px')
        plain_path = '/page/index.html'
        if article:
            busy = origin + '/busy'
            navigate(final, busy)
            wait_for('Browser: WebCore painted ' + busy)
            run = serial.read_text(errors='replace').rsplit('WebCore ordinary HTML route passed', 1)[-1]
            if 'WebCore JavaScript navigation budget reached' not in run:
                raise AssertionError('Expected the long script fixture to reach its execution budget')
            print('PASS: long scripts interrupted and the page still painted')
            final, plain_path = busy, '/busy'
        if 'Browser: WebCore Plain mode ready' in log:
            # Reload without scripts, images or external stylesheets.
            before = len(request_log)
            click(224 - cursor[0], 101 - cursor[1])
            wait_for('Browser: WebCore Plain navigation')
            wait_for('Browser: WebCore painted ' + final, 2)
            if request_log[before:] != [plain_path]:
                raise AssertionError(f'Unexpected Plain requests: {request_log[before:]}')
            print('PASS: WebCore Plain reloaded only the document')
            if 'Browser: WebCore native text ready' in log:
                reader = origin + '/reader'
                navigate(final, reader)
                wait_for('Browser: WebCore painted ' + reader)
                scroll_down()
                wait_for('WebCore Plain extended document')
                if request_log[before:] != [plain_path, '/reader']:
                    raise AssertionError('Plain scroll fetched extra resources')
                final = reader
                print('PASS: WebCore supplied more text on scroll')
        if installed:
            navigate(final, 'about:help')
            wait_for('Browser: WebCore painted about:help')
            help_page = work / 'help.ppm'
            paint_deadline = min(deadline, time.monotonic() + 15)
            while time.monotonic() < paint_deadline:
                command(f'screendump "{help_page}"', 1)
                pixels = help_page.read_bytes().split(b'\n', 3)[-1]
                if bytes.fromhex('154c79') * 200 in pixels:
                    break
            else:
                raise AssertionError('WebCore help header missing from Workbench')
            if 'with NetSurf Hubbub' in serial.read_text(errors='replace'):
                raise AssertionError('Installed WebKit desktop unexpectedly used NetSurf')
            final = 'about:help'
        navigate(final, 'about:webkit/stop')
    wait_for('Browser: closed WebCore session')
    print('PASS: WebCore live rendering, hit testing, history, long-page scrolling, HTTP navigation and checkbox clicks')
