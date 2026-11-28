#!/usr/bin/env python3
import argparse
import sys
import time

import serial


COMMANDS = {"help", "status", "ap on", "ap off", "ble on", "page map"}
RESPONSE_PREFIX = "BMSUSB "


def main():
    parser = argparse.ArgumentParser(description="Read ESP32 USB logs or send a device command.")
    parser.add_argument("--port", required=True, help="USB serial port, e.g. COM7 or /dev/ttyACM0")
    parser.add_argument("--timeout", type=float, default=5.0, help="Seconds to wait for a command reply")
    parser.add_argument("command", nargs="*", help="help, status, ap on, ap off, ble on, or page map. Omit to monitor logs.")
    args = parser.parse_args()
    command = " ".join(args.command)
    if command and command not in COMMANDS:
        parser.error("unknown command")
    if args.timeout <= 0:
        parser.error("timeout must be positive")

    try:
        with serial.Serial(baudrate=115200, timeout=0.2, write_timeout=1) as port:
            # Keep the ESP32 out of reset and ROM download mode when opening the port.
            port.dtr = False
            port.rts = False
            port.port = args.port
            port.open()
            if command:
                port.write(command.encode("ascii") + b"\n")
            deadline = time.monotonic() + args.timeout
            pending = bytearray()
            while not command or time.monotonic() < deadline:
                pending.extend(port.read_until(b"\n", size=4096 - len(pending)))
                if not pending.endswith(b"\n") and len(pending) < 4096:
                    continue
                line = pending.decode("utf-8", errors="replace").rstrip("\r\n")
                pending.clear()
                if command:
                    if line.startswith(RESPONSE_PREFIX):
                        print(line, flush=True)
                        return int(not line.startswith("BMSUSB OK "))
                else:
                    print(line, flush=True)
            print(f"No USB command response on {args.port}.", file=sys.stderr)
            return 1
    except KeyboardInterrupt:
        return 0
    except (OSError, serial.SerialException) as error:
        print(error, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
