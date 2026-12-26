"""Driver drowsiness detector (reference version written from the project report).

Install:  pip install opencv-python mediapipe==0.10.14 pyserial
Run:      python drowsiness_detector.py COM5     (your ESP32 port)
          python drowsiness_detector.py          (camera only, no ESP32)
Keys:     q = quit, c = recalibrate
"""
import math
import sys
import time

import cv2
import mediapipe as mp
import serial

RIGHT_EYE = [33, 160, 158, 133, 153, 144]
LEFT_EYE = [362, 385, 387, 263, 373, 380]

DEFAULT_EAR = 0.20      # eyes closed below this
MAR_LIMIT = 0.50        # yawning above this
NOD_LIMIT = 15.0        # degrees of forward head tilt
EYES_SECONDS = 1.5
YAWN_SECONDS = 1.0
NOD_SECONDS = 0.8
COOLDOWN = 5.0          # gap between warnings
CALIBRATION_SECONDS = 3.0


def distance(a, b):
    return math.hypot(a[0] - b[0], a[1] - b[1])


def eye_ratio(points, eye):
    p1, p2, p3, p4, p5, p6 = [points[i] for i in eye]
    return (distance(p2, p6) + distance(p3, p5)) / (2 * distance(p1, p4) + 1e-6)


def mouth_ratio(points):
    return distance(points[13], points[14]) / (distance(points[61], points[291]) + 1e-6)


def head_pitch(points):
    forehead, chin = points[10], points[152]
    return math.degrees(math.atan2(chin[2] - forehead[2], chin[1] - forehead[1]))


def held(timers, name, active, seconds, now):
    """True once a condition has stayed active for the given time."""
    if not active:
        timers.pop(name, None)
        return False
    return now - timers.setdefault(name, now) >= seconds


def main():
    esp = serial.Serial(sys.argv[1], 115200, timeout=0) if len(sys.argv) > 1 else None
    camera = cv2.VideoCapture(0)
    if not camera.isOpened():
        sys.exit("Camera not found")

    mesh = mp.solutions.face_mesh.FaceMesh(max_num_faces=1, refine_landmarks=True)
    timers, samples = {}, []
    calibrating_since = None
    ear_limit, base_pitch = DEFAULT_EAR, None
    last_warning = 0.0

    while True:
        ok, frame = camera.read()
        if not ok:
            break
        now = time.time()
        height, width = frame.shape[:2]
        result = mesh.process(cv2.cvtColor(frame, cv2.COLOR_BGR2RGB))
        status = "No face"

        if result.multi_face_landmarks:
            face = result.multi_face_landmarks[0].landmark
            points = [(p.x * width, p.y * height, p.z * width) for p in face]
            ear = (eye_ratio(points, LEFT_EYE) + eye_ratio(points, RIGHT_EYE)) / 2
            mar = mouth_ratio(points)
            pitch = head_pitch(points)

            if base_pitch is None:
                calibrating_since = calibrating_since or now
                samples.append((ear, pitch))
                status = "Calibrating: look ahead, eyes open"
                if now - calibrating_since >= CALIBRATION_SECONDS:
                    ears = sorted(s[0] for s in samples)
                    pitches = sorted(s[1] for s in samples)
                    ear_limit = ears[len(ears) // 2] * 0.7
                    base_pitch = pitches[len(pitches) // 2]
            else:
                change = pitch - base_pitch
                closed = held(timers, "eyes", ear < ear_limit, EYES_SECONDS, now)
                yawn = held(timers, "yawn", mar > MAR_LIMIT, YAWN_SECONDS, now)
                nod = held(timers, "nod", change > NOD_LIMIT, NOD_SECONDS, now)

                status = f"EAR {ear:.2f}  MAR {mar:.2f}  Pitch {change:+.0f}"
                if closed or yawn or nod:
                    reason = "EYES CLOSED" if closed else "YAWNING" if yawn else "HEAD NOD"
                    status = "DROWSY: " + reason
                    if now - last_warning >= COOLDOWN:
                        last_warning = now
                        print("DROWSY", reason)
                        if esp:
                            esp.write(b"DROWSY\n")
        else:
            timers.clear()

        if esp and esp.in_waiting:
            print(esp.read(esp.in_waiting).decode(errors="ignore"), end="")

        colour = (0, 0, 255) if status.startswith("DROWSY") else (0, 255, 0)
        cv2.putText(frame, status, (10, 30), cv2.FONT_HERSHEY_SIMPLEX, 0.7, colour, 2)
        cv2.imshow("Drowsiness detector", frame)

        key = cv2.waitKey(1) & 0xFF
        if key == ord("q"):
            break
        if key == ord("c"):
            base_pitch, calibrating_since = None, None
            samples.clear()
            timers.clear()

    camera.release()
    cv2.destroyAllWindows()
    if esp:
        esp.close()


if __name__ == "__main__":
    main()
