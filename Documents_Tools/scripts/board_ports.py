"""board_ports.py : the network ports of the board for all scripts. Read from the headers, not written here.

The application ports come from Common/header/application_config.h, and the datastream ports from
CM4/application/header/ds_app_config.h. Set DS_OLD_PORTS=1 for a board with firmware 0.3 or older: then the
scripts use the numbers before the change (spec network_ports, 2026-12-29).

    import board_ports
    socket.create_connection((IP, board_ports.CONSOLE), 3)
    board_ports.connect(IP, board_ports.FW_UPDATE, 5)     tries the old number too, if the board refuses the new one

`python3 board_ports.py` prints the table.
"""
import os
import re
import socket

_ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
_APP = "Common/header/application_config.h"
_DS = "CM4/application/header/ds_app_config.h"
# name: (protocol, service, macro, header, number in firmware 0.3 and older)
SERVICES = {
    "CONSOLE":   ("TCP", "Text console", "TCP_CLI_PORT", _APP, 2008),
    "DS_TCP":    ("TCP", "Datastream", "DS_TCP_PORT", _DS, 2009),
    "LOG_DUMP":  ("TCP", "Log dump", "LOG_DUMP_PORT", _APP, 2011),
    "DS_UDP":    ("UDP", "Datastream and discovery", "DS_UDP_PORT", _DS, 2011),
    "STREAM":    ("UDP", "Data stream", "DS_STREAM_PORT", _DS, 2012),
    "DEBUG_LOG": ("TCP", "Debug log", "TCP_DEBUG_LOG_PORT", _APP, 2020),
    "FW_UPDATE": ("TCP", "Firmware update", "FW_UPDATE_PORT", _APP, 2025),
    "PANEL":     ("TCP", "Control panel", "CONTROL_PANEL_PORT", _APP, 2030),
}


def header_port(macro, header, root=_ROOT):
    """The number of a port macro in its header, or None."""
    with open(os.path.join(root, header), encoding="utf-8", errors="replace") as f:
        m = re.search(rf"^\s*#define\s+{macro}\s+\(?(\d+)", f.read(), re.M)
    return int(m[1]) if m else None


OLD = os.environ.get("DS_OLD_PORTS") == "1"
NEW_PORTS = {k: header_port(v[2], v[3]) for k, v in SERVICES.items()}
if None in NEW_PORTS.values():
    raise SystemExit(f"board_ports: a port macro is not in its header: {NEW_PORTS}")
PORTS = {k: v[4] for k, v in SERVICES.items()} if OLD else NEW_PORTS
CONSOLE, DS_TCP, LOG_DUMP, DS_UDP = (PORTS[k] for k in ("CONSOLE", "DS_TCP", "LOG_DUMP", "DS_UDP"))
STREAM, DEBUG_LOG, FW_UPDATE, PANEL = (PORTS[k] for k in ("STREAM", "DEBUG_LOG", "FW_UPDATE", "PANEL"))
LLMNR = 5355        # board name, UDP: a standard number, not from a header
_OLD_TCP = {NEW_PORTS[k]: v[4] for k, v in SERVICES.items() if v[0] == "TCP"}


def connect(ip, port, timeout):
    """Connect to a TCP service. If the board refuses the new number, try the number of firmware 0.3 and older."""
    try:
        return socket.create_connection((ip, port), timeout)
    except ConnectionRefusedError:
        if port not in _OLD_TCP:
            raise
        return socket.create_connection((ip, _OLD_TCP[port]), timeout)


if __name__ == "__main__":
    for k, v in SERVICES.items():
        print(f"{v[0]} {PORTS[k]:<6} {v[1]:<25} board_ports.{k}")
