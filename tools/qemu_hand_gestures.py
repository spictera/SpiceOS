"""Local MediaPipe hand recognition for the QEMU camera feeder."""
from collections import deque
from enum import IntEnum
import math


class Action(IntEnum):
    # Wire values from devices/platform.camera/camera.h.
    UP = 1
    DOWN = 2
    LEFT = 3
    RIGHT = 4
    CLOCKWISE = 5
    ANTICLOCKWISE = 6
    FIST = 7
    PALM = 8


class HandStatus(IntEnum):
    UNKNOWN = 0
    MISSING = 1
    TRACKED = 2
    POINTING = 3
    PALM = 4
    FIST = 5


class HandMotion:
    def __init__(self):
        self.samples = deque()
        self.settle_until = 0
        self.blocked_pose = None
        self.neutral_since = None
        self.last_seen = None
        self.missing_since = None

    def _circle(self):
        samples = list(self.samples)
        if len(samples) < 5:
            return None
        for first in range(len(samples) - 4):
            segment = samples[first:]
            pointing = sum(sample[3] == "Pointing_Up" for sample in segment)
            if pointing < 2 or 2 * pointing < len(segment):
                continue
            path = [tip for _, _, tip, _, _ in segment]
            width = max(x for x, _ in path) - min(x for x, _ in path)
            height = max(y for _, y in path) - min(y for _, y in path)
            if min(width, height) < .036 or max(width, height) > 2.8 * min(width, height):
                continue
            if math.dist(path[0], path[-1]) > .4 * max(width, height):
                continue
            x0 = (max(x for x, _ in path) + min(x for x, _ in path)) / 2
            y0 = (max(y for _, y in path) + min(y for _, y in path)) / 2
            angles = [math.atan2(y - y0, x - x0) for x, y in path]
            turns = [math.remainder(b - a, math.tau) for a, b in zip(angles, angles[1:])]
            rotation = sum(turns)
            if abs(rotation) >= 4.8 and abs(rotation) >= .82 * sum(map(abs, turns)):
                return Action.CLOCKWISE if rotation > 0 else Action.ANTICLOCKWISE
        return None

    def _swipe(self, scale):
        if len(self.samples) < 4 or sum(pose == "Pointing_Up" for _, _, _, pose, _ in self.samples) * 2 >= len(self.samples):
            return None
        previous_time, previous_palm, *_ = self.samples[-2]
        last_time, last_palm, *_ = self.samples[-1]
        if math.dist(previous_palm,last_palm) > .012 + .04 * (last_time - previous_time):
            return None
        points = [palm for _, palm, *_ in self.samples]
        for first in range(len(points) - 3):
            path = points[first:]
            dx, dy = (b - a for a, b in zip(path[0], path[-1]))
            length = sum(math.dist(a, b) for a, b in zip(path,path[1:]))
            if max(abs(dx), abs(dy)) < max(.09, scale * .7):
                continue
            if math.hypot(dx, dy) < .78 * length:
                continue
            if abs(dx) >= 1.65 * abs(dy):
                return Action.RIGHT if dx > 0 else Action.LEFT
            if abs(dy) >= max(.13,scale) and abs(dy) >= 1.8 * abs(dx):
                return Action.DOWN if dy > 0 else Action.UP
        return None

    def update(self, now, palm=None, tip=None, pose=None, scale=0):
        if palm is None:
            if self.missing_since is None:
                self.missing_since = now
            elif now - self.missing_since >= .22:
                self.samples.clear()
                self.blocked_pose = None
                self.neutral_since = None
                self.last_seen = None
            return None
        if self.last_seen is not None and now - self.last_seen >= .45:
            self.samples.clear()
        self.missing_since = None
        self.last_seen = now
        if self.blocked_pose is not None and pose != self.blocked_pose:
            if self.neutral_since is None:
                self.neutral_since = now
            elif now - self.neutral_since >= .20:
                self.blocked_pose = None
        else:
            self.neutral_since = None
        if now < self.settle_until:
            return None
        self.samples.append((now, palm, tip, pose, scale))
        while now - self.samples[0][0] > 1.65:
            self.samples.popleft()
        action = self._circle() or self._swipe(scale)
        if not action and pose != self.blocked_pose and pose in ("Open_Palm", "Closed_Fist"):
            held = []
            for sample in reversed(self.samples):
                stamp, position, _, classified, _ = sample
                if classified != pose or math.dist(position, palm) > .028:
                    break
                held.append(stamp)
            if len(held) >= 3 and now - held[-1] >= .48:
                action = Action.PALM if pose == "Open_Palm" else Action.FIST
        if action:
            self.samples.clear()
            self.settle_until = now + .28
            self.blocked_pose = pose
            self.neutral_since = None
        return action


class MediaPipeHands:
    width = 320
    height = 240

    def __init__(self, model, preview=False):
        import mediapipe as mp
        import numpy as np

        self.mp = mp
        self.np = np
        vision = mp.tasks.vision
        options = vision.GestureRecognizerOptions(
            base_options=mp.tasks.BaseOptions(model_asset_path=str(model)),
            running_mode=vision.RunningMode.VIDEO, num_hands=1,
        )
        self.recognizer = vision.GestureRecognizer.create_from_options(options)
        self.motion = HandMotion()
        self.timestamp = -1
        self.status = HandStatus.UNKNOWN
        self.preview = None
        if preview:
            import cv2

            self.preview = cv2

    def reset(self):
        self.motion = HandMotion()
        self.status = HandStatus.UNKNOWN

    def close_session(self):
        if self.preview:
            self.preview.destroyAllWindows()

    def close(self):
        self.close_session()
        self.recognizer.close()

    @staticmethod
    def _extended(hand, base):
        joints = [(p.x, p.y, p.z) for p in hand[base:base + 4]]
        reach = math.dist(joints[0], joints[-1])
        length = sum(math.dist(a, b) for a, b in zip(joints,joints[1:]))
        return length > .02 and reach > .80 * length

    def process(self, raw, now):
        rgb = self.np.frombuffer(raw, dtype=self.np.uint8).reshape(self.height, self.width, 3)
        image = self.mp.Image(image_format=self.mp.ImageFormat.SRGB, data=rgb)
        self.timestamp = max(self.timestamp + 1, int(now * 1000))
        result = self.recognizer.recognize_for_video(image, self.timestamp)
        hand = result.hand_landmarks[0] if result.hand_landmarks else []
        if hand:
            wrist, middle = hand[0], hand[9]
            palm = ((wrist.x + middle.x) / 2, (wrist.y + middle.y) / 2)
            tip = (hand[8].x, hand[8].y)
            scale = math.dist((wrist.x, wrist.y), (middle.x, middle.y))
            category = result.gestures[0][0] if result.gestures and result.gestures[0] else None
            pose = category.category_name if category and category.score >= .65 else None
            # A finger following a circle can point sideways. The landmark
            # geometry keeps its trajectory when the upright pose label drops.
            if pose in (None, "None") and self._extended(hand, 5) and not self._extended(hand, 9):
                pose = "Pointing_Up"
            self.status = {"Pointing_Up": HandStatus.POINTING, "Open_Palm": HandStatus.PALM,
                           "Closed_Fist": HandStatus.FIST}.get(pose, HandStatus.TRACKED)
            action = self.motion.update(now, palm, tip, pose, scale)
        else:
            self.status = HandStatus.MISSING
            action = self.motion.update(now)
        if self.preview:
            cv2 = self.preview
            frame = cv2.cvtColor(rgb, cv2.COLOR_RGB2BGR)
            frame = cv2.resize(frame, (640, 480))
            for p in hand:
                cv2.circle(frame, (round(p.x * 640), round(p.y * 480)), 3, (60, 240, 90), -1)
            text = self.status.name.title() if hand else "No hand detected"
            if self.motion.blocked_pose is not None:
                text += " - hold or move for next gesture"
            cv2.putText(frame, text, (12, 29), cv2.FONT_HERSHEY_SIMPLEX,
                        .61, (60, 240, 90), 2, cv2.LINE_AA)
            cv2.imshow("SPICEOS gesture camera", frame)
            cv2.waitKey(1)
        pixels = rgb.astype(self.np.uint16)
        gray = (77*pixels[:,:,0] + 150*pixels[:,:,1] + 29*pixels[:,:,2]) >> 8
        reduced = gray.reshape(60, 4, 80, 4).sum(axis=(1,3)) >> 4
        return reduced.astype(self.np.uint8).tobytes(), action
