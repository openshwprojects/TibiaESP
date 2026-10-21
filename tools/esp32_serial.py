#!/usr/bin/env python3
"""Talk to the TibiaESP ESP32-S3 over its USB serial console.

    python tools/esp32_serial.py [--port COM36] [--reset] [--wait 3] [command ...]

--reset pulses RTS/DTR to reboot the board and prints the boot log; each
command ("status", "bench", ...) is sent as one line and its output printed.
"""
import argparse
import sys
import time

import serial


def read_for(port, seconds, until=None):
    deadline = time.time() + seconds
    out = b""
    while time.time() < deadline:
        chunk = port.read(4096)
        if chunk:
            out += chunk
            sys.stdout.write(chunk.decode("utf-8", "replace"))
            sys.stdout.flush()
            if until and until.encode() in out:
                break
    return out.decode("utf-8", "replace")


def open_port(name, baud):
    # Opening the ESP32-S3 USB-Serial/JTAG port with the default DTR/RTS
    # levels resets the chip, so both lines stay low unless --reset asks.
    port = serial.Serial()
    port.port = name
    port.baudrate = baud
    port.timeout = 0.1
    port.dtr = False
    port.rts = False
    port.open()
    return port


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", default="COM36")
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--reset", action="store_true")
    parser.add_argument("--wait", type=float, default=3.0,
                        help="seconds to read after each command / the reset")
    parser.add_argument("--until", default=None,
                        help="stop reading early once this text appears")
    parser.add_argument("commands", nargs="*")
    args = parser.parse_args()

    port = open_port(args.port, args.baud)
    if args.reset:
        port.dtr = False
        port.rts = True
        time.sleep(0.1)
        port.rts = False
        time.sleep(0.2)
        port.close()
        # the USB CDC port re-enumerates after a reset
        for _ in range(50):
            time.sleep(0.2)
            try:
                port = open_port(args.port, args.baud)
                break
            except serial.SerialException:
                continue
        read_for(port, args.wait, args.until)
    else:
        port.reset_input_buffer()
    for command in args.commands:
        port.write((command + "\n").encode())
        read_for(port, args.wait, args.until)
    port.close()


if __name__ == "__main__":
    main()
