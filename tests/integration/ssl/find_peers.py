#!/usr/bin/env python3
"""Discover external OpenSSL and BoringSSL peer tools without linking them."""

import argparse
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]


def _run(binary, args, timeout=10):
    try:
        result = subprocess.run([str(binary)] + list(args), stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, timeout=timeout)
        return result.returncode, result.stdout.decode(errors="replace")
    except (OSError, subprocess.TimeoutExpired) as error:
        return -1, str(error)


def _find_bssl(explicit):
    if explicit:
        return Path(explicit)
    env = os.environ.get("NEXUSFORCE_BSSL")
    if env:
        return Path(env)
    found = shutil.which("bssl")
    if found:
        return Path(found)
    candidates = [
        ROOT / ".tmp/vcpkg-packages/boringssl_x64-linux/tools/boringssl/bssl",
        ROOT / ".tmp/ssl-peers/boringssl/x64-linux/tools/boringssl/bssl",
        ROOT / ".tmp/bssl-vcpkg/tools/boringssl/bssl",
        ROOT / ".tmp/bssl-vcpkg/x64-linux/tools/boringssl/bssl",
        ROOT / ".tmp/bssl-vcpkg/x64-linux/tools/bssl/bssl",
        ROOT / ".tmp/vcpkg-buildtrees/boringssl/x64-linux-rel/bssl",
    ]
    for candidate in candidates:
        if candidate.is_file() and os.access(candidate, os.X_OK):
            return candidate
    return None


def _find_openssl(explicit):
    if explicit:
        return Path(explicit)
    env = os.environ.get("NEXUSFORCE_OPENSSL")
    if env:
        return Path(env)
    found = shutil.which("openssl")
    if found:
        return Path(found)
    return None


def _openssl_capabilities(openssl):
    code, version = _run(openssl, ["version"])
    _, server_help = _run(openssl, ["s_server", "-help"])
    _, client_help = _run(openssl, ["s_client", "-help"])
    return {
        "path": str(openssl),
        "version": version.strip().splitlines()[0] if version.strip() else "unknown",
        "tls12": "-tls1_2" in server_help and "-tls1_2" in client_help,
        "tls13": "-tls1_3" in server_help and "-tls1_3" in client_help,
        "dtls12": "-dtls1_2" in server_help and "-dtls1_2" in client_help,
        "dtls13": "-dtls1_3" in server_help or "-dtls1_3" in client_help,
        "server_alpn": "-alpn" in server_help,
        "client_alpn": "-alpn" in client_help,
        "server_client_cert": "-Verify" in server_help,
        "client_client_cert": "-cert" in client_help,
        "client_session": "-sess_in" in client_help and "-sess_out" in client_help,
        "server_chain": "-cert_chain" in server_help,
    }


def _bssl_capabilities(bssl):
    code, server_help = _run(bssl, ["server", "-help"])
    _, client_help = _run(bssl, ["client", "-help"])
    return {
        "path": str(bssl),
        "version": "BoringSSL bssl tool",
        "tls12": "-min-version" in server_help and "-max-version" in client_help,
        "tls13": "-min-version" in server_help and "-max-version" in client_help,
        "dtls12": False,
        "dtls13": False,
        "server_alpn": False,
        "client_alpn": "-alpn-protos" in client_help,
        "server_client_cert": "-require-any-client-cert" in server_help,
        "client_client_cert": "-cert" in client_help and "-key" in client_help,
        "client_session": "-session-in" in client_help and "-session-out" in client_help,
        "server_chain": "-cert" in server_help,
        "server_www": "-www" in server_help,
        "server_loop": "-loop" in server_help,
    }


def discover_peers(openssl=None, bssl=None):
    openssl_path = _find_openssl(openssl)
    bssl_path = _find_bssl(bssl)
    result = {"openssl": None, "boringssl": None}
    if openssl_path:
        result["openssl"] = _openssl_capabilities(openssl_path)
    if bssl_path:
        result["boringssl"] = _bssl_capabilities(bssl_path)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--openssl", help="OpenSSL executable")
    parser.add_argument("--bssl", help="BoringSSL bssl executable")
    parser.add_argument("--json", action="store_true", help="print JSON")
    args = parser.parse_args()
    peers = discover_peers(args.openssl, args.bssl)
    if args.json:
        print(json.dumps(peers, indent=2, sort_keys=True))
    else:
        for name, info in peers.items():
            if info is None:
                print(f"{name}: NOT FOUND")
            else:
                print(f"{name}: {info['path']} ({info['version']})")
                for key in ("tls12", "tls13", "dtls12", "dtls13", "server_alpn", "client_alpn",
                            "server_client_cert", "client_client_cert", "client_session"):
                    print(f"  {key}={info.get(key)}")
    return 0 if peers["openssl"] or peers["boringssl"] else 1


if __name__ == "__main__":
    sys.exit(main())
