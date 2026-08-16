"""
CatHunter Turret — Laptop YOLO Cat Detector + Turret Controller

Grabs the MJPEG stream from the camera board, runs YOLOv8-nano,
sends detections and manual commands via UDP to the camera board
which bridges them over UART to the C3 control board.

Sends a Telegram photo when the pump fires.

Usage:
    pip install ultralytics opencv-python requests
    python detect.py --ip <camera-board-IP>

Controls:
    Arrow keys = aim turret (pan/tilt)
    Space      = fire pump
    x          = stop pump
    s          = toggle sweep mode
    p          = pause/resume YOLO detection
    c          = screenshot
    q          = quit
    Mouse click = aim at that point in the frame
"""

import argparse
import socket
import threading
import time
import os
import cv2
import numpy as np
import requests
from ultralytics import YOLO

# COCO class 15 = cat
CAT_CLASS_ID = 15
CONFIDENCE_THRESHOLD = 0.5
UDP_PORT = 4210

# Turret servo limits (must match control_main.cpp)
PAN_MIN, PAN_MAX, PAN_CENTER = 35, 145, 90
TILT_MIN, TILT_MAX, TILT_CENTER = 15, 90, 65

# Aim step sizes for keyboard
PAN_STEP = 10
TILT_STEP = 3


class FreshFrame:
    """Requests-based MJPEG reader — more reliable than cv2.VideoCapture for ESP32 streams."""

    def __init__(self, url):
        self.url = url
        self.frame = None
        self.stopped = False
        self.connected = False
        self.last_error = None
        self.lock = threading.Lock()
        self.session = requests.Session()
        self.session.trust_env = False
        self.t = threading.Thread(target=self._reader, daemon=True)
        self.t.start()

    def _reader(self):
        while not self.stopped:
            try:
                r = self.session.get(
                    self.url,
                    stream=True,
                    timeout=(5, 15),
                    headers={"Connection": "close"},
                )
                r.raise_for_status()
                self.connected = True
                self.last_error = None
                print("Stream connected.")
                buf = b''
                for chunk in r.iter_content(chunk_size=4096):
                    if self.stopped:
                        break
                    buf += chunk
                    start = buf.find(b'\xff\xd8')
                    end   = buf.find(b'\xff\xd9')
                    if start != -1 and end != -1 and end > start:
                        jpg = buf[start:end + 2]
                        buf = buf[end + 2:]
                        frame = cv2.imdecode(np.frombuffer(jpg, np.uint8), cv2.IMREAD_COLOR)
                        if frame is not None:
                            with self.lock:
                                self.frame = frame
                r.close()
                self.connected = False
            except Exception as e:
                self.connected = False
                self.last_error = e
                if not self.stopped:
                    print(f"Stream lost — reconnecting... ({e})")
                    with self.lock:
                        self.frame = None
                    time.sleep(1)

    def get(self):
        with self.lock:
            return self.frame

    def stop(self):
        self.stopped = True
        self.session.close()


def send_telegram_photo(frame, token, chat_id, caption="Cat detected!"):
    """Send a JPEG frame to Telegram as a photo message."""
    try:
        _, jpg = cv2.imencode('.jpg', frame)
        url = f"https://api.telegram.org/bot{token}/sendPhoto"
        files = {"photo": ("cat.jpg", jpg.tobytes(), "image/jpeg")}
        data = {"chat_id": chat_id, "caption": caption}
        r = requests.post(url, files=files, data=data, timeout=10)
        if r.status_code == 200:
            print("Telegram photo sent!")
        else:
            print(f"Telegram failed: {r.status_code}")
    except Exception as e:
        print(f"Telegram error: {e}")


def main():
    parser = argparse.ArgumentParser(description="CatHunter Turret YOLO + Controls")
    parser.add_argument("--ip", required=True, help="Camera board IP address")
    parser.add_argument("--model", default="yolov8n.pt", help="YOLO model")
    parser.add_argument("--stream-port", type=int, default=81, help="MJPEG stream port")
    parser.add_argument("--conf", type=float, default=0.5, help="Confidence threshold")
    parser.add_argument("--tg-token", default=None, help="Telegram bot token")
    parser.add_argument("--tg-chat", default=None, help="Telegram chat ID")
    args = parser.parse_args()

    stream_url = f"http://{args.ip}:{args.stream_port}/"
    print(f"Stream: {stream_url}")

    # Start stream connection immediately (runs in background thread)
    stream = FreshFrame(stream_url)

    # Load model while stream connects in parallel
    model = YOLO(args.model)
    print(f"Model: {args.model}")

    # UDP socket — sends to camera board, which bridges to C3 via UART
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    target_ip = None
    for attempt in range(15):
        try:
            target_ip = socket.gethostbyname(args.ip)
            break
        except socket.gaierror:
            print(f"DNS resolve failed, retrying ({attempt+1}/15)...")
            time.sleep(2)
    if target_ip is None:
        print("ERROR: Could not resolve camera hostname. Check IP/mDNS.")
        return
    target = (target_ip, UDP_PORT)
    print(f"UDP target: {target}")

    def send_cmd(cmd):
        sock.sendto(f"{cmd}\n".encode(), target)

    # Turret state tracking (local estimate)
    pan = PAN_CENTER
    tilt = TILT_CENTER
    pump_active = False
    sweeping = False
    print("Stream reader started.")
    print("Controls: arrows=aim  space=fire  x=stop  s=sweep  p=pause  c=capture  q=quit")
    print("Click on video to aim at that point.")

    os.makedirs("captures", exist_ok=True)
    paused = False
    last_send = 0
    last_tg_send = 0
    frame_count = 0

    # Mouse click handler — aim at clicked point
    def on_mouse(event, mx, my, flags, param):
        nonlocal pan, tilt
        if event == cv2.EVENT_LBUTTONDOWN:
            # Map pixel to servo angles (same math as control_main.cpp)
            cx = mx / 640.0
            cy = my / 480.0
            pan = int(PAN_MIN + cx * (PAN_MAX - PAN_MIN))
            tilt = int(TILT_MIN + cy * (TILT_MAX - TILT_MIN))
            send_cmd(f"AIM:{pan},{tilt}")
            print(f"Aim: pan={pan} tilt={tilt}")

    cv2.namedWindow("CatHunter Turret")
    cv2.setMouseCallback("CatHunter Turret", on_mouse)

    while True:
        frame = stream.get()
        if frame is None:
            blank = np.zeros((480, 640, 3), np.uint8)
            cv2.putText(blank, "Reconnecting...", (200, 240),
                        cv2.FONT_HERSHEY_SIMPLEX, 1.2, (0, 255, 0), 2)
            cv2.imshow("CatHunter Turret", blank)
            cv2.waitKey(1)
            time.sleep(0.01)
            continue

        frame_count += 1
        # Camera is mounted upside down — flip 180
        frame = cv2.flip(frame, -1)
        display = frame.copy()

        if not paused:
            results = model(frame, verbose=False, classes=[CAT_CLASS_ID])
            cat_found = False

            for r in results:
                for box in r.boxes:
                    conf = float(box.conf[0])
                    if conf < args.conf:
                        continue

                    x1, y1, x2, y2 = map(int, box.xyxy[0])
                    w, h = x2 - x1, y2 - y1

                    # Green bounding box
                    cv2.rectangle(display, (x1, y1), (x2, y2), (0, 255, 0), 2)
                    cv2.putText(display, f"CAT {conf:.0%}", (x1, y1 - 10),
                                cv2.FONT_HERSHEY_SIMPLEX, 0.7, (0, 255, 0), 2)

                    # Send detection (throttled to 5/sec)
                    now = time.time()
                    if now - last_send > 0.2:
                        msg = f"CAT:{x1},{y1},{w},{h},{int(conf * 100)}"
                        send_cmd(msg)
                        last_send = now
                        print(f"[{frame_count}] {msg}")

                    # Telegram photo on fire (conf >= 70%, big box, once per 30s)
                    box_area = (w * h) / (640.0 * 480.0)
                    if (conf >= 0.70 and box_area > 0.05
                            and args.tg_token and args.tg_chat
                            and now - last_tg_send > 30):
                        last_tg_send = now
                        pump_active = True
                        # Send in background thread so it doesn't block YOLO
                        tg_frame = frame.copy()
                        threading.Thread(
                            target=send_telegram_photo,
                            args=(tg_frame, args.tg_token, args.tg_chat,
                                  f"Cat detected! conf={conf:.0%}"),
                            daemon=True
                        ).start()

                    cat_found = True

            if not cat_found and time.time() - last_send > 1.0:
                send_cmd("NOCAT")
                last_send = time.time()
                pump_active = False

        # ── HUD overlay ──────────────────────────────────────────
        h_frame, w_frame = display.shape[:2]

        # Crosshair at center
        cx, cy = w_frame // 2, h_frame // 2
        cv2.line(display, (cx - 15, cy), (cx + 15, cy), (0, 0, 255), 1)
        cv2.line(display, (cx, cy - 15), (cx, cy + 15), (0, 0, 255), 1)

        # Status bar (top)
        status = "PAUSED" if paused else ("SWEEP" if sweeping else "ACTIVE")
        pump_str = " | PUMP ON" if pump_active else ""
        cv2.putText(display, f"[{status}] Pan:{pan} Tilt:{tilt}{pump_str}",
                    (10, 25), cv2.FONT_HERSHEY_SIMPLEX, 0.55, (255, 255, 255), 1)

        # Controls hint (bottom)
        cv2.putText(display, "arrows:aim  space:fire  x:stop  s:sweep  click:aim",
                    (10, h_frame - 10), cv2.FONT_HERSHEY_SIMPLEX, 0.4, (150, 150, 150), 1)

        cv2.imshow("CatHunter Turret", display)

        # ── Keyboard controls ────────────────────────────────────
        # Use waitKeyEx for proper arrow key codes on Windows
        key = cv2.waitKeyEx(1)

        if key != -1:
            print(f"KEY: {key}")

        if key == ord('q'):
            break

        elif key == 2424832 or key == 81:  # Left arrow
            pan = min(pan + PAN_STEP, PAN_MAX)
            send_cmd(f"AIM:{pan},{tilt}")
            print(f"LEFT → AIM:{pan},{tilt}")

        elif key == 2555904 or key == 83:  # Right arrow
            pan = max(pan - PAN_STEP, PAN_MIN)
            send_cmd(f"AIM:{pan},{tilt}")
            print(f"RIGHT → AIM:{pan},{tilt}")

        elif key == 2490368 or key == 82:  # Up arrow
            tilt = max(tilt - TILT_STEP, TILT_MIN)
            send_cmd(f"AIM:{pan},{tilt}")
            print(f"UP → AIM:{pan},{tilt}")

        elif key == 2621440 or key == 84:  # Down arrow
            tilt = min(tilt + TILT_STEP, TILT_MAX)
            send_cmd(f"AIM:{pan},{tilt}")
            print(f"DOWN → AIM:{pan},{tilt}")

        elif key == 32:  # Space = fire
            send_cmd("FIRE")
            pump_active = True
            print("FIRE!")

        elif key == ord('x'):  # x = stop
            send_cmd("STOP")
            pump_active = False
            sweeping = False
            print("STOP")

        elif key == ord('s'):  # s = sweep
            sweeping = not sweeping
            if sweeping:
                send_cmd("SWEEP")
                print("Sweep ON")
            else:
                send_cmd("STOP")
                print("Sweep OFF")

        elif key == ord('r'):  # r = force reconnect
            print("Forcing reconnect...")
            stream.stop()
            stream = FreshFrame(stream_url)
            print("Reconnected")

        elif key == ord('p'):
            paused = not paused
            print(f"Detection {'paused' if paused else 'resumed'}")

        elif key == ord('c'):
            path = f"captures/turret_{int(time.time())}.jpg"
            cv2.imwrite(path, frame)
            print(f"Saved: {path}")

    stream.stop()
    cv2.destroyAllWindows()
    sock.close()
    print("Done.")


if __name__ == "__main__":
    main()
