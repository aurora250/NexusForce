#!/usr/bin/env python3
"""Run external HTTP/3 interop suites against NexusForceHttp3ServerExample.

The script starts the example server (TCP 8080 + UDP h3 port) and then runs
`h3spec` against the UDP port. Install h3spec (https://github.com/h3spec/h3spec)
or provide --h3spec. Exit code 77 means "tool not installed, skipped".

Examples:
    python tests/integration/http3/run_interop.py --binary build/bin/NexusForceHttp3ServerExample
    python tests/integration/http3/run_interop.py --binary ... --h3spec /usr/local/bin/h3spec
"""

from __future__ import annotations

import argparse
import os
import shutil
import socket
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
SKIP = 77


def free_udp_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def wait_for_udp(port: int, timeout: float = 10.0) -> bool:
    deadline = time.time() + timeout
    while time.time() < deadline:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
            sock.settimeout(0.2)
            try:
                sock.connect(("127.0.0.1", port))
                sock.send(b"\x00")
                return True
            except OSError:
                time.sleep(0.1)
    return False


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", default=None, help="NexusForceHttp3ServerExample path")
    parser.add_argument("--h3spec", default=None, help="h3spec executable path")
    args = parser.parse_args()

    binary = Path(args.binary) if args.binary else None
    if binary is None or not binary.exists():
        for candidate in ROOT.glob("cmake-build-*/bin/*/NexusForceHttp3ServerExample*"):
            if candidate.is_file():
                binary = candidate
                break
    if binary is None or not binary.exists():
        print("server example binary not found; build NexusForceHttp3ServerExample first", file=sys.stderr)
        return 1

    h3spec = Path(args.h3spec) if args.h3spec else None
    if h3spec is None:
        located = shutil.which("h3spec")
        h3spec = Path(located) if located else None
    if h3spec is None or not h3spec.exists():
        print("h3spec not installed; interop skipped")
        return SKIP

    cert = ROOT / "tests/resource/test-server.crt"
    key = ROOT / "tests/resource/test-server.key"
    port = free_udp_port()
    server = subprocess.Popen(
        [str(binary), str(cert), str(key), str(port)],
        cwd=str(ROOT),
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
    )
    try:
        if not wait_for_udp(port):
            print("server did not start", file=sys.stderr)
            return 1
        result = subprocess.run(
            [str(h3spec), "--host", "127.0.0.1", "--port", str(port)],
            cwd=str(ROOT),
            timeout=300,
        )
        return result.returncode
    finally:
        server.terminate()
        try:
            server.wait(timeout=5)
        except subprocess.TimeoutExpired:
            server.kill()


if __name__ == "__main__":
    sys.exit(main())
