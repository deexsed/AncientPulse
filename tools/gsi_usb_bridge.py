"""Forward Dota 2 GSI from loopback HTTP to an ESP32-C3 native serial port."""

import argparse
import ipaddress
import json
import time
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, HTTPServer

import serial

MAX_HTTP_BODY = 256 * 1024
MAX_USB_BODY = 16 * 1024
USB_FIELDS = ("auth", "map", "player", "hero", "abilities", "items")
DEVICE_REPLIES = {
    b"GSI 200\n": HTTPStatus.OK,
    b"GSI 400\n": HTTPStatus.BAD_REQUEST,
    b"GSI 403\n": HTTPStatus.FORBIDDEN,
    b"GSI 413\n": HTTPStatus.REQUEST_ENTITY_TOO_LARGE,
}


def dashboard_snapshot(snapshot):
    current = {key: snapshot[key] for key in USB_FIELDS if key in snapshot}
    player = current.get("player")
    if isinstance(player, dict) and (
        player.get("activity") == "spectating"
        or any(isinstance(player.get(team), dict) for team in ("team2", "team3"))
    ):
        current = {key: current[key] for key in ("auth", "map") if key in current}
        current["player"] = {"activity": "spectating"}
    return current


class UsbBridge:
    def __init__(self, device):
        self.port = serial.Serial(baudrate=115200, timeout=0.2, write_timeout=2)
        self.port.port = device
        self.port.dtr = False
        self.port.rts = False
        self.last_phase = None
        self.last_report = 0
        self.accepted = 0

    def forward(self, frame):
        return self.exchange(frame, DEVICE_REPLIES.get) or HTTPStatus.SERVICE_UNAVAILABLE

    def wifi_address(self):
        def decode(reply):
            if reply.startswith(b"IP ") and reply.endswith(b"\n"):
                value = reply[3:-1]
                return str(ipaddress.IPv4Address(value.decode("ascii"))) if value else ""
            return None

        return self.exchange(b"@ip", decode)

    def exchange(self, frame, decode_reply):
        try:
            if not self.port.is_open:
                self.port.open()
                self.port.reset_input_buffer()
                self.port.write(b"\r")
            if self.port.write(frame + b"\n") != len(frame) + 1:
                raise serial.SerialTimeoutException("incomplete write")

            deadline = time.monotonic() + 2
            while time.monotonic() < deadline:
                reply = self.port.read_until(b"\n", size=128)
                result = decode_reply(reply)
                if result is not None:
                    return result
        except (serial.SerialException, ValueError):
            pass
        self.port.close()
        return None

    def report(self, snapshot, http_size, usb_size):
        self.accepted += 1
        game_map = snapshot.get("map")
        phase = game_map.get("game_state", "no map state") if isinstance(game_map, dict) else "no map state"
        if phase != self.last_phase or time.monotonic() - self.last_report >= 5:
            print(
                f"ESP32 accepted {self.accepted} GSI packet(s) | {phase!r}"
                f" | HTTP {http_size} B -> USB {usb_size} B",
                flush=True,
            )
            self.last_phase = phase
            self.last_report = time.monotonic()


class GsiHandler(BaseHTTPRequestHandler):
    def setup(self):
        super().setup()
        self.connection.settimeout(2)

    def do_GET(self):
        if self.path == "/health":
            self.respond(HTTPStatus.OK, b"gsistat")
        elif self.path == "/device-ip":
            address = self.server.bridge.wifi_address()
            if address:
                self.respond(HTTPStatus.OK, address.encode("ascii"))
            else:
                self.respond(HTTPStatus.SERVICE_UNAVAILABLE)
        else:
            self.respond(HTTPStatus.NOT_FOUND)

    def do_POST(self):
        if self.path != "/gsi":
            self.respond(HTTPStatus.NOT_FOUND)
            return
        try:
            length = int(self.headers.get("Content-Length", ""))
        except ValueError:
            length = 0
        if self.headers.get("Transfer-Encoding") or length <= 0:
            self.respond(HTTPStatus.BAD_REQUEST)
            return
        if length > MAX_HTTP_BODY:
            self.respond(HTTPStatus.REQUEST_ENTITY_TOO_LARGE)
            return
        try:
            raw = self.rfile.read(length)
            if len(raw) != length:
                self.respond(HTTPStatus.BAD_REQUEST)
                return
            snapshot = json.loads(raw)
            if not isinstance(snapshot, dict):
                self.respond(HTTPStatus.BAD_REQUEST)
                return
            snapshot = dashboard_snapshot(snapshot)
            frame = json.dumps(
                snapshot, ensure_ascii=False, separators=(",", ":"), allow_nan=False
            ).encode("utf-8")
        except TimeoutError:
            self.respond(HTTPStatus.REQUEST_TIMEOUT)
            return
        except (ValueError, RecursionError):
            self.respond(HTTPStatus.BAD_REQUEST)
            return
        if len(frame) > MAX_USB_BODY:
            self.respond(HTTPStatus.REQUEST_ENTITY_TOO_LARGE)
            return
        bridge = self.server.bridge
        status = bridge.forward(frame)
        if status == HTTPStatus.OK:
            bridge.report(snapshot, length, len(frame))
        self.respond(status)

    def respond(self, status, body=b""):
        self.send_response(status)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        if body:
            self.wfile.write(body)

    def log_message(self, fmt, *args):
        # Only log replies that need attention. Never print GSI payloads.
        if len(args) > 1 and isinstance(args[1], str) and args[1].isdigit() and int(args[1]) >= 400:
            print(f"GSI HTTP {args[1]}", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("device", help="ESP32-C3 port, e.g. COM4 or /dev/ttyACM0")
    parser.add_argument("--port", type=int, default=8080, help="local HTTP port (default: 8080)")
    args = parser.parse_args()
    bridge = UsbBridge(args.device)
    with HTTPServer(("127.0.0.1", args.port), GsiHandler) as server:
        server.bridge = bridge
        print(f"Listening on http://127.0.0.1:{server.server_port}/gsi -> {args.device}", flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass
        finally:
            bridge.port.close()


if __name__ == "__main__":
    main()
