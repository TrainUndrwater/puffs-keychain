"""Find the keychain on the network: the address the Mac bridge last saw it at (~/.config/puffs/board_ip, kept fresh by
its check-ins) first, then its name (puffs.local). The name is asked for IPv4 only: the Mac waits 5 s for an IPv6
address Puffs doesn't have, at every lookup (30 Dec: 10 s a request; Puffs itself answers in 15 ms)."""
import socket
from pathlib import Path
from urllib.parse import urlsplit

BOARD_IP_FILE = Path.home() / ".config/puffs/board_ip"


def _answers(ip: str, port: int) -> bool:
    try:
        socket.create_connection((ip, port), timeout=1.5).close()
        return True
    except OSError:
        return False


def keychain_base(device_url: str = "http://puffs.local") -> str:
    device_url = device_url.rstrip("/")
    u = urlsplit(device_url)
    host, port = u.hostname or "puffs.local", u.port or 80
    try:
        saved = BOARD_IP_FILE.read_text().strip()
    except OSError:
        saved = ""
    tail = f":{u.port}" if u.port else ""
    if saved and host.endswith(".local") and _answers(saved, port):
        return f"http://{saved}{tail}"
    try:
        ip = socket.getaddrinfo(host, port, socket.AF_INET, socket.SOCK_STREAM)[0][4][0]
        return f"http://{ip}{tail}"
    except OSError:
        pass
    if saved:
        print(f"{host} didn't resolve; using the keychain's last known address")
        return f"http://{saved}{tail}"
    return device_url


def keychain_host() -> str:
    """The bare host, for tools with a --host option."""
    return urlsplit(keychain_base()).netloc
