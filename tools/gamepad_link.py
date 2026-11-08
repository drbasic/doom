#!/usr/bin/env python3
"""Send GamepadLink v1 commands over UART or the receiver's USB diagnostic console."""
import argparse
import binascii
import json
import secrets
import struct
import sys
import time

VERSION, MAX_PAYLOAD = 1, 32
HELLO, STATE, PING, RUMBLE, COLOR, ACK = 1, 2, 0x10, 0x11, 0x12, 0x80
RESULTS = {0: "ok", 1: "unsupported", 2: "bad length", 3: "controller unavailable",
           4: "bad value", 5: "sequence conflict"}


def encode(kind, sequence, payload=b""):
    if len(payload) > MAX_PAYLOAD:
        raise ValueError("Payload exceeds 32 bytes")
    raw = struct.pack("<BBHB", VERSION, kind, sequence, len(payload)) + payload
    raw += struct.pack("<H", binascii.crc_hqx(raw, 0xffff))
    blocks = raw.split(b"\0")
    return b"".join(bytes([len(block) + 1]) + block for block in blocks) + b"\0"


def decode(wire):
    if not wire.endswith(b"\0") or not 2 <= len(wire) <= 41:
        raise ValueError("Invalid frame boundary")
    wire = wire[:-1]
    raw, pos = bytearray(), 0
    while pos < len(wire):
        code = wire[pos]
        pos += 1
        if not code or pos + code - 1 > len(wire):
            raise ValueError("Invalid COBS code")
        block = wire[pos:pos + code - 1]
        if 0 in block:
            raise ValueError("Zero inside COBS block")
        raw.extend(block)
        pos += code - 1
        if code != 255 and pos < len(wire):
            raw.append(0)
    if len(raw) < 7 or len(raw) > 39:
        raise ValueError("Invalid raw size")
    version, kind, sequence, size = struct.unpack_from("<BBHB", raw)
    if version != VERSION or size > MAX_PAYLOAD or len(raw) != size + 7:
        raise ValueError("Version or payload size mismatch")
    if struct.unpack_from("<H", raw, len(raw) - 2)[0] != binascii.crc_hqx(raw[:-2], 0xffff):
        raise ValueError("CRC mismatch")
    return kind, sequence, bytes(raw[5:-2])


def state_dict(payload):
    fields = struct.unpack("<BBHHhhhhHHIH", payload)
    names = ("flags", "dpad", "buttons", "misc", "lx", "ly", "rx", "ry", "l2", "r2", "sample_ms", "sample_sequence")
    result = dict(zip(names, fields))
    result["connected"] = bool(result["flags"] & 1)
    result["fresh"] = bool(result["flags"] & 2)
    return result


def serial_port():
    import serial
    if not sys.platform.startswith("linux"):
        return serial.Serial(port=None, baudrate=115200, timeout=0.05)

    # pyserial normally changes DTR first, then RTS. On an auto-programming
    # circuit, that intermediate combination pulses EN and resets the ESP32.
    # Linux's TIOCMSET updates both modem outputs in one driver operation.
    import array
    import fcntl
    import termios

    class AtomicControlSerial(serial.Serial):
        def _update_dtr_state(self):
            bits = array.array("i", [0])
            fcntl.ioctl(self.fd, termios.TIOCMGET, bits, True)
            bits[0] &= ~(termios.TIOCM_DTR | termios.TIOCM_RTS)
            if self._dtr_state:
                bits[0] |= termios.TIOCM_DTR
            if self._rts_state:
                bits[0] |= termios.TIOCM_RTS
            fcntl.ioctl(self.fd, termios.TIOCMSET, bits)

        _update_rts_state = _update_dtr_state

    return AtomicControlSerial(port=None, baudrate=115200, timeout=0.05)


class Client:
    def __init__(self, port, console=False):
        self.console = console
        self.port = serial_port()
        self.port.port = port
        self.port.dtr = False
        self.port.rts = False
        self.port.open()
        # Keep serial close from resetting a connected controller on Linux bridges.
        try:
            import termios
            attrs = termios.tcgetattr(self.port.fileno())
            attrs[2] &= ~termios.HUPCL
            termios.tcsetattr(self.port.fileno(), termios.TCSANOW, attrs)
        except (ImportError, OSError):
            pass
        self.sequence = secrets.randbelow(65536)
        self.buffer = bytearray()
        self.overflow = False
        self.diagnostics = {}
        self.boot_id = None

    def close(self):
        self.port.close()

    def send_wire(self, wire):
        self.port.write(b"packet " + wire.hex().encode() + b"\n" if self.console else wire)

    def frame(self, timeout=1):
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            byte = self.port.read(1)
            if not byte:
                continue
            delimiter = b"\n" if self.console else b"\0"
            if byte != delimiter:
                if len(self.buffer) < (512 if self.console else 40) and not self.overflow:
                    self.buffer.extend(byte)
                else:
                    self.overflow = True
                continue
            raw = bytes(self.buffer)
            overflow = self.overflow
            self.buffer.clear()
            self.overflow = False
            if overflow:
                continue
            if self.console:
                if raw.startswith(b"STATUS "):
                    try:
                        self.diagnostics = dict((key, int(value)) for key, value in
                                                (field.split("=") for field in raw.decode().split()[1:]))
                    except (ValueError, UnicodeDecodeError):
                        pass
                if not raw.startswith(b"FRAME "):
                    continue
                try:
                    wire = bytes.fromhex(raw[6:].decode().strip())
                except (ValueError, UnicodeDecodeError):
                    continue
            else:
                wire = raw + b"\0"
            try:
                decoded = decode(wire)
                if decoded[0] == HELLO and len(decoded[2]) == 10:
                    self.boot_id = struct.unpack_from("<I", decoded[2], 4)[0]
                return decoded
            except ValueError:
                continue
        raise TimeoutError("No valid response; check port, UART wiring or --usb-console")

    def command(self, kind, payload=b"", sequence=None, expected=0):
        if sequence is None:
            sequence = self.sequence
            self.sequence = (self.sequence + 1) & 0xffff
        wire = encode(kind, sequence, payload)
        for attempt in range(3):
            self.send_wire(wire)
            deadline = time.monotonic() + 0.2
            while time.monotonic() < deadline:
                try:
                    reply_kind, reply_seq, reply = self.frame(deadline - time.monotonic())
                except TimeoutError:
                    break
                if reply_kind == ACK and reply_seq == sequence and len(reply) == 2 and reply[0] == kind:
                    if reply[1] != expected:
                        raise RuntimeError(f"ACK: {RESULTS.get(reply[1], reply[1])}; expected {expected}")
                    return sequence
        raise TimeoutError("Command not acknowledged after 3 attempts")

    def status(self):
        if self.console:
            self.port.write(b"status\n")
        else:
            self.command(PING)
        end = time.monotonic() + 1.5
        while time.monotonic() < end:
            kind, _, payload = self.frame(end - time.monotonic())
            if kind == STATE:
                return state_dict(payload)
        raise TimeoutError("No state received")

    def heartbeat(self, duration):
        end = time.monotonic() + duration
        while time.monotonic() < end:
            self.command(PING)
            time.sleep(min(0.1, max(0, end - time.monotonic())))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True)
    parser.add_argument("--usb-console", action="store_true", help="Use onboard USB console, not a UART adapter")
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("status")
    sub.add_parser("ping")
    sub.add_parser("smoke", help="Check ACK, duplicate/conflict handling and command validation; no vibration")
    rumble = sub.add_parser("rumble")
    rumble.add_argument("--duration", type=int, default=250)
    rumble.add_argument("--weak", type=int, default=60)
    rumble.add_argument("--strong", type=int, default=60)
    rgb = sub.add_parser("rgb")
    rgb.add_argument("red", type=int); rgb.add_argument("green", type=int); rgb.add_argument("blue", type=int)
    args = parser.parse_args()
    if args.command == "rumble" and not (0 <= args.duration <= 2000 and 0 <= args.weak <= 255 and 0 <= args.strong <= 255):
        parser.error("Duration must be 0..2000 ms; magnitudes 0..255")
    if args.command == "rgb" and not all(0 <= x <= 255 for x in (args.red, args.green, args.blue)):
        parser.error("RGB values must be 0..255")
    client = Client(args.port, args.usb_console)
    try:
        # Some USB bridges reset on opening. A startup banner may take a few seconds.
        time.sleep(3 if args.usb_console else 0.1)
        if args.command == "status":
            print(json.dumps(client.status(), indent=2))
        elif args.command == "ping":
            client.command(PING); print("PING acknowledged")
        elif args.command == "rgb":
            client.command(COLOR, bytes((args.red, args.green, args.blue))); print("RGB acknowledged")
        elif args.command == "rumble":
            client.command(RUMBLE, struct.pack("<HBB", args.duration, args.weak, args.strong))
            client.heartbeat(args.duration / 1000 + 0.1)
            print("RUMBLE acknowledged; heartbeat maintained")
        else:
            client.command(PING)
            sequence = client.command(RUMBLE, b"\0\0\0\0")
            client.command(RUMBLE, b"\0\0\0\0", sequence=sequence)
            client.command(RUMBLE, b"\0\0\1\0", sequence=sequence, expected=5)
            client.command(RUMBLE, b"", expected=2)
            client.command(RUMBLE, struct.pack("<HBB", 2001, 1, 1), expected=4)
            client.command(0x70, expected=1)
            print("Smoke passed: ping, duplicate ACK, sequence conflict, length, value, unknown type")
            print(json.dumps(client.status(), indent=2))
    finally:
        client.close()


if __name__ == "__main__":
    main()
