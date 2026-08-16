import argparse
import sys
import time

import requests


def main():
    parser = argparse.ArgumentParser(description="Probe an MJPEG stream for real JPEG frames.")
    parser.add_argument("url")
    parser.add_argument("--seconds", type=float, default=8.0)
    args = parser.parse_args()

    session = requests.Session()
    session.trust_env = False

    try:
        with session.get(
            args.url,
            stream=True,
            timeout=(5, max(6, int(args.seconds) + 2)),
            headers={"Connection": "close"},
        ) as response:
            print(f"Frame:    HTTP {response.status_code} {response.headers.get('content-type', '')}")
            response.raise_for_status()

            buf = b""
            total = 0
            deadline = time.time() + args.seconds
            for chunk in response.iter_content(chunk_size=4096):
                if chunk:
                    total += len(chunk)
                    buf += chunk
                    if b"\xff\xd8" in buf and b"\xff\xd9" in buf:
                        print(f"Frame:    OK ({total} bytes read)")
                        return 0
                    if len(buf) > 1024 * 1024:
                        buf = buf[-4096:]
                if time.time() > deadline:
                    break

            print(f"Frame:    FAILED - no JPEG frame within {args.seconds:.0f}s ({total} bytes read)")
            return 4
    except Exception as exc:
        print(f"Frame:    FAILED - {exc}")
        return 4
    finally:
        session.close()


if __name__ == "__main__":
    sys.exit(main())
