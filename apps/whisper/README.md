# Whisper for SpiceOS

This CPU-only prototype targets the CHERI pure-capability toolchain and converts
a prerecorded WAV to text on the serial console. It accepts mono PCM16 at
16 kHz for up to 60 seconds. The pinned v1.5.4 port executes Whisper serially
and does not compile `std::thread`, OpenMP or llamafile. Text prompts are unavailable in this build.

Build the existing newlib C++ runtime, then build Whisper from the
[v1.5.4 source archive](https://codeload.github.com/ggml-org/whisper.cpp/tar.gz/refs/tags/v1.5.4).

```sh
make newlib-cxx
python3 tools/build_whisper.py v1.5.4.tar.gz
```

The default 16 MiB image is too small for the
[quantized tiny English model](https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-tiny.en-q5_1.bin).
With QEMU stopped, use a separate SpiceFS image with room for the model and
Workbench. The example creates a new 80 MiB image.

```sh
truncate -s 80M qemu-whisper.img
python3 tools/install_whisper.py qemu-whisper.img ggml-tiny.en-q5_1.bin input.wav
make run DISK_IMAGE=qemu-whisper.img
```

For a voice-only image, the installer can fetch the official pre-converted
Tiny English Q5_1 model and verify its SHA-256 before installing it:

```sh
truncate -s 80M qemu-whisper.img
python3 tools/install_whisper.py qemu-whisper.img --download-tiny
```

Use a fresh image or an existing image already large enough for the model.
The SpiceOS guest is pinned to whisper.cpp v1.5.4. For Large-v3-turbo, use a
newer whisper.cpp on the host. Its model file and inference memory are
substantially larger than Tiny English, even when quantized.

From SpiceShell, launch the program and read the transcript in the serial
console. The current newlib loader supports one transcription per boot for
this resident program.

```text
RUN /System/whisper /Whisper/model.bin /Whisper/input.wav
```

## Voice control

For a voice-only install, omit `input.wav` from the installer command above.
Select **Voice Control** from the Workbench menu to enable microphone capture.
Once the model is ready, say **Hey Spice**, **Hi Spice**, or **Okay Spice** and wait for
**Spice heard you · say a command**. Then say **Notepad** to open Workbench Notes.
For a single phrase, say **Okay Spice, open Notepad**. Other commands include **Open browser**, **Volume up**,
**Volume down**, **Mute**, **Unmute**, **Toggle playback**, **Start gestures**,
or **Stop gestures**. You can also say
the wake phrase and command together, for example **Hey Spice, volume up**.
Spoken **Swipe left** and **Swipe right** select the previous or next item.
**Rotate clockwise** and **Rotate anticlockwise** change volume. **Swipe up**
and **Swipe down** control mirroring while gestures are active and an external
display is configured. The serial console reports Whisper decode time and logs
hand gesture recognition separately.
Select **Voice Control** again to switch the microphone off. Recognition runs locally and captured
samples stay in memory.

Each recognized command runs the desktop action chosen in **Settings › Voice Control**.
The panel lists every command phrase with an action dropdown (including **Disabled**) plus a
**Test** button. **Save** stores the mapping per user in `/ENVARC/sys/voice-<account>`;
**Reset defaults** restores the built-in bindings. Phrase recognition itself is unchanged.

Choose the host's default recording input before starting QEMU. On hosts with
PulseAudio-compatible audio, select the PulseAudio backend with
`make run DISK_IMAGE=qemu-whisper.img QEMU_AUDIO_BACKEND=pa,id=snd0`.
If QEMU selects a different input, run `pactl list short sources` on the host
and add `,in.name=SOURCE_NAME` to the backend setting. Pick the physical
microphone source.

The voice service keeps the model loaded until reboot. Use either the voice
service or the WAV CLI in a boot session. Interactive recognition latency under
CHERI QEMU is unverified.

### Voice decoding on the Ubuntu host

For a QEMU guest, build the native CPU worker from the prepared Whisper sources:

```sh
sh tools/build_whisper_host.sh
```

Add `--voice-model /path/to/ggml-tiny.en-q5_1.bin` to the camera feeder command.
For the Notepad command, the host can also use
[`ggml-base.en-q5_1.bin`](https://huggingface.co/ggerganov/whisper.cpp/blob/main/ggml-base.en-q5_1.bin).
In a test with four synthetic voices, Base English recognized **Okay Spice, open Notepad**
in all four recordings.
Optionally add `--voice-source SOURCE_NAME` to select the host microphone shown
by `pactl list short sources`. On **Voice Control** activation, the feeder uses
`parec` to capture and decode on Ubuntu. Only the transcript and capture status
are sent to Workbench. The host microphone stays open while Voice Control is
enabled and closes when you turn it off. After the wake phrase, an unclear
fragment leaves the command window open so you can retry. Add `--voice-debug`
to print recognized phrases to the feeder's local terminal for troubleshooting. Speech can run with the camera off. **Clap Gestures**
continues to use the guest microphone. A feeder without a host voice model
continues to use the guest Whisper implementation.

## Camera gestures in QEMU

Start the host feeder with a new mailbox path, then pass that path to QEMU.
Use a V4L2 capture device or a local video clip. A clip loops while the camera
is active.

```sh
python3 tools/qemu_camera.py /tmp/spiceos-camera.shm /dev/video0
make run DISK_IMAGE=qemu-whisper.img CAMERA_SHM=/tmp/spiceos-camera.shm QEMU_AUDIO_BACKEND=pa,id=snd0
```

### Pretrained recognition on Ubuntu

Install MediaPipe in a host virtual environment and download Google's model once:

```sh
python3 -m venv build/mediapipe-venv
build/mediapipe-venv/bin/python -m pip install mediapipe
mkdir -p build/mediapipe-models
curl -fL -o build/mediapipe-models/gesture_recognizer.task \
  https://storage.googleapis.com/mediapipe-models/gesture_recognizer/gesture_recognizer/float16/1/gesture_recognizer.task
```

Run the feeder with the model and an unused mailbox path:

```sh
build/mediapipe-venv/bin/python tools/qemu_camera.py \
  /tmp/spiceos-camera-mediapipe.shm /dev/video0 \
  --gesture-model build/mediapipe-models/gesture_recognizer.task
```

Use the same path for `CAMERA_SHM` when starting QEMU. The feeder runs the model
locally on 320 × 240 color frames and still provides grayscale frames to
`camera.device`. It uses the pretrained open-palm and fist labels and tracks
the palm for swipes and a pointed index fingertip for circles. Pause briefly between movements. A held pose fires once until you change it
or move your hand out of frame. Add `--preview` to show a local window with the
detected hand landmarks while the camera is active. Workbench's Cam button
also shows whether the model sees a hand or recognizes a palm, fist, or
pointing pose. The plain feeder command uses the guest's
grayscale recognizer.

Click **Cam off** in the Workbench top bar to start gestures directly. Click it
again to stop the camera, or wait for the 30-second recognition session to end.
The microphone can stay off. To use the microphone instead, select **Clap
Gestures** in the Workbench menu for microphone-triggered gestures
without loading the speech model. In **Voice Control** mode, say **Hey Spice,
start gestures** or **Okay Spice, start gestures** to open the camera. Say
**Hey Spice, stop gestures** to close it early. The wake phrase alone opens
the command window. For clap activation, use **Clap Gestures**, wait for the
ready message, then clap twice about
a quarter-second apart. A pair has 200–640 ms between onsets. The camera stays open for up to 30 seconds after frames start arriving. With MediaPipe, wait for **Cam no hand** or **Cam hand**. With the plain feeder,
keep your hand out of view until **Cam live** while Workbench samples the background. Use one hand against a still background. Hold your
palm upright with fingers spread until its banner appears. After a swipe, pause
at the endpoint or move your hand out of the frame. Clear the frame between
gestures. Live webcam frames are mirrored so your right is swipe right. Select the active menu item again to turn the microphone off
and close the camera.

The top bar shows **Mic listening** once the guest receives audio samples and
shows **Mic silent** if the stream has supplied only zero samples, and briefly
shows **Mic sound** for a louder signal. A single detected clap gets its own
banner.
After a start command or two claps, **Cam waiting** means capture has been requested and **Cam live**
means the first frame reached Workbench. Workbench shows the result of each gesture. The same result appears in the serial log.

| Gesture | Action |
| --- | --- |
| Swipe left or right | Select the previous or next Files icon, or play the previous or next track in the active MOD, MP3 or video playlist |
| Trace a circle with one finger | Clockwise raises system volume and anticlockwise lowers it |
| Hold a closed fist | Mute system audio |
| Hold up a flat hand with fingers spread | Pause or resume the active player, or start its selected track |
| Swipe up or down | Start or stop mirroring to the configured external display |

For visual mirroring, add `--cast-display :0.1 --qmp /tmp/spiceos-camera.qmp`
to the feeder command and `CAMERA_QMP=/tmp/spiceos-camera.qmp` to `make run`.
Replace `:0.1` with the X display serving the external screen.
The host uses FFplay to display the guest desktop fullscreen. Audio continues
through the configured QEMU audio backend. When done, stop the feeder and
remove its mailbox file before reusing the same path.


For CHERI QEMU on a host with several CPU cores, the current safe configuration
still uses one TCG execution thread for the guest harts. You can use the
existing private emulator with a shorter hart scheduling interval:

```sh
make qemu-low-latency
make run DISK_IMAGE=build/qemu-whisper-ready.img \
  QEMU_SYSTEM="$PWD/build/qemu-low-latency/qemu-system-riscv64xcheri" \
  CAMERA_SHM=/tmp/spiceos-camera-live.shm QEMU_AUDIO_BACKEND=pa,id=snd0
```
