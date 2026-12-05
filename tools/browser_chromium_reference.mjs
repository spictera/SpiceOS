#!/usr/bin/env node
/* Capture Chromium's pixels, DOM and resolved layout at an exact CSS viewport.
 * Node 22+ supplies WebSocket; no npm packages or personal Chrome profile needed.
 */
import {spawn} from 'node:child_process';
import {Protocol} from './chromium_protocol.mjs';
import {mkdir, mkdtemp, readFile, rm, writeFile} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import {join, resolve} from 'node:path';

const options = {width: 526, height: 264, settle: 1000, timeout: 60000,
    chrome: process.env.CHROME_BIN || 'google-chrome', noSandbox: false};
for (let i = 2; i < process.argv.length; i++) {
    const key = process.argv[i];
    if (key === '--no-sandbox') options.noSandbox = true;
    else if (['--url', '--out', '--chrome', '--width', '--height', '--settle', '--timeout'].includes(key)) {
        const value = process.argv[++i];
        if (!value) throw new Error(`Missing value for ${key}`);
        options[key.slice(2)] = ['--width', '--height', '--settle', '--timeout'].includes(key) ? Number(value) : value;
    } else throw new Error(`Unknown option ${key}`);
}
if (!options.url || !options.out) throw new Error('Usage: browser_chromium_reference.mjs --url URL --out DIRECTORY [--width 526 --height 264 --no-sandbox]');
for (const key of ['width', 'height', 'timeout']) {
    if (!Number.isSafeInteger(options[key]) || options[key] <= 0) throw new Error(`Invalid ${key}`);
}
if (!Number.isSafeInteger(options.settle) || options.settle < 0) throw new Error('Invalid settle delay');


const directory = resolve(options.out);
await mkdir(directory, {recursive: true});
const profile = await mkdtemp(join(tmpdir(), 'browser-chromium-reference-'));
let chrome, socket, log = '', spawnError;
try {
    chrome = spawn(options.chrome, ['--headless', '--disable-gpu', '--disable-dev-shm-usage',
        '--no-first-run', '--no-default-browser-check', '--disable-background-networking',
        '--hide-scrollbars', '--remote-debugging-address=127.0.0.1', '--remote-debugging-port=0',
        `--user-data-dir=${profile}`, ...(options.noSandbox ? ['--no-sandbox'] : []), 'about:blank'],
        {stdio: ['ignore', 'ignore', 'pipe']});
    chrome.on('error', error => {spawnError = error;});
    chrome.stderr.on('data', data => {log += data;});
    const deadline = Date.now() + options.timeout;
    let port, endpoint;
    while (!port) {
        if (spawnError) throw spawnError;
        if (chrome.exitCode !== null || chrome.signalCode !== null) throw new Error(`Chromium exited: ${log}`);
        if (Date.now() > deadline) throw new Error('Timed out starting Chromium');
        try {[port, endpoint] = (await readFile(join(profile, 'DevToolsActivePort'), 'utf8')).trim().split('\n');}
        catch (error) {if (error.code !== 'ENOENT') throw error;}
        if (!port) await new Promise(resolve => setTimeout(resolve, 25));
    }
    socket = new WebSocket(`ws://127.0.0.1:${port}${endpoint}`);
    await new Promise((resolve, reject) => {
        const timer = setTimeout(() => reject(new Error('Timed out connecting to Chromium')), options.timeout);
        socket.addEventListener('open', () => {clearTimeout(timer); resolve();}, {once: true});
        socket.addEventListener('error', event => {clearTimeout(timer); reject(new Error(`Chromium WebSocket failed: ${event.message || 'connection error'}`));}, {once: true});
    });
    const protocol = new Protocol(socket, options.timeout);
    const version = await protocol.send('Browser.getVersion');
    const {targetId} = await protocol.send('Target.createTarget', {url: 'about:blank'});
    const {sessionId} = await protocol.send('Target.attachToTarget', {targetId, flatten: true});
    const send = (method, params) => protocol.send(method, params, sessionId);
    await send('Page.enable'); await send('Runtime.enable');
    await send('Page.setLifecycleEventsEnabled', {enabled: true});
    await send('Emulation.setDeviceMetricsOverride', {width: options.width, height: options.height, deviceScaleFactor: 1, mobile: false});
    const navigation = await send('Page.navigate', {url: options.url});
    if (navigation.errorText) throw new Error(`Navigation failed: ${navigation.errorText}`);
    if (navigation.loaderId) await protocol.event(message => message.sessionId === sessionId &&
        message.method === 'Page.lifecycleEvent' && message.params.name === 'load' && message.params.loaderId === navigation.loaderId);
    const result = await send('Runtime.evaluate', {awaitPromise: true, returnByValue: true, expression: `
        (async () => {
            await document.fonts.ready;
            await new Promise(resolve => setTimeout(resolve, ${options.settle}));
            const properties = ['display','position','boxSizing','width','height','minWidth','maxWidth','minHeight','maxHeight',
                'marginTop','marginRight','marginBottom','marginLeft','paddingTop','paddingRight','paddingBottom','paddingLeft',
                'fontFamily','fontSize','fontWeight','fontStyle','lineHeight','letterSpacing','textAlign','whiteSpace',
                'color','backgroundColor','backgroundImage','backgroundSize','opacity','visibility','transform','zIndex',
                'flexDirection','flexWrap','flexGrow','flexShrink','flexBasis','alignItems','justifyContent','gap',
                'gridTemplateColumns','gridTemplateRows','overflowX','overflowY'];
            const styles = style => Object.fromEntries(properties.map(key => [key, style[key]]));
            const variables = node => {
                const style = getComputedStyle(node);
                return Object.fromEntries([...style].filter(key => key.startsWith('--')).map(key => [key, style.getPropertyValue(key)]));
            };
            const nodes = [...document.querySelectorAll('body, body *')].slice(0, 20000);
            return {url: location.href, title: document.title, html: document.documentElement.outerHTML,
                viewport: {width: innerWidth, height: innerHeight, clientWidth: document.documentElement.clientWidth,
                    clientHeight: document.documentElement.clientHeight, scale: devicePixelRatio},
                rootVariables: variables(document.documentElement), bodyVariables: document.body ? variables(document.body) : {},
                fonts: [...document.fonts].map(font => ({family: font.family, weight: font.weight, style: font.style, status: font.status})),
                resources: performance.getEntriesByType('resource').map(entry => ({url: entry.name, type: entry.initiatorType})),
                elements: nodes.map((node, index) => {
                    const rect = node.getBoundingClientRect();
                    const pseudo = kind => {const style = getComputedStyle(node, kind); return ['none','normal'].includes(style.content) ? null : {...styles(style), content: style.content};};
                    return {index, tag: node.localName, id: node.id, classes: node.getAttribute('class') || '',
                        inlineStyle: node.getAttribute('style') || '', text: node.children.length ? '' : node.textContent.slice(0, 120),
                        rect: {x: rect.x, y: rect.y, width: rect.width, height: rect.height},
                        style: styles(getComputedStyle(node)), before: pseudo('::before'), after: pseudo('::after')};
                })};
        })()`});
    if (result.exceptionDetails) throw new Error(`Snapshot failed: ${result.exceptionDetails.text}`);
    const snapshot = result.result.value;
    const {data} = await send('Page.captureScreenshot', {format: 'png', fromSurface: true,
        captureBeyondViewport: false, clip: {x: 0, y: 0, width: options.width, height: options.height, scale: 1}});
    await writeFile(join(directory, 'screenshot.png'), Buffer.from(data, 'base64'));
    await writeFile(join(directory, 'document.html'), snapshot.html); delete snapshot.html;
    await writeFile(join(directory, 'layout.json'), JSON.stringify({version, ...snapshot}, null, 2) + '\n');
    console.log(`Captured ${snapshot.elements.length} elements at ${snapshot.viewport.width}x${snapshot.viewport.height}: ${directory}`);
} finally {
    socket?.close();
    if (chrome?.pid && chrome.exitCode === null && chrome.signalCode === null) {
        const exited = new Promise(resolve => chrome.once('exit', resolve));
        chrome.kill('SIGTERM');
        const killer = setTimeout(() => chrome.kill('SIGKILL'), 5000);
        await exited; clearTimeout(killer);
    }
    await writeFile(join(directory, 'chromium.log'), log);
    await rm(profile, {recursive: true, force: true, maxRetries: 3, retryDelay: 100});
}
