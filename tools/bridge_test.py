#!/usr/bin/env python3
"""Smoke test of the Flipper Zero "I2C Bridge" app over USB (protocol v1, see PROTOCOL.md).

Runs HELLO, SPEED, a scan of 0x00-0x7F with the address probe (READ n=0), STATE and a few
malformed requests that must come back as "bad request".

    python3 tools/bridge_test.py [--port /dev/cu.usbmodemflip_XXX] [--speed 0|1|2]

Needs pyserial (pip install pyserial).
"""

import argparse
import glob
import sys
import time

import serial

CMD_HELLO, CMD_SPEED, CMD_WRITE, CMD_READ, CMD_STATE, CMD_EXIT = 1, 2, 3, 4, 5, 6
ST_OK, ST_NACK, ST_BAD, ST_BUS, ST_UNSUP = 0, 1, 2, 3, 4
STATUS_NAMES = {0: "OK", 1: "NACK", 2: "bad request", 3: "bus error", 4: "unsupported"}
# SPEED codes: the clock depends on the engine selected in the app's menu
SPEED_NAMES = {0: "~20 kHz bit-bang / 20 kHz hardware",
               1: "~50 kHz bit-bang / 100 kHz hardware",
               2: "~100 kHz bit-bang / 400 kHz hardware"}
TIMEOUT = 1.0

APP_NOT_RUNNING = "start the I2C Bridge app on the Flipper"


class BridgeError(Exception):
    pass


class Bridge:
    def __init__(self, port):
        self.ser = serial.Serial(port, 115200, timeout=TIMEOUT)
        time.sleep(0.1)
        self.ser.reset_input_buffer()

    def close(self):
        self.ser.close()

    def _read_exact(self, n):
        data = b""
        deadline = time.monotonic() + TIMEOUT
        while len(data) < n and time.monotonic() < deadline:
            data += self.ser.read(n - len(data))
        return data

    def request(self, cmd, payload=()):
        """Sends one request, returns (status, payload). Raises BridgeError on a foreign reply."""
        self.ser.write(bytes([cmd, len(payload)]) + bytes(payload))
        head = self._read_exact(3)
        if len(head) < 3 or head[0] != (cmd | 0x80):
            time.sleep(0.2)
            rest = head + self.ser.read(self.ser.in_waiting or 0)
            if not rest:
                # silent: poke it with a newline, the CLI answers with its prompt
                self.ser.write(b"\r\n")
                time.sleep(0.5)
                rest = self.ser.read(self.ser.in_waiting or 0)
            if not rest:
                raise BridgeError(f"no response from the port: {APP_NOT_RUNNING}")
            text = rest.decode("ascii", errors="replace")
            if ">:" in text or "Flipper" in text or "\x1b[" in text or "_.-" in text:
                raise BridgeError(f"the Flipper CLI answered instead of the app: {APP_NOT_RUNNING}")
            raise BridgeError(f"unexpected response {rest[:32].hex(' ')}: {APP_NOT_RUNNING}")
        status, length = head[1], head[2]
        data = self._read_exact(length)
        if len(data) != length:
            raise BridgeError(f"short response: {length} bytes announced, {len(data)} received")
        return status, data


def check(name, got, expected):
    ok = got == expected
    print(f"  {'ok  ' if ok else 'FAIL'} {name}: {STATUS_NAMES.get(got, got)}"
          + ("" if ok else f" (expected {STATUS_NAMES.get(expected, expected)})"))
    return ok


def find_port():
    ports = sorted(glob.glob("/dev/cu.usbmodemflip_*") + glob.glob("/dev/serial/by-id/*Flipper*"))
    if not ports:
        sys.exit("no Flipper serial port found, use --port")
    return ports[0]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", help="serial port of the Flipper (default: autodetect)")
    ap.add_argument("--speed", type=int, default=1, choices=[0, 1, 2],
                    help="SPEED code for the scan: " + "; ".join(f"{c} = {n}" for c, n in SPEED_NAMES.items()))
    ap.add_argument("--exit", action="store_true",
                    help="ask the app to exit at the end (EXIT, 0x06), giving the port back to the CLI")
    args = ap.parse_args()

    port = args.port or find_port()
    print(f"port {port}")
    br = Bridge(port)
    all_ok = True
    try:
        st, data = br.request(CMD_HELLO)
        if st != ST_OK or len(data) != 6 or data[:4] != b"I2CB":
            raise BridgeError(f"bad HELLO reply: status {st}, {data.hex(' ')}")
        print(f"HELLO: {data[:4].decode()} protocol {data[4]}, max {data[5]} bytes per transaction")

        print("SPEED:")
        for code in (0, 1, 2):
            all_ok &= check(f"code {code}", br.request(CMD_SPEED, [code])[0], ST_OK)
        all_ok &= check("code 3 (750 kHz)", br.request(CMD_SPEED, [3])[0], ST_UNSUP)
        all_ok &= check("code 9", br.request(CMD_SPEED, [9])[0], ST_BAD)
        all_ok &= check(f"code {args.speed} (for the scan)", br.request(CMD_SPEED, [args.speed])[0], ST_OK)

        print(f"Scan 0x00-0x7F at speed code {args.speed}, {SPEED_NAMES[args.speed]} (READ n=0):")
        found, errors = [], []
        t0 = time.monotonic()
        rows = ["     " + " ".join(f"{c:2x}" for c in range(16))]
        for base in range(0, 0x80, 16):
            cells = []
            for addr in range(base, base + 16):
                st, _ = br.request(CMD_READ, [addr, 0])
                if st == ST_OK:
                    found.append(addr)
                    cells.append(f"{addr:02x}")
                elif st == ST_NACK:
                    cells.append("--")
                else:
                    errors.append((addr, st))
                    cells.append("EE")
            rows.append(f"{base:02x}:  " + " ".join(cells))
        print("\n".join("  " + r for r in rows))
        print(f"  {time.monotonic() - t0:.2f} s; ACK: {' '.join(f'0x{a:02x}' for a in found) or 'none'}"
              + (f"; bus errors at {', '.join(f'0x{a:02x}' for a, _ in errors)}" if errors else ""))

        st, data = br.request(CMD_STATE)
        all_ok &= check("STATE", st, ST_OK)
        if st == ST_OK:
            print(f"  isp_started = {data[0]}")

        print("Malformed requests:")
        all_ok &= check("unknown command 0x42", br.request(0x42)[0], ST_BAD)
        all_ok &= check("HELLO with payload", br.request(CMD_HELLO, [0])[0], ST_BAD)
        all_ok &= check("WRITE without data", br.request(CMD_WRITE, [0x50])[0], ST_BAD)
        all_ok &= check("WRITE 65 bytes", br.request(CMD_WRITE, [0x50] + [0] * 65)[0], ST_BAD)
        all_ok &= check("READ n=65", br.request(CMD_READ, [0x50, 65])[0], ST_BAD)
        all_ok &= check("READ without n", br.request(CMD_READ, [0x50])[0], ST_BAD)
        all_ok &= check("READ addr 0x80", br.request(CMD_READ, [0x80, 0])[0], ST_BAD)
        all_ok &= check("SPEED without code", br.request(CMD_SPEED)[0], ST_BAD)
        all_ok &= check("HELLO after them", br.request(CMD_HELLO)[0], ST_OK)

        if args.exit:
            all_ok &= check("EXIT", br.request(CMD_EXIT)[0], ST_OK)
    except BridgeError as e:
        sys.exit(f"error: {e}")
    finally:
        br.close()

    print("all checks passed" if all_ok else "SOME CHECKS FAILED")
    sys.exit(0 if all_ok else 1)


if __name__ == "__main__":
    main()
