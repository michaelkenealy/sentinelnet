"""
Grove Vision AI V2 — continuous detector with Telegram alerts.

Runs continuous on-device inference via AT+INVOKE=-1 and sends a Telegram
message when the model detects something, with a per-class cooldown.

Set your bot credentials as environment variables before running:
    setx TG_TOKEN "123456:your-bot-token"     (Windows, then reopen terminal)
    export TG_TOKEN=123456:your-bot-token     (macOS/Linux)
    export TG_CHAT=your-chat-id

Usage:
    python vision_ai_detect.py
    python vision_ai_detect.py COM4          # specify port
    python vision_ai_detect.py COM4 --quiet  # no console output per frame
"""

import json
import os
import sys
import time

import requests
import serial
import serial.tools.list_ports

# ── Telegram ──────────────────────────────────────────────────────────────────
TG_TOKEN   = os.environ.get("TG_TOKEN")
TG_CHAT    = os.environ.get("TG_CHAT")
TG_COOLDOWN = 30   # seconds between alerts for the same class

PORT_BAUD = 921600

# ── Helpers ───────────────────────────────────────────────────────────────────

def find_port() -> str | None:
    for p in serial.tools.list_ports.comports():
        desc = (p.description or "").lower()
        mfr  = (p.manufacturer or "").lower()
        if any(k in desc or k in mfr for k in ("ch343", "vision", "himax", "wiseeye")):
            return p.device
    return None


def wait_for_ready(ser: serial.Serial, timeout: float = 10.0) -> bool:
    buf = b""
    deadline = time.time() + timeout
    last_rx = None
    while time.time() < deadline:
        n = ser.in_waiting
        if n:
            buf += ser.read(n)
            last_rx = time.time()
            if b'"is_ready": 1' in buf or b'"is_ready":1' in buf:
                time.sleep(0.15)
                return True
        else:
            if last_rx and time.time() - last_rx > 1.0:
                return False
            time.sleep(0.02)
    return False


def get_model_classes(ser: serial.Serial) -> list[str]:
    """Return class list from AT+INFO? or empty list on failure."""
    import base64
    ser.reset_input_buffer()
    ser.write(b"AT+INFO?\r\n")
    ser.flush()
    buf = b""
    deadline = time.time() + 3.0
    while time.time() < deadline:
        n = ser.in_waiting
        if n:
            buf += ser.read(n)
        else:
            time.sleep(0.02)
    try:
        for line in buf.decode("utf-8", errors="replace").splitlines():
            line = line.strip()
            if not line.startswith("{"):
                continue
            msg = json.loads(line)
            b64 = msg.get("data", {}).get("info", "") if isinstance(msg.get("data"), dict) else ""
            if b64:
                info = json.loads(base64.b64decode(b64).decode())
                classes = info.get("classes", [])
                print(f"Model: {info.get('name')}  Classes: {classes}")
                return classes
    except Exception:
        pass
    return []


def send_telegram(text: str):
    if not TG_TOKEN or not TG_CHAT:
        print("  [TG skipped: set TG_TOKEN and TG_CHAT env vars to enable alerts]")
        return
    try:
        r = requests.post(
            f"https://api.telegram.org/bot{TG_TOKEN}/sendMessage",
            json={"chat_id": TG_CHAT, "text": text},
            timeout=10,
        )
        if r.status_code == 200:
            print(f"  [TG sent]")
        else:
            print(f"  [TG failed: {r.status_code}]")
    except Exception as e:
        print(f"  [TG error: {e}]")


# ── Main ──────────────────────────────────────────────────────────────────────

args   = [a for a in sys.argv[1:] if not a.startswith("--")]
quiet  = "--quiet" in sys.argv
port   = args[0] if args else find_port()

if not port:
    print("No Vision AI V2 port found. Plug in and retry, or pass COM port as argument.")
    sys.exit(1)

print(f"Opening {port} @ {PORT_BAUD}...")
ser = serial.Serial(port, PORT_BAUD, timeout=0.1)

print("Waiting for boot...")
if not wait_for_ready(ser):
    print("WARNING: never saw is_ready — continuing anyway")
else:
    print("Device ready.")

classes = get_model_classes(ser)

# Start continuous inference — count=-1 (infinite), differed=0, result_only=1
ser.reset_input_buffer()
ser.write(b"AT+INVOKE=-1,0,1\r\n")
ser.flush()
print("Continuous inference started. Press Ctrl+C to stop.\n")

buf = ""
last_alert: dict[int, float] = {}
frame_count = 0
detection_count = 0

try:
    while True:
        raw = ser.read(ser.in_waiting or 1)
        if not raw:
            time.sleep(0.005)
            continue

        buf += raw.decode("utf-8", errors="replace")

        while "\n" in buf:
            line, buf = buf.split("\n", 1)
            line = line.strip()
            if not line.startswith("{"):
                continue
            try:
                msg = json.loads(line)
            except json.JSONDecodeError:
                continue

            if msg.get("type") != 1 or msg.get("code") != 0:
                continue

            inner = msg.get("data", {})
            if not isinstance(inner, dict):
                continue

            perf  = inner.get("perf", [])
            boxes = inner.get("boxes", [])
            infer_ms = perf[1] if isinstance(perf, list) and len(perf) > 1 else "?"
            frame_count += 1

            if not boxes:
                if not quiet:
                    print(f"  frame {frame_count}: {infer_ms}ms — nothing", end="\r")
                continue

            detection_count += 1
            now = time.time()

            for b in boxes:
                if len(b) < 6:
                    continue
                x, y, w, h, score, cls_id = b[:6]
                cls_id = int(cls_id)
                cls_name = classes[cls_id] if cls_id < len(classes) else f"class{cls_id}"

                print(f"  frame {frame_count}: {infer_ms}ms — {cls_name} score={score} box=({x},{y},{w},{h})")

                if now - last_alert.get(cls_id, 0) > TG_COOLDOWN:
                    last_alert[cls_id] = now
                    send_telegram(
                        f"Vision AI V2 — {cls_name} detected!\n"
                        f"Score: {score}  Box: ({x},{y},{w},{h})\n"
                        f"Inference: {infer_ms}ms"
                    )

except KeyboardInterrupt:
    pass
finally:
    ser.close()
    print(f"\n\nStopped. {detection_count} detections in {frame_count} frames.")
