"""
Grove Vision AI V2 — USB sanity test

    python yolo\vision_ai_test.py          # auto-detect port
    python yolo\vision_ai_test.py COM4     # specify port
"""

import base64
import json
import sys
import time

try:
    import serial
    import serial.tools.list_ports
except ImportError:
    print("pyserial not found.  pip install pyserial")
    sys.exit(1)

PORT_BAUD = 921600


def find_port() -> str | None:
    ports = list(serial.tools.list_ports.comports())
    if not ports:
        return None
    print("Available COM ports:")
    candidates = []
    for p in ports:
        desc = (p.description or "").lower()
        mfr  = (p.manufacturer or "").lower()
        vid_str = f"  VID:{p.vid:04X}" if p.vid else ""
        marker = ""
        if any(k in desc or k in mfr for k in ("ch343", "vision", "himax", "wiseeye")):
            marker = "  <-- Vision AI V2"
            candidates.insert(0, p.device)
        elif "usb serial" in desc or "serial" in desc:
            marker = "  <-- possible"
            candidates.append(p.device)
        print(f"  {p.device:8s}  {p.description}{vid_str}{marker}")
    return candidates[0] if candidates else None


def read_for(ser: serial.Serial, duration: float) -> bytes:
    """Drain everything the device sends over `duration` seconds."""
    buf = b""
    deadline = time.time() + duration
    while time.time() < deadline:
        n = ser.in_waiting
        if n:
            buf += ser.read(n)
        else:
            time.sleep(0.02)
    return buf


def wait_for_ready(ser: serial.Serial, timeout: float = 10.0) -> tuple[str, bool]:
    """
    Read the boot sequence until the device signals is_ready:1, then returns.
    Also returns if the device goes quiet for 1 s after sending something.
    """
    buf = b""
    deadline = time.time() + timeout
    last_rx = None

    while time.time() < deadline:
        n = ser.in_waiting
        if n:
            chunk = ser.read(n)
            buf += chunk
            last_rx = time.time()
            if b'"is_ready": 1' in buf or b'"is_ready":1' in buf:
                time.sleep(0.15)   # small settle after ready signal
                break
        else:
            if last_rx and time.time() - last_rx > 1.0:
                break              # went quiet — probably ready
            time.sleep(0.02)

    return buf.decode("utf-8", errors="replace"), (
        '"is_ready": 1' in buf.decode("utf-8", errors="replace")
        or '"is_ready":1' in buf.decode("utf-8", errors="replace")
    )


def send_at(ser: serial.Serial, cmd: str, duration: float = 3.0) -> str:
    ser.reset_input_buffer()
    ser.write((cmd + "\r\n").encode())
    ser.flush()
    return read_for(ser, duration).decode("utf-8", errors="replace")


# ── Main ──────────────────────────────────────────────────────────────────────

args = [a for a in sys.argv[1:] if not a.startswith("--")]
port = args[0] if args else None

if port is None:
    port = find_port()
    if port is None:
        print("\nNo COM port found. Is the device plugged in?")
        sys.exit(1)
    print(f"\nAuto-selected: {port}")
else:
    print(f"\nUsing port: {port}")

# ── Open and wait for boot ────────────────────────────────────────────────────
print(f"\n[1] Opening {port} @ {PORT_BAUD} baud — waiting for boot...")
try:
    ser = serial.Serial(port, PORT_BAUD, timeout=0.1)
except serial.SerialException as e:
    print(f"Could not open port: {e}")
    sys.exit(1)

boot_output, is_ready = wait_for_ready(ser, timeout=10.0)

print("    Boot output:")
for line in boot_output.strip().splitlines():
    print(f"    | {line}")

if not is_ready:
    print("\n    WARNING: never saw is_ready:1 — trying AT anyway")
else:
    print("\n    Device is ready.")

# ── AT handshake ──────────────────────────────────────────────────────────────
print("\n[2] AT ping...")
resp = send_at(ser, "AT", duration=2.0)
print(f"    Response: {repr(resp.strip())}")

if "+AT: OK" not in resp and "AT: OK" not in resp:
    print("\n    No +AT: OK — trying AT+ID? directly anyway")

# ── Device info ───────────────────────────────────────────────────────────────
print("\n[3] AT+ID?")
resp = send_at(ser, "AT+ID?", duration=2.0)
print(resp.strip() or "    (no response)")

print("\n[4] AT+INFO?")
resp = send_at(ser, "AT+INFO?", duration=2.0)
print(resp.strip() or "    (no response)")
# Decode the base64 model info if present
for line in resp.strip().splitlines():
    line = line.strip()
    if line.startswith("{"):
        try:
            msg = json.loads(line)
            b64 = msg.get("data", {}).get("info", "") if isinstance(msg.get("data"), dict) else ""
            if b64:
                info = json.loads(base64.b64decode(b64).decode())
                print(f"\n  Model : {info.get('name', '?')}")
                print(f"  Type  : {info.get('algorithm', '?')} / {info.get('model_type', '?')}")
                print(f"  Classes: {info.get('classes', [])}")
        except Exception:
            pass

# ── One inference ─────────────────────────────────────────────────────────────
# Try bare AT+INVOKE first, then the native JSON protocol form
print("\n[5] Invoke inference (point camera at something)...")

# ── Step 5a: Check sensor state ───────────────────────────────────
print("  Querying sensor state...")
resp = send_at(ser, "AT+SENSOR?", duration=2.0)
print(f"  {resp.strip() or '(no response)'}")

# ── Step 5b: Lower confidence threshold to 10% to rule out threshold ──
print("\n  Lowering confidence threshold to 10%...")
resp = send_at(ser, "AT+TSCORE=10", duration=2.0)
print(f"  {resp.strip() or '(no response)'}")

# ── Step 5c: Run 10 frames ─────────────────────────────────────────
CMD = "AT+INVOKE=10,0,0"
print(f"\n  Sending: {CMD} (10 frames, threshold=10%)")
resp = send_at(ser, CMD, duration=15.0)
raw = resp.strip()

# Parse all type-1 events (one per inferred frame)
frame_count = 0
hit_count = 0
for line in raw.splitlines():
    line = line.strip()
    if not line.startswith("{"):
        continue
    try:
        msg = json.loads(line)
    except json.JSONDecodeError:
        print(f"  [truncated JSON — increase read duration if this persists]")
        continue
    if msg.get("type") == 2:
        print(f"  Error: {msg.get('data')}")
        continue
    if msg.get("type") != 1:
        continue
    inner = msg.get("data", {})
    if not isinstance(inner, dict):
        continue
    frame_count += 1
    perf  = inner.get("perf", [])
    boxes = inner.get("boxes", [])
    infer_ms = perf[1] if isinstance(perf, list) and len(perf) > 1 else "?"
    if boxes:
        hit_count += 1
        print(f"  Frame {frame_count}: {infer_ms}ms — {len(boxes)} detection(s)")
        for b in boxes:
            if len(b) >= 6:
                x, y, w, h, score, cls = b[:6]
                print(f"    class={int(cls)}  score={score}  box=({x},{y},{w},{h})")
    else:
        print(f"  Frame {frame_count}: {infer_ms}ms — no detection")

print(f"\n  Summary: {hit_count}/{frame_count} frames had detections")

ser.close()
print("\n" + "=" * 52)
print("Done.")
