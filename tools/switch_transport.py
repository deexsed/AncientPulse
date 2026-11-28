"""Toggle the installed Dota 2 GSI destination between USB and direct Wi-Fi."""

import ipaddress
import json
import msvcrt
import re
import subprocess
import sys
import tempfile
import time
import winreg
from pathlib import Path
from urllib.error import URLError
from urllib.request import ProxyHandler, build_opener

from serial.tools.list_ports import comports

ROOT = Path(__file__).resolve().parent.parent
TEMP = ROOT / "temp"
BRIDGE_URL = "http://127.0.0.1:8080"
URI_LINE = re.compile(rb'(?m)^([ \t]*"uri"[ \t]+")([^"\r\n]+)(")')
WIFI_URI = re.compile(r"http://([\d.]+):8080/gsi")
LOCAL_HTTP = build_opener(ProxyHandler({}))
CFG_NAME = "gamestate_integration_gsistat_tracker.cfg"
DEVICE = ROOT / "config" / "device.local.json"


def installed_cfg():
    with winreg.OpenKey(winreg.HKEY_CURRENT_USER, r"Software\Valve\Steam") as key:
        steam = Path(winreg.QueryValueEx(key, "SteamPath")[0])
    libraries = [steam]
    folders = steam / "steamapps" / "libraryfolders.vdf"
    if folders.is_file():
        for path in re.findall(r'"path"\s+"([^"]+)"', folders.read_text(encoding="utf-8-sig")):
            known = Path(path.replace("\\\\", "\\"))
            if known not in libraries:
                libraries.append(known)
    candidates = []
    for library in libraries:
        apps = library / "steamapps"
        manifest = apps / "appmanifest_570.acf"
        if not manifest.is_file():
            continue
        name = re.search(r'"installdir"\s+"([^"/\\]+)"', manifest.read_text(encoding="utf-8-sig"))
        if name:
            path = apps / "common" / name[1] / "game" / "dota" / "cfg" / "gamestate_integration" / CFG_NAME
            if path.is_file():
                candidates.append(path)
    if len(candidates) != 1:
        raise RuntimeError("Expected one installed Dota 2 GSIstat config.")
    return candidates[0]


def bridge_request(path):
    with LOCAL_HTTP.open(BRIDGE_URL + path, timeout=3) as response:
        return response.read(64)


def bridge_running():
    try:
        return bridge_request("/health") == b"gsistat"
    except URLError:
        return False


def ensure_bridge():
    if bridge_running():
        return
    ports = [port.device for port in comports() if (port.vid, port.pid) == (0x303A, 0x1001)]
    if len(ports) != 1:
        raise RuntimeError("Connect one ESP32-C3 over native USB.")
    with (TEMP / "switch-bridge.log").open("ab") as log:
        process = subprocess.Popen(
            [sys.executable, "-u", str(ROOT / "tools" / "gsi_usb_bridge.py"), ports[0]],
            cwd=ROOT,
            stdout=log,
            stderr=subprocess.STDOUT,
            creationflags=subprocess.CREATE_NO_WINDOW,
        )
    for _ in range(12):
        if bridge_running():
            return
        if process.poll() is not None:
            break
        time.sleep(0.15)
    raise RuntimeError("Could not start the USB bridge on port 8080. Check temp/switch-bridge.log.")


def wifi_address():
    if bridge_running() or any((p.vid, p.pid) == (0x303A, 0x1001) for p in comports()):
        try:
            ensure_bridge()
            return ipaddress.IPv4Address(bridge_request("/device-ip").decode("ascii"))
        except (OSError, RuntimeError, ValueError):
            pass
    if DEVICE.is_file():
        return ipaddress.IPv4Address(json.loads(DEVICE.read_text(encoding="utf-8"))["wifi_address"])
    raise RuntimeError("No saved ESP32 Wi-Fi address. Connect the board over USB once to discover it.")


def remember_wifi(ip):
    DEVICE.write_text(json.dumps({"wifi_address": str(ip)}) + "\n", encoding="utf-8")


def change_destination(cfg):
    original = cfg.read_bytes()
    destinations = list(URI_LINE.finditer(original))
    if len(destinations) != 1:
        raise RuntimeError("Expected one uri entry in the installed GSI config.")
    current = destinations[0][2].decode("ascii")
    if current == BRIDGE_URL + "/gsi":
        ip = wifi_address()
        if ip.is_loopback or ip.is_unspecified or ip.is_multicast:
            raise RuntimeError("The board reported an invalid Wi-Fi address.")
        mode, destination = "Wi-Fi", f"http://{ip}:8080/gsi"
    else:
        match = WIFI_URI.fullmatch(current)
        if not match:
            raise RuntimeError("The GSI config contains an unexpected destination.")
        ip = ipaddress.IPv4Address(match[1])
        ensure_bridge()
        mode, destination = "USB", BRIDGE_URL + "/gsi"
    remember_wifi(ip)

    updated = URI_LINE.sub(lambda match: match[1] + destination.encode("ascii") + match[3], original)
    with tempfile.NamedTemporaryFile(dir=cfg.parent, delete=False) as pending:
        temporary = Path(pending.name)
        try:
            pending.write(updated)
            pending.close()
            if cfg.read_bytes() != original:
                raise RuntimeError("The GSI config changed during the switch. Run the script again.")
            temporary.replace(cfg)
        finally:
            temporary.unlink(missing_ok=True)
    return mode, destination


def main():
    TEMP.mkdir(exist_ok=True)
    try:
        with (TEMP / "switch-transport.lock").open("a+b") as lock:
            lock.seek(0)
            msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
            mode, destination = change_destination(installed_cfg())
        print(f"{mode}: {destination}")
        print("Restart Dota 2 if it was running.")
        return 0
    except (OSError, RuntimeError, ValueError, KeyError) as error:
        print(f"Could not switch GSI transport: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
