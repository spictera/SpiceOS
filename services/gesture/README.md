# Gesture recognition

Workbench links [`gesture.c`](../gesture.c) and owns the `GestureService`
state. `GestureStart` opens unit 0 of `camera.device`, `GesturePoll` polls
for frames or host recognition results, and `GestureStop` releases the
camera. `GestureMirror` controls the host camera preview where supported.

With the guest recognizer, successive grayscale frames are compared with
a calibrated background to track motion. With QEMU's host recognition
bridge, Workbench consumes gesture and tracking results from the camera
device. Workbench maps the returned actions to desktop navigation, playback,
volume, mute, and preview controls.

Use the Workbench **Cam** button to start or stop capture. The
[QEMU camera guide](../../apps/whisper/README.md#camera-gestures-in-qemu)
covers the host feed and recognition setup.
