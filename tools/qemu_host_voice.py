"""Capture and transcribe microphone audio on the Linux host when requested."""
import array
from collections import deque
import os
import select
import struct
import subprocess

AVAILABLE = 4864
REQUEST = 4868
STATUS = 4872
SEQUENCE = 4876
TEXT = 4880
TEXT_BYTES = 128
STARTING, READY, QUIET, SOUND, DECODING, ERROR = range(1, 7)
BLOCK = 320 * 2


def get(shared, offset):
    return struct.unpack_from("<I", shared, offset)[0]


def put(shared, offset, value):
    struct.pack_into("<I", shared, offset, value)


def read(stream, active, length=None):
    while active():
        if select.select([stream], [], [], .10)[0]:
            return stream.readline() if length is None else stream.read(length)
    return None


def stop_process(process):
    if process and process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=2)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


class Microphone:
    def __init__(self, source):
        command = ["parec", "--raw", "--format=s16le", "--rate=16000",
                   "--channels=1", "--latency-msec=40"]
        if source:
            command.append("--device=" + source)
        self.process = subprocess.Popen(command, stdout=subprocess.PIPE, bufsize=0)
        self.buffer = bytearray()
        self.eof = False
        self.noise = 75.0
        self.initial_levels = []

    def close(self):
        stop_process(self.process)
        self.process.stdout.close()

    def _receive(self):
        data = os.read(self.process.stdout.fileno(),4096)
        if not data:
            self.eof = True
        self.buffer.extend(data)

    def block(self, active):
        while len(self.buffer) < BLOCK:
            if not active():
                return None
            if self.eof:
                raise RuntimeError("host microphone stopped sending audio")
            if select.select([self.process.stdout],[],[],.10)[0]:
                self._receive()
        frame = bytes(self.buffer[:BLOCK])
        del self.buffer[:BLOCK]
        return frame

    def read_during_decode(self, output, active):
        # Keep a bounded amount of the next utterance while Whisper works.
        # This also covers speech that begins just before the wake banner.
        backlog = BLOCK * 220
        while active():
            sources = [output] if self.eof else [output,self.process.stdout]
            readable = select.select(sources,[],[],.10)[0]
            if self.process.stdout in readable:
                self._receive()
                excess = len(self.buffer) - backlog
                if excess > 0:
                    del self.buffer[:excess + excess % 2]
            if output in readable:
                return output.readline()
        return None

    def utterance(self, shared, active):
        preroll = deque(maxlen=8)
        speech = bytearray()
        quiet = voiced = onset = sound_hold = 0
        while active():
            frame = self.block(active)
            if frame is None:
                return None
            samples = array.array("h",frame)
            mean = sum(map(abs,samples)) / len(samples)
            if len(self.initial_levels) < 12:
                self.initial_levels.append(mean)
                if len(self.initial_levels) == 12:
                    self.noise = max(25.0, sorted(self.initial_levels)[3])
                preroll.append(frame)
                put(shared,STATUS,QUIET)
                continue
            gate = max(170.0, self.noise * 2.1 + 45)
            speaking = mean >= (gate if not speech else gate * .72)
            sound_hold = 8 if speaking else max(0,sound_hold - 1)
            put(shared,STATUS,SOUND if sound_hold else QUIET)
            if not speech:
                onset = onset + 1 if speaking else 0
                if onset >= 3:
                    speech.extend(b"".join(preroll))
                    speech.extend(frame)
                    voiced = onset
                else:
                    preroll.append(frame)
                    if not speaking:
                        self.noise = .97 * self.noise + .03 * mean
                continue

            speech.extend(frame)
            voiced += int(speaking)
            quiet = 0 if speaking else quiet + 1
            if quiet >= 19 or len(speech) >= BLOCK * 180:
                if voiced >= 7:
                    return speech
                speech.clear()
                voiced = quiet = onset = 0
                preroll.clear()
        return None


def serve(shared, stop, decoder, model, source, debug=False):
    seq = 0
    while not stop.wait(.05):
        token = get(shared, REQUEST)
        if not token:
            continue

        def active():
            return not stop.is_set() and get(shared, REQUEST) == token

        put(shared, STATUS, STARTING)
        engine = None
        mic = None
        try:
            engine = subprocess.Popen([str(decoder), str(model)], stdin=subprocess.PIPE,
                                      stdout=subprocess.PIPE)
            ready = read(engine.stdout, active)
            if ready is None:
                continue
            if ready != b"READY\n":
                raise RuntimeError("host Whisper could not initialize the model")
            put(shared, STATUS, READY)
            mic = Microphone(source)
            while active():
                pcm = mic.utterance(shared,active)
                if pcm is None:
                    break
                put(shared, STATUS, DECODING)
                engine.stdin.write(struct.pack("<I",len(pcm) // 2))
                engine.stdin.write(pcm)
                engine.stdin.flush()
                text = mic.read_during_decode(engine.stdout,active)
                if text is None or not active():
                    break
                if not text:
                    raise RuntimeError("host Whisper decoder exited")
                payload = text.strip()[:TEXT_BYTES - 1]
                if debug:
                    print(f"Host voice transcript: {payload.decode(errors='replace')!r}",flush=True)
                if not payload:
                    payload = b"-"  # Report a completed decode with no recognized text.
                put(shared, SEQUENCE, seq + 1)
                shared[TEXT:TEXT + TEXT_BYTES] = payload.ljust(TEXT_BYTES,b"\0")
                seq = ((seq + 2) & 0xffffffff) or 2
                put(shared, SEQUENCE, seq)
                put(shared, STATUS, READY)
        except (OSError, RuntimeError) as exc:
            print(f"Host voice: {exc}", flush=True)
            put(shared, STATUS, ERROR)
            while active():
                stop.wait(.05)
        finally:
            if mic:
                mic.close()
            stop_process(engine)
            if engine:
                engine.stdin.close()
                engine.stdout.close()
            put(shared, STATUS, 0)
