"""Log the stub's USB serial output. No automatic port selection or CAN traffic."""
import argparse
from datetime import datetime
from pathlib import Path
import sys
import time

import serial
from serial.tools import list_ports


def capture(port, duration, log):
    start = time.monotonic()
    interactive = sys.platform == "win32" and sys.stdin.isatty()
    if interactive:
        import msvcrt
        print("Keys: ? status, 0/1 address, m mute, r reply, e extra, q quit")
    while not duration or time.monotonic() - start < duration:
        if interactive and msvcrt.kbhit():
            key = msvcrt.getwch()
            if key == "q":
                break
            if key in ("?", "0", "1", "m", "r", "e"):
                port.write(key.encode("ascii"))
                print(f"# USB command {key}", file=log, flush=True)
        chunk = port.read(max(1, min(4096, port.in_waiting)))
        if chunk:
            text = chunk.decode("ascii", "replace").replace("\r", "")
            print(text, end="", flush=True)
            print(text, end="", file=log, flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", nargs="?", help="for example COM7, omit to list ports")
    parser.add_argument("--seconds", type=int, default=0, help="0 runs until Ctrl+C")
    args = parser.parse_args()
    if not args.port:
        for device in list_ports.comports():
            print(device.device, device.description, device.hwid)
        return
    if args.seconds < 0:
        parser.error("--seconds must be non-negative")
    path = Path(datetime.now().strftime("saj_%Y%m%d_%H%M%S.log"))
    with serial.Serial(args.port, 115200, timeout=0.1, write_timeout=1) as port:
        with path.open("x", encoding="utf-8") as log:
            print("Log", path.resolve())
            capture(port, args.seconds, log)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
    except (OSError, serial.SerialException) as exc:
        sys.exit(str(exc))
