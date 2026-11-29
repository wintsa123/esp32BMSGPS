#!/usr/bin/env python3
import argparse
import sys
import time

import serial
from serial.rfc2217 import Serial as Rfc2217Serial


COMMANDS = {"help", "status", "ap on", "ap off", "ble on", "page map", "resetlog"}
RESPONSE_PREFIX = "BMSUSB "


class Rfc2217Monitor(Rfc2217Serial):
    # Opening the project's USB bridge with RTS off performs a hardware reset.
    def _update_rts_state(self):
        pass

    def _update_dtr_state(self):
        pass


def main():
    parser = argparse.ArgumentParser(description="Read ESP32 serial logs or send a device command.")
    parser.add_argument("--port", required=True, help="Serial port, e.g. COM7, /dev/ttyACM0, or rfc2217://host:port")
    parser.add_argument("--timeout", type=float, default=5.0, help="Seconds to wait for a command reply")
    parser.add_argument(
        "command", nargs="*",
        help="help, status, ap on, ap off, ble on, page map, or resetlog. UART0 accepts resetlog. Omit to monitor logs.",
    )
    args = parser.parse_args()
    command = " ".join(args.command)
    if command and command not in COMMANDS:
        parser.error("unknown command")
    if args.timeout <= 0:
        parser.error("timeout must be positive")

    try:
        if args.port.lower().startswith("rfc2217://"):
            port = Rfc2217Monitor(baudrate=115200, timeout=0.2)
            port.port = args.port
        else:
            port = serial.serial_for_url(args.port, baudrate=115200, timeout=0.2,
                                         write_timeout=1, do_not_open=True)
        # Keep the ESP32 out of reset and ROM download mode when opening the port.
        port.dtr = False
        port.rts = False
        with port:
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
            print(f"No serial command response on {args.port}.", file=sys.stderr)
            return 1
    except KeyboardInterrupt:
        return 0
    except (OSError, serial.SerialException) as error:
        print(error, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
