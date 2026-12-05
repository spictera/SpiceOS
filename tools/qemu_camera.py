#!/usr/bin/env python3
"""Feed the guest camera and optionally mirror QEMU to an external X display."""
import argparse
import json
import mmap
import os
from pathlib import Path
import shutil
import socket
import struct
import subprocess
import tempfile
import threading
import time

BYTES = 80 * 60
MAILBOX = 8192
GESTURE_STATUS = MAILBOX - 20
GESTURE_AVAILABLE = MAILBOX - 16
GESTURE_EVENT = MAILBOX - 12
MIRROR_AVAILABLE = MAILBOX - 8
MIRROR_REQUEST = MAILBOX - 4


def get(shared, offset):
    return struct.unpack_from("<I", shared, offset)[0]


def put(shared, offset, value):
    struct.pack_into("<I", shared, offset, value)


def capture_frames(shared, path, stop, recognizer=None):
    seq = event_seq = 0
    webcam = path.startswith("/dev/video")
    source = ["-f", "v4l2"] if webcam else ["-re", "-stream_loop", "-1"]
    width, height = (recognizer.width, recognizer.height) if recognizer else (80, 60)
    pixel_format = "rgb24" if recognizer else "gray"
    frame_bytes = width * height * (3 if recognizer else 1)
    filters = f"fps=15,scale={width}:{height}"
    if recognizer:
        filters += (f":force_original_aspect_ratio=decrease,"
                    f"pad={width}:{height}:(ow-iw)/2:(oh-ih)/2")
    if webcam:
        filters += ",hflip"
    command = ["ffmpeg", "-nostdin", "-loglevel", "error", *source,
               "-i", path, "-an", "-vf", filters,
               "-pix_fmt", pixel_format, "-f", "rawvideo", "pipe:1"]
    while not stop.wait(.05):
        if not get(shared, 4):
            continue
        if recognizer:
            recognizer.reset()
        with tempfile.TemporaryFile() as errors, subprocess.Popen(
                command, stdout=subprocess.PIPE, stderr=errors) as capture:
            try:
                while not stop.is_set() and get(shared, 4):
                    frame = capture.stdout.read(frame_bytes)
                    if len(frame) != frame_bytes:
                        if stop.is_set() or not get(shared, 4):
                            break
                        errors.seek(0)
                        detail = errors.read().decode(errors="replace").strip()
                        raise SystemExit(detail or "Camera input ended")
                    action = None
                    if recognizer:
                        frame, action = recognizer.process(frame, time.monotonic())
                    if not get(shared, 4):
                        break
                    put(shared, 0, seq + 1)
                    shared[8:8 + BYTES] = frame
                    seq = ((seq + 2) & 0xffffffff) or 2
                    put(shared, 0, seq)
                    if recognizer:
                        put(shared, GESTURE_STATUS, int(recognizer.status))
                    if action is not None:
                        event_seq = (event_seq + 1) & 0xffffff or 1
                        put(shared, GESTURE_EVENT, (event_seq << 8) | int(action))
            finally:
                put(shared, 0, seq + 1)
                shared[8:8 + BYTES] = bytes(BYTES)
                put(shared, 0, 0)
                if recognizer:
                    put(shared, GESTURE_STATUS, 0)
                    recognizer.close_session()
                if capture.poll() is None:
                    capture.terminate()


def qmp_command(stream, name, arguments=None):
    request = {"execute": name}
    if arguments is not None:
        request["arguments"] = arguments
    stream.write(json.dumps(request).encode() + b"\n")
    while True:
        line = stream.readline()
        if not line:
            raise ConnectionError("QEMU disconnected")
        response = json.loads(line)
        if "error" in response:
            raise ConnectionError(str(response["error"]))
        if "return" in response:
            return response["return"]


def play_mirror(shared, stop, stream, screenshot, display):
    env = dict(os.environ, DISPLAY=display, SDL_VIDEODRIVER="x11")
    command = ["ffplay", "-loglevel", "error", "-fs", "-f", "image2pipe",
               "-framerate", "10", "-probesize", "32", "-analyzeduration", "0",
               "-vcodec", "ppm", "-i", "pipe:0", "-an"]
    with subprocess.Popen(command, stdin=subprocess.PIPE, env=env) as viewer:
        pipe = viewer.stdin.fileno()
        os.set_blocking(pipe, False)
        try:
            while not stop.is_set() and get(shared, MIRROR_REQUEST):
                start = time.monotonic()
                qmp_command(stream, "screendump", {"filename": str(screenshot)})
                frame = memoryview(screenshot.read_bytes())
                while frame and not stop.is_set() and get(shared, MIRROR_REQUEST):
                    try:
                        frame = frame[os.write(pipe, frame):]
                    except BlockingIOError:
                        stop.wait(.02)
                stop.wait(max(0, .1 - (time.monotonic() - start)))
        finally:
            if viewer.poll() is None:
                viewer.terminate()


def mirror(shared, qmp, display, stop):
    with tempfile.TemporaryDirectory(prefix="spiceos-mirror-") as directory:
        screenshot = Path(directory) / "frame.ppm"
        while not stop.wait(.1):
            try:
                with socket.socket(socket.AF_UNIX) as connection:
                    connection.settimeout(2)
                    connection.connect(str(qmp))
                    with connection.makefile("rwb", buffering=0) as stream:
                        if not stream.readline():
                            raise ConnectionError("QEMU disconnected")
                        qmp_command(stream, "qmp_capabilities")
                        put(shared, MIRROR_AVAILABLE, 1)
                        while not stop.wait(.1):
                            if get(shared, MIRROR_REQUEST):
                                play_mirror(shared, stop, stream, screenshot, display)
            except (FileNotFoundError, ConnectionRefusedError):
                continue
            except OSError as exc:
                if not stop.is_set():
                    print(f"External display: {exc}", flush=True)
                    stop.wait(1)
            finally:
                put(shared, MIRROR_AVAILABLE, 0)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mailbox", type=Path)
    parser.add_argument("source", help="V4L2 path or prerecorded clip")
    parser.add_argument("--cast-display", help="External X display, e.g. :0.1")
    parser.add_argument("--gesture-model", type=Path, help="Official MediaPipe Gesture Recognizer .task file")
    parser.add_argument("--voice-model", type=Path, help="Run local host Whisper with this GGML model")
    parser.add_argument("--voice-decoder", type=Path, default=Path("build/whisper-host/transcribe"))
    parser.add_argument("--voice-debug", action="store_true", help="Print recognized speech to this local terminal")
    parser.add_argument("--voice-source", help="PulseAudio/PipeWire source name for host speech")
    parser.add_argument("--preview", action="store_true", help="Show a local camera window with detected hand landmarks")
    parser.add_argument("--qmp", type=Path, help="Local QEMU QMP socket for mirroring")
    args = parser.parse_args()
    if bool(args.cast_display) != bool(args.qmp):
        parser.error("--cast-display and --qmp must be supplied together")
    if not shutil.which("ffmpeg") or (args.qmp and not shutil.which("ffplay")):
        parser.error("ffmpeg is required for capture and ffplay for mirroring")
    if args.preview and not args.gesture_model:
        parser.error("--preview requires --gesture-model")
    if args.preview and not (os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY")):
        parser.error("--preview requires a local graphical session")
    if (args.voice_source or args.voice_debug) and not args.voice_model:
        parser.error("--voice-source and --voice-debug require --voice-model")
    if args.voice_model and (not args.voice_model.is_file() or
                             not os.access(args.voice_decoder, os.X_OK) or not shutil.which("parec")):
        parser.error("Host voice requires an existing model, a built --voice-decoder and parec")
    recognizer = None
    if args.gesture_model:
        if not args.gesture_model.is_file():
            parser.error(f"Gesture model not found: {args.gesture_model}")
        try:
            from qemu_hand_gestures import MediaPipeHands
            recognizer = MediaPipeHands(args.gesture_model, preview=args.preview)
        except (ImportError, OSError, RuntimeError, ValueError) as exc:
            parser.error(f"Could not load MediaPipe gesture model: {exc}")
    def private_file(path, flags):
        return os.open(path, flags, 0o600)

    with open(args.mailbox, "x+b", opener=private_file) as backing:
        backing.truncate(MAILBOX)
        with mmap.mmap(backing.fileno(), MAILBOX) as shared:
            options = f"CAMERA_SHM={args.mailbox.resolve()}"
            if args.qmp:
                options += f" CAMERA_QMP={args.qmp.resolve()}"
            print(f"Start QEMU with {options}", flush=True)
            if recognizer:
                put(shared, GESTURE_AVAILABLE, 1)
                print("MediaPipe gesture recognition ready", flush=True)
            stop = threading.Event()
            companion = None
            voice = None
            if args.voice_model:
                from qemu_host_voice import AVAILABLE, serve

                put(shared, AVAILABLE, 1)
                print("Host Whisper available; microphone stays off until Voice Control is selected", flush=True)
                voice = threading.Thread(target=serve, args=(
                    shared, stop, args.voice_decoder.resolve(), args.voice_model, args.voice_source, args.voice_debug))
                voice.start()
            if args.qmp:
                companion = threading.Thread(target=mirror, args=(shared, args.qmp, args.cast_display, stop))
                companion.start()
            try:
                capture_frames(shared, args.source, stop, recognizer)
            except KeyboardInterrupt:
                pass
            finally:
                stop.set()
                put(shared, GESTURE_AVAILABLE, 0)
                if recognizer:
                    recognizer.close()
                if companion:
                    companion.join()
                if voice:
                    voice.join()
                    put(shared, AVAILABLE, 0)


if __name__ == "__main__":
    main()
