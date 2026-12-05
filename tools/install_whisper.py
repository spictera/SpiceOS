#!/usr/bin/env python3
"""Install the native Whisper executable, model and optional input WAV on SpiceFS."""
import argparse
import hashlib
from pathlib import Path
import struct
from urllib.request import urlopen

from install_workbench import install_entries


TINY_NAME = "ggml-tiny.en-q5_1.bin"
TINY_URL = "https://huggingface.co/ggerganov/whisper.cpp/resolve/main/" + TINY_NAME
TINY_SHA256 = "c77c5766f1cef09b6b7d47f21b546cbddd4157886b3b5d6d4f709e91e66c7c2b"
TINY_BYTES = 32166155


def download_tiny():
    with urlopen(TINY_URL, timeout=60) as response:
        model = response.read(TINY_BYTES + 1)
    if len(model) != TINY_BYTES or hashlib.sha256(model).hexdigest() != TINY_SHA256:
        raise ValueError("Downloaded Tiny English model failed size or SHA-256 verification")
    return model


def check_model(model):
    if len(model) < 48 or model[:4] != b"lmgg":
        raise ValueError("Expected a pre-converted whisper.cpp GGML .bin model")
    audio_layers = struct.unpack_from("<I", model, 20)[0]
    text_layers = struct.unpack_from("<I", model, 36)[0]
    if audio_layers == 32 and text_layers == 4:
        raise ValueError("Large-v3-turbo needs a newer whisper.cpp runtime. Use --download-tiny for SPICEOS.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('disk', type=Path)
    parser.add_argument('model', nargs='?', type=Path)
    parser.add_argument('--download-tiny', action='store_true', help='Download and verify the Tiny English Q5_1 model')
    parser.add_argument('wav', nargs='?', type=Path)
    parser.add_argument('--program', type=Path, default=Path('build/whisper/whisper.bin'))
    args = parser.parse_args()
    if not args.disk.is_file():
        parser.error('provide an existing SpiceFS image large enough for the model')
    if bool(args.model) == args.download_tiny:
        parser.error('provide a model path or select --download-tiny')
    try:
        if args.download_tiny:
            if args.disk.stat().st_size < TINY_BYTES:
                parser.error('the image is too small for the Tiny model. Use a fresh 80 MiB image.')
            model = download_tiny()
        else:
            with args.model.open('rb') as source:
                check_model(source.read(48))
                source.seek(0)
                if args.model.stat().st_size > args.disk.stat().st_size:
                    parser.error('the model is larger than the target disk image')
                model = source.read()
    except (OSError, ValueError) as exc:
        parser.error(str(exc))
    entries = [
        ('System', None),
        ('System/whisper', args.program.read_bytes()),
        ('Whisper', None),
        ('Whisper/model.bin', model),
    ]
    if args.wav:
        entries.append(('Whisper/input.wav', args.wav.read_bytes()))
    install_entries(args.disk, entries)


if __name__ == '__main__':
    main()
