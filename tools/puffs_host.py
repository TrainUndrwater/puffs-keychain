"""Find the keychain on the network: its name (puffs.local) first, then the
address the Mac bridge last saw it at (~/.config/puffs/board_ip). The router
can hand the keychain a new address any time, so nothing is hardcoded."""
import socket
from pathlib import Path
from urllib.parse import urlsplit

BOARD_IP_FILE = Path.home() / ".config/puffs/board_ip"


def keychain_base(device_url: str = "http://puffs.local") -> str:
    device_url = device_url.rstrip("/")
    host = urlsplit(device_url).hostname or "puffs.local"
    try:
        socket.getaddrinfo(host, 80)
        return device_url
    except OSError:
        pass
    try:
        ip = BOARD_IP_FILE.read_text().strip()
    except OSError:
        return device_url
    if ip:
        print(f"{host} didn't resolve; using the keychain's last known address {ip}")
        return "http://" + ip
    return device_url
