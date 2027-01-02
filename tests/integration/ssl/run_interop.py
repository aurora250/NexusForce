#!/usr/bin/env python3
"""Run real TLS/DTLS interoperability probes against OpenSSL and BoringSSL peers."""

import argparse
import hashlib
import json
import os
import re
import shutil
import socket
import subprocess
import sys
import time
from pathlib import Path

from find_peers import discover_peers

ROOT = Path(__file__).resolve().parents[3]
FIX = ROOT / "tests/resource/crypto/ecc-dtls"
TMP = ROOT / ".tmp/ssl-interop"
DEFAULT_PROBE = ROOT / ".tmp/ssl-interop-cmake/bin/interop_probe"
CLIENT_MSG = "hello-interop"
HTTP_MSG = "GET / HTTP/1.0\r\nHost: localhost\r\n\r\n"
SERVER_HELLO = "server-dtls\n"


def tcp_port():
    sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    sock.bind(("127.0.0.1", 0))
    port = sock.getsockname()[1]
    sock.close()
    return port


def udp_pair():
    first = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    second = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    first.bind(("127.0.0.1", 0))
    second.bind(("127.0.0.1", 0))
    ports = (first.getsockname()[1], second.getsockname()[1])
    first.close()
    second.close()
    return ports


def run_command(command, timeout, input_text=None, env=None):
    try:
        result = subprocess.run(command, input=input_text, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, text=True, timeout=timeout, env=env)
        return result.returncode, result.stdout
    except subprocess.TimeoutExpired as error:
        output = error.stdout or ""
        if isinstance(output, bytes):
            output = output.decode(errors="replace")
        return -1, output + "\n<TIMEOUT>"


def finish_process(process, timeout=2.0):
    try:
        output, _ = process.communicate(timeout=timeout)
        return process.returncode, output or ""
    except subprocess.TimeoutExpired:
        process.kill()
        output, _ = process.communicate()
        return process.returncode, output or ""


def start_process(command, env, input_text=None, delay=0.6):
    process = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                               stderr=subprocess.STDOUT, text=True, env=env)
    if input_text is not None:
        process.stdin.write(input_text)
        process.stdin.flush()
    time.sleep(delay)
    return process


def probe_env(probe):
    env = dict(os.environ)
    prefix_lib = ROOT / ".tmp/nf-interop-prefix/lib"
    if prefix_lib.is_dir():
        env["LD_LIBRARY_PATH"] = str(prefix_lib) + os.pathsep + env.get("LD_LIBRARY_PATH", "")
    return env


def count_conn_ok(output, role, connection):
    return f"HANDSHAKE role={role} conn={connection} ok=1" in output


def handshake_line(output, role, connection):
    marker = f"HANDSHAKE role={role} conn={connection} ok=1"
    match = re.search(rf"^{re.escape(marker)}.*$", output, re.MULTILINE)
    return match.group(0) if match else None


def protocol_of(version):
    return "tls1.3" if version.endswith("1.3") else "tls1.2"


def data_bytes(output, connection):
    match = re.search(rf"^DATA conn={connection} bytes=(\d+)", output, re.MULTILINE)
    return int(match.group(1)) if match else 0


def data_sha256(output, connection):
    match = re.search(rf"^DATA conn={connection} bytes=(\d+).*?sha256=([0-9a-f]{{64}})\s*$",
                      output, re.MULTILINE)
    return match.group(2) if match else None


def data_matches(output, connection, expected_text):
    expected = hashlib.sha256(expected_text.encode()).hexdigest()
    return data_sha256(output, connection) == expected


def echo_ok(output, connection):
    return f"ECHO conn={connection} ok=1" in output


def client_ok(output, connections, expect_alpn=None, require_reused=None, expect_protocol=None,
              expect_data=None):
    for connection in range(1, connections + 1):
        if not count_conn_ok(output, "client", connection):
            return False
        if data_bytes(output, connection) <= 0:
            return False
        if expect_protocol:
            line = handshake_line(output, "client", connection)
            if line is None or f" protocol={expect_protocol} " not in line:
                return False
        if expect_data is not None:
            if connection > len(expect_data) or not data_matches(output, connection, expect_data[connection - 1]):
                return False
    if expect_alpn and f" alpn={expect_alpn} " not in output:
        return False
    if require_reused is not None:
        marker = f"HANDSHAKE role=client conn={require_reused} ok=1"
        match = re.search(rf"^{re.escape(marker)}.*$", output, re.MULTILINE)
        if not match or "session_reused=1" not in match.group(0):
            return False
    return True


def server_ok(output, connections, expect_alpn=None, require_reused=None, expect_protocol=None,
              require_echo=False, expect_data=None):
    for connection in range(1, connections + 1):
        if not count_conn_ok(output, "server", connection):
            return False
        if data_bytes(output, connection) <= 0:
            return False
        if expect_protocol:
            line = handshake_line(output, "server", connection)
            if line is None or f" protocol={expect_protocol} " not in line:
                return False
        if require_echo and not echo_ok(output, connection):
            return False
        if expect_data is not None:
            if connection > len(expect_data) or not data_matches(output, connection, expect_data[connection - 1]):
                return False
    if expect_alpn and f" alpn={expect_alpn} " not in output:
        return False
    if require_reused is not None:
        marker = f"HANDSHAKE role=server conn={require_reused} ok=1"
        match = re.search(rf"^{re.escape(marker)}.*$", output, re.MULTILINE)
        if not match or "session_reused=1" not in match.group(0):
            return False
    return True


class Harness:
    def __init__(self, probe, peers, timeout, verbose, env, filter_text=None):
        self.probe = str(probe)
        self.peers = peers
        self.openssl_info = peers["openssl"]
        self.bssl_info = peers["boringssl"]
        self.openssl = self.openssl_info["path"] if self.openssl_info else None
        self.bssl = self.bssl_info["path"] if self.bssl_info else None
        self.timeout = timeout
        self.verbose = verbose
        self.env = env
        self.filter = filter_text
        self.results = []
        self.defects = []

    def result(self, name, status, detail="", outputs=None):
        self.results.append((name, status, detail))
        line = f"[{status}] {name}"
        if detail:
            line += f" -- {detail}"
        print(line, flush=True)
        if status in ("DEFECT", "FAIL") and outputs:
            for label, text in outputs:
                print(f"  {label}:", flush=True)
                for output_line in (text or "").splitlines()[-20:]:
                    print(f"    {output_line}", flush=True)
        elif self.verbose and outputs:
            for label, text in outputs:
                print(f"  {label}:", flush=True)
                for output_line in (text or "").splitlines()[-20:]:
                    print(f"    {output_line}", flush=True)

    def classify(self, name, expected, actual_ok, known_defect, detail, outputs):
        if expected == "success":
            bad = not actual_ok
        else:
            bad = actual_ok
        if bad:
            if known_defect:
                self.defects.append((name, detail))
                self.result(name, "DEFECT", detail, outputs)
            else:
                self.result(name, "FAIL", detail, outputs)
        else:
            note = detail
            if known_defect:
                note = "known defect no longer reproduced"
            self.result(name, "PASS", note, outputs)

    def skip(self, name, reason):
        if self.filter and self.filter not in name:
            return
        self.result(name, "SKIP", reason)

    def peer_available(self, tool, name):
        if tool == "openssl" and self.openssl is None:
            self.skip(name, "OpenSSL executable not found")
            return False
        if tool == "boringssl" and self.bssl is None:
            self.skip(name, "BoringSSL bssl tool not found")
            return False
        return True

    def openssl_server_command(self, tool, port, version, server_extra, connections, transport, quiet):
        if tool == "openssl":
            command = [str(self.openssl), "s_server", "-accept", str(port),
                       "-cert", str(FIX / "server-rsa.crt"), "-cert_chain", str(FIX / "ca.crt"),
                       "-key", str(FIX / "server-rsa.key")]
            if transport == "tcp":
                command += ["-tls1_2" if version == "tls1.2" else "-tls1_3"]
            else:
                command += ["-dtls1_2", "-listen"]
            if quiet:
                command += ["-quiet"]
            command += server_extra
            if "-naccept" not in command:
                command += ["-naccept", str(connections)]
            return command
        command = [str(self.bssl), "server", "-accept", str(port),
                   "-cert", str(TMP / "server-rsa-chain.pem"), "-key", str(FIX / "server-rsa.key")]
        if version == "tls1.2":
            command += ["-min-version", "tls1.2", "-max-version", "tls1.2"]
        else:
            command += ["-min-version", "tls1.3", "-max-version", "tls1.3"]
        command += server_extra
        if connections > 1 and "-loop" not in command:
            command += ["-loop"]
        return command

    def external_server_case(self, name, tool, version, server_extra, client_extra=None, *,
                             transport="tcp", message=CLIENT_MSG, expected="success",
                             known_defect=False, connections=1, expect_alpn=None,
                             require_reused=None, expect_server_contains=None,
                             expect_client_contains=None, server_input=None, quiet=True,
                             server_version=None, client_version=None):
        if self.filter and self.filter not in name:
            return
        if not self.peer_available(tool, name):
            return
        server_extra = list(server_extra)
        client_extra = list(client_extra or [])
        server_version = server_version or version
        client_version = client_version or version
        if transport == "tcp":
            port = tcp_port()
        else:
            port, _ = udp_pair()
        command = self.openssl_server_command(tool, port, server_version, server_extra, connections,
                                              transport, quiet)
        process = start_process(command, self.env, server_input)
        probe_command = [
            self.probe, "client", "--transport", transport, "--version", client_version,
            "--host", "127.0.0.1", "--port", str(port), "--identity", "localhost",
            "--sni", "localhost", "--ca", str(FIX / "ca.crt"), "--message", message,
            "--read-timeout-ms", "1200", "--connections", str(connections),
        ] + client_extra
        if self.verbose:
            print("+", " ".join(command), flush=True)
            print("+", " ".join(probe_command), flush=True)
        rc, output = run_command(probe_command, self.timeout, env=self.env)
        server_rc, server_output = finish_process(process)
        detail = f"probe_rc={rc} server_rc={server_rc}"
        if expected == "success":
            ok = rc == 0 and client_ok(output, connections, expect_alpn, require_reused,
                                       expect_protocol=protocol_of(client_version))
        else:
            ok = not (rc != 0 and "ok=0" in output)
        if expect_client_contains:
            ok = ok and all(marker in output for marker in expect_client_contains)
        if expect_server_contains:
            ok = ok and all(marker in server_output for marker in expect_server_contains)
        if not ok:
            detail += " " + client_error(output)
        self.classify(name, expected, ok, known_defect, detail,
                      [("probe", output), ("peer", server_output)])

    def external_client_case(self, name, tool, version, server_extra, client_extra=None, *,
                             transport="tcp", message=CLIENT_MSG, expected="success",
                             known_defect=False, expect_alpn=None, require_reused=None,
                             client_version=None, expect_server_contains=None,
                             expect_client_contains=None, client_ca=None):
        if self.filter and self.filter not in name:
            return
        if not self.peer_available(tool, name):
            return
        server_extra = list(server_extra)
        client_extra = list(client_extra or [])
        client_version = client_version or version
        if transport == "tcp":
            port = tcp_port()
            client_port = 0
            server_command = [
                self.probe, "server", "--transport", "tcp", "--version", version,
                "--host", "127.0.0.1", "--port", str(port),
                "--cert", str(TMP / "server-rsa-chain.pem"), "--key", str(FIX / "server-rsa.key"),
                "--ca", str(FIX / "ca.crt"), "--connections", "1",
            ] + server_extra
        else:
            port, client_port = udp_pair()
            server_command = [
                self.probe, "server", "--transport", "udp", "--version", version,
                "--host", "127.0.0.1", "--port", str(port), "--peer-host", "127.0.0.1",
                "--peer-port", str(client_port),
                "--cert", str(TMP / "server-rsa-chain.pem"), "--key", str(FIX / "server-rsa.key"),
                "--ca", str(FIX / "ca.crt"), "--connections", "1",
            ] + server_extra
        process = start_process(server_command, self.env, delay=0.5)
        client_command = self.external_client_command(tool, version, port, client_port, transport,
                                                      client_extra, client_version,
                                                      client_ca or str(FIX / "ca.crt"))
        if self.verbose:
            print("+", " ".join(server_command), flush=True)
            print("+", " ".join(client_command), flush=True)
        rc, output = run_command(client_command, self.timeout, input_text=message, env=self.env)
        server_rc, server_output = finish_process(process)
        detail = f"client_rc={rc} server_rc={server_rc}"
        if expected == "success":
            ok = server_rc == 0 and server_ok(server_output, 1, expect_alpn, require_reused,
                                              expect_protocol=protocol_of(version), require_echo=True,
                                              expect_data=[message])
            if rc != 0:
                ok = False
        else:
            failed = rc != 0 or "ok=0" in server_output
            ok = not failed
        if expect_server_contains:
            ok = ok and all(marker in server_output for marker in expect_server_contains)
        if expect_client_contains:
            ok = ok and all(marker in output for marker in expect_client_contains)
        if not ok:
            detail += " " + client_error(output) + " " + server_error(server_output)
        self.classify(name, expected, ok, known_defect, detail,
                      [("peer", output), ("probe", server_output)])

    def external_client_command(self, tool, version, port, client_port, transport, extra, client_version,
                                ca_file=None):
        ca_file = ca_file or str(FIX / "ca.crt")
        if tool == "openssl":
            command = [str(self.openssl), "s_client", "-connect", f"127.0.0.1:{port}",
                       "-servername", "localhost", "-verify_hostname", "localhost",
                       "-CAfile", ca_file, "-verify_return_error"]
            if transport == "udp":
                command += ["-dtls1_2", "-bind", f"127.0.0.1:{client_port}"]
            else:
                command += ["-tls1_2" if client_version == "tls1.2" else "-tls1_3"]
            command += extra
        else:
            command = [str(self.bssl), "client", "-connect", f"127.0.0.1:{port}",
                       "-root-certs", ca_file, "-server-name", "localhost",
                       "-min-version", client_version, "-max-version", client_version] + extra
        return command

    def resumption_server_case(self, name, tool, version, *, known_defect=False, tls12_legacy=False):
        if self.filter and self.filter not in name:
            return
        if not self.peer_available(tool, name):
            return
        port = tcp_port()
        server_extra = ["-www"]
        if tool == "openssl":
            server_extra += ["-naccept", "2"]
        server_command = self.openssl_server_command(tool, port, version, server_extra, 2, "tcp", True)
        process = start_process(server_command, self.env, delay=0.6)
        probe_command = [
            self.probe, "client", "--transport", "tcp", "--version", version,
            "--host", "127.0.0.1", "--port", str(port), "--identity", "localhost",
            "--sni", "localhost", "--ca", str(FIX / "ca.crt"), "--message", HTTP_MSG,
            "--read-timeout-ms", "1200", "--connections", "2",
        ]
        rc, output = run_command(probe_command, self.timeout, env=self.env)
        server_rc, server_output = finish_process(process)
        detail = f"probe_rc={rc} server_rc={server_rc}"
        if known_defect:
            reused = rc == 0 and client_ok(output, 2, require_reused=2,
                                           expect_protocol=protocol_of(version))
            if not reused:
                detail += " " + client_error(output)
            self.classify(name, "success", reused, True, detail,
                          [("probe", output), ("peer", server_output)])
        else:
            ok = rc == 0 and client_ok(output, 2, require_reused=2,
                                       expect_protocol=protocol_of(version))
            if not ok:
                detail += " " + client_error(output)
            self.classify(name, "success", ok, False, detail,
                          [("probe", output), ("peer", server_output)])

    def resumption_client_case(self, name, tool, version, *, known_defect=False):
        if self.filter and self.filter not in name:
            return
        if not self.peer_available(tool, name):
            return
        port = tcp_port()
        server_command = [
            self.probe, "server", "--transport", "tcp", "--version", version,
            "--host", "127.0.0.1", "--port", str(port),
            "--cert", str(TMP / "server-rsa-chain.pem"), "--key", str(FIX / "server-rsa.key"),
            "--ca", str(FIX / "ca.crt"), "--connections", "2",
        ]
        process = start_process(server_command, self.env, delay=0.5)
        session_file = TMP / f"session-{tool}-{version}-{os.getpid()}.pem"
        if session_file.exists():
            session_file.unlink()
        extra = []
        if tool == "openssl":
            extra += ["-ign_eof"]
        first = self.external_client_command(tool, version, port, 0, "tcp",
                                             extra + ["-sess_out" if tool == "openssl" else "-session-out",
                                                      str(session_file)], version)
        rc1, out1 = run_command(first, self.timeout, input_text="first\n", env=self.env)
        second_extra = list(extra)
        if tool == "openssl":
            second_extra += ["-sess_in", str(session_file)]
        else:
            second_extra += ["-session-in", str(session_file)]
        second = self.external_client_command(tool, version, port, 0, "tcp", second_extra, version)
        rc2, out2 = run_command(second, self.timeout, input_text="second\n", env=self.env)
        server_rc, server_output = finish_process(process)
        second_text = out2
        if tool == "openssl":
            reused = "Reused," in second_text
        else:
            reused = "Resumed session: yes" in second_text
        detail = f"client1_rc={rc1} client2_rc={rc2} server_rc={server_rc}"
        if known_defect:
            detail += f" reused={reused}"
            self.classify(name, "success", rc1 == 0 and rc2 == 0 and reused, True, detail,
                          [("peer1", out1), ("peer2", out2), ("probe", server_output)])
        else:
            ok = rc1 == 0 and rc2 == 0 and reused and server_rc == 0
            ok = ok and server_ok(server_output, 2, expect_protocol=protocol_of(version),
                                  require_echo=True, expect_data=["first\n", "second\n"])
            if tool == "openssl" and version == "tls1.2":
                ok = ok and "session_reused=1" in server_output
            if not ok:
                detail += " " + client_error(out2) + " " + server_error(server_output)
            self.classify(name, "success", ok, False, detail,
                          [("peer1", out1), ("peer2", out2), ("probe", server_output)])

    def self_case(self, name, transport, version, *, session=False, check_server_reused=False,
                  known_defect=False):
        if self.filter and self.filter not in name:
            return
        if transport == "tcp":
            port = tcp_port()
            server_command = [
                self.probe, "server", "--transport", "tcp", "--version", version,
                "--host", "127.0.0.1", "--port", str(port),
                "--cert", str(TMP / "server-rsa-chain.pem"), "--key", str(FIX / "server-rsa.key"),
                "--ca", str(FIX / "ca.crt"), "--connections", "2" if session else "1",
            ]
            client_extra = ["--connections", "2" if session else "1"]
            client_command_base = [self.probe, "client", "--transport", "tcp", "--version", version,
                                   "--host", "127.0.0.1", "--port", str(port), "--identity", "localhost",
                                   "--sni", "localhost", "--ca", str(FIX / "ca.crt"),
                                   "--message", CLIENT_MSG, "--read-timeout-ms", "1200"]
        else:
            port, client_port = udp_pair()
            server_command = [
                self.probe, "server", "--transport", "udp", "--version", version,
                "--host", "127.0.0.1", "--port", str(port), "--peer-host", "127.0.0.1",
                "--peer-port", str(client_port),
                "--cert", str(TMP / "server-rsa-chain.pem"), "--key", str(FIX / "server-rsa.key"),
                "--ca", str(FIX / "ca.crt"), "--connections", "1",
            ]
            client_extra = ["--local-port", str(client_port)]
            client_command_base = [self.probe, "client", "--transport", "udp", "--version", version,
                                   "--host", "127.0.0.1", "--port", str(port), "--identity", "localhost",
                                   "--sni", "localhost", "--ca", str(FIX / "ca.crt"),
                                   "--message", CLIENT_MSG, "--read-timeout-ms", "1200"]
        process = start_process(server_command, self.env, delay=0.4)
        client_command = client_command_base + client_extra
        rc, output = run_command(client_command, self.timeout, env=self.env)
        server_rc, server_output = finish_process(process)
        connections = 2 if session else 1
        expected_data = [CLIENT_MSG] * connections
        ok = rc == 0 and client_ok(output, connections, require_reused=2 if session else None,
                                   expect_protocol=protocol_of(version), expect_data=expected_data)
        ok = ok and server_rc == 0 and server_ok(server_output, connections,
                                                  expect_protocol=protocol_of(version), require_echo=True,
                                                  expect_data=expected_data)
        if check_server_reused:
            marker = "HANDSHAKE role=server conn=2 ok=1"
            match = re.search(rf"^{re.escape(marker)}.*$", server_output, re.MULTILINE)
            ok = ok and match is not None and "session_reused=1" in match.group(0)
        detail = f"client_rc={rc} server_rc={server_rc}"
        self.classify(name, "success", ok, known_defect, detail,
                      [("probe", output), ("server", server_output)])


def client_error(output):
    for line in output.splitlines():
        if "error=" in line or "<TIMEOUT>" in line:
            return line.strip()[:200]
    return ""


def server_error(output):
    for line in output.splitlines():
        if "ok=0" in line or "<TIMEOUT>" in line:
            return line.strip()[:200]
    return ""


def prepare(openssl):
    TMP.mkdir(parents=True, exist_ok=True)
    ca = FIX / "ca.crt"
    for name in ("server-rsa", "server-ec", "client-rsa"):
        cert = FIX / f"{name}.crt"
        chain = TMP / f"{name}-chain.pem"
        chain.write_bytes(cert.read_bytes() + ca.read_bytes())
    wrong_ca = TMP / "wrong-ca.crt"
    wrong_key = TMP / "wrong-ca.key"
    if not wrong_ca.exists() or not wrong_key.exists():
        run_command([str(openssl), "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "1",
                     "-subj", "/CN=Wrong Interop CA", "-keyout", str(wrong_key),
                     "-out", str(wrong_ca)], 30)
    if not wrong_ca.exists():
        raise RuntimeError("failed to generate wrong CA")


def build_cases(harness):
    h = harness
    # OpenSSL server, NexusForce client.
    h.external_server_case(
        "openssl-tls13-server-nexus-client", "openssl", "tls1.3",
        ["-www", "-alpn", "h2,http/1.1", "-tlsextdebug"],
        ["--alpn", "h2"], message=HTTP_MSG, expect_alpn="h2",
        expect_server_contains=["server name", "localhost"], quiet=False)
    h.external_server_case(
        "openssl-tls12-server-nexus-client", "openssl", "tls1.2",
        ["-www", "-alpn", "h2,http/1.1", "-tlsextdebug"],
        ["--alpn", "h2"], message=HTTP_MSG, expect_alpn="h2",
        expect_server_contains=["server name", "localhost"], quiet=False)
    h.external_server_case(
        "openssl-tls12-server-nexus-client-mtls", "openssl", "tls1.2",
        ["-www", "-Verify", "1", "-CAfile", str(FIX / "ca.crt")],
        ["--cert", str(TMP / "client-rsa-chain.pem"), "--key", str(FIX / "client-rsa.key")],
        message=HTTP_MSG)
    h.external_server_case(
        "openssl-tls13-server-nexus-client-mtls", "openssl", "tls1.3",
        ["-www", "-Verify", "1", "-CAfile", str(FIX / "ca.crt")],
        ["--cert", str(TMP / "client-rsa-chain.pem"), "--key", str(FIX / "client-rsa.key")],
        message=HTTP_MSG)
    h.external_server_case(
        "openssl-tls13-server-nexus-client-wrong-ca", "openssl", "tls1.3",
        ["-www"], ["--ca", str(TMP / "wrong-ca.crt")], message=HTTP_MSG, expected="failure",
        expect_client_contains=["server certificate verification failed"])
    h.external_server_case(
        "openssl-tls13-server-nexus-client-required-revocation", "openssl", "tls1.3",
        ["-www"], ["--revocation-policy", "required"], message=HTTP_MSG, expected="failure",
        expect_client_contains=["revocation"])
    h.external_server_case(
        "openssl-tls12-server-nexus-client-required-revocation", "openssl", "tls1.2",
        ["-www"], ["--revocation-policy", "required"], message=HTTP_MSG, expected="failure",
        expect_client_contains=["revocation"])
    h.external_server_case(
        "openssl-tls13-server-nexus-client-wrong-hostname", "openssl", "tls1.3",
        ["-www"], ["--identity", "wrong.example", "--sni", "localhost"], message=HTTP_MSG,
        expected="failure", expect_client_contains=["server certificate verification failed"])
    h.external_server_case(
        "openssl-tls13-server-nexus-client-alpn-mismatch", "openssl", "tls1.3",
        ["-www", "-alpn", "http/1.1"], ["--alpn", "h2"], message=HTTP_MSG, expected="failure")
    h.external_server_case(
        "openssl-tls12-server-nexus-client-version-mismatch", "openssl", "tls1.3",
        ["-www"], message=HTTP_MSG, expected="failure", client_version="tls1.3",
        server_version="tls1.2")
    h.external_server_case(
        "openssl-tls12-server-nexus-client-missing-client-cert", "openssl", "tls1.2",
        ["-www", "-Verify", "1", "-CAfile", str(FIX / "ca.crt")], message=HTTP_MSG,
        expected="failure")
    h.resumption_server_case("openssl-tls12-server-nexus-client-session", "openssl", "tls1.2")
    h.resumption_server_case("openssl-tls13-server-nexus-client-session", "openssl", "tls1.3")
    h.external_server_case(
        "openssl-dtls12-server-nexus-client", "openssl", "dtls1.2",
        ["-alpn", "h2"], ["--alpn", "h2"], transport="udp", message="hello-dtls",
        server_input=SERVER_HELLO, expect_alpn="h2", quiet=False)
    h.skip("openssl-dtls13-server-nexus-client", "OpenSSL 3.5.5 s_server has no -dtls1_3")

    # OpenSSL client, NexusForce server.
    h.external_client_case(
        "openssl-tls13-client-nexus-server", "openssl", "tls1.3",
        ["--alpn", "h2,http/1.1"], ["--alpn", "h2"], message=CLIENT_MSG + "\n",
        expect_alpn="h2")
    h.external_client_case(
        "openssl-tls12-client-nexus-server", "openssl", "tls1.2",
        ["--alpn", "h2,http/1.1"], ["-alpn", "h2"],
        message=CLIENT_MSG + "\n", expect_alpn="h2")
    h.external_client_case(
        "openssl-tls12-client-nexus-server-default", "openssl", "tls1.2", [],
        [], message=CLIENT_MSG + "\n")
    h.external_client_case(
        "openssl-tls13-client-nexus-server-mtls", "openssl", "tls1.3",
        ["--require-client-cert"], ["-cert", str(TMP / "client-rsa-chain.pem"),
                                    "-key", str(FIX / "client-rsa.key")], message=CLIENT_MSG + "\n")
    h.external_client_case(
        "openssl-tls12-client-nexus-server-mtls", "openssl", "tls1.2",
        ["--require-client-cert"], ["-cert", str(TMP / "client-rsa-chain.pem"),
                                    "-key", str(FIX / "client-rsa.key")], message=CLIENT_MSG + "\n")
    h.external_client_case(
        "openssl-tls13-client-nexus-server-missing-client-cert", "openssl", "tls1.3",
        ["--require-client-cert"], [], message=CLIENT_MSG + "\n", expected="failure",
        expect_server_contains=["client certificate is required"])
    h.external_client_case(
        "openssl-tls13-client-nexus-server-required-revocation", "openssl", "tls1.3",
        ["--revocation-policy", "required", "--require-client-cert"],
        ["-cert", str(TMP / "client-rsa-chain.pem"), "-key", str(FIX / "client-rsa.key")],
        message=CLIENT_MSG + "\n", expected="failure", expect_server_contains=["revocation"])
    h.external_client_case(
        "openssl-tls13-client-nexus-server-wrong-ca", "openssl", "tls1.3",
        [], [], message=CLIENT_MSG + "\n", expected="failure", client_ca=str(TMP / "wrong-ca.crt"),
        expect_client_contains=["Verification error"])
    h.external_client_case(
        "openssl-tls13-client-nexus-server-version-mismatch", "openssl", "tls1.2",
        [], [], message=CLIENT_MSG + "\n", expected="failure", client_version="tls1.3",
        expect_server_contains=["no common TLS"])
    h.external_client_case(
        "openssl-tls13-client-nexus-server-alpn-mismatch", "openssl", "tls1.3",
        ["--alpn", "http/1.1"], ["-alpn", "h2"], message=CLIENT_MSG + "\n",
        expected="failure", expect_server_contains=["no application protocol"])
    h.external_client_case(
        "openssl-dtls12-client-nexus-server", "openssl", "dtls1.2",
        ["--alpn", "h2,http/1.1"], ["-alpn", "h2"], transport="udp",
        message="hello-dtls\n", expect_alpn="h2")
    h.resumption_client_case("openssl-tls12-client-nexus-server-session", "openssl", "tls1.2")
    h.resumption_client_case("openssl-tls13-client-nexus-server-session", "openssl", "tls1.3")
    h.skip("openssl-dtls13-client-nexus-server", "OpenSSL 3.5.5 s_client has no -dtls1_3")

    # BoringSSL server, NexusForce client.
    h.external_server_case(
        "boringssl-tls13-server-nexus-client", "boringssl", "tls1.3",
        ["-www"], message=HTTP_MSG, expect_client_contains=["Client sent SNI: localhost"])
    h.external_server_case(
        "boringssl-tls12-server-nexus-client", "boringssl", "tls1.2",
        ["-www"], message=HTTP_MSG)
    h.external_server_case(
        "boringssl-tls13-server-nexus-client-mtls", "boringssl", "tls1.3",
        ["-www", "-require-any-client-cert"],
        ["--cert", str(TMP / "client-rsa-chain.pem"), "--key", str(FIX / "client-rsa.key")],
        message=HTTP_MSG)
    h.external_server_case(
        "boringssl-tls12-server-nexus-client-mtls", "boringssl", "tls1.2",
        ["-www", "-require-any-client-cert"],
        ["--cert", str(TMP / "client-rsa-chain.pem"), "--key", str(FIX / "client-rsa.key")],
        message=HTTP_MSG)
    h.external_server_case(
        "boringssl-tls13-server-nexus-client-wrong-ca", "boringssl", "tls1.3",
        ["-www"], ["--ca", str(TMP / "wrong-ca.crt")], message=HTTP_MSG, expected="failure")
    h.external_server_case(
        "boringssl-tls12-server-nexus-client-version-mismatch", "boringssl", "tls1.2",
        ["-www"], message=HTTP_MSG, expected="failure", server_version="tls1.2",
        client_version="tls1.3")
    h.resumption_server_case("boringssl-tls12-server-nexus-client-session", "boringssl", "tls1.2")
    h.skip("boringssl-tls13-server-nexus-client-session",
           "bssl server does not issue TLS1.3 session tickets (client reports no-session)")
    h.skip("boringssl-server-alpn",
           "bssl server has no ALPN option; Nexus client ALPN tested against OpenSSL server")
    h.skip("boringssl-dtls12-server-nexus-client", "bssl server has no DTLS mode")
    h.skip("boringssl-dtls13-server-nexus-client", "bssl server has no DTLS mode")

    # BoringSSL client, NexusForce server.
    h.external_client_case(
        "boringssl-tls13-client-nexus-server", "boringssl", "tls1.3",
        ["--alpn", "h2,http/1.1"], ["-alpn-protos", "h2"], message=CLIENT_MSG + "\n",
        expect_alpn="h2")
    h.external_client_case(
        "boringssl-tls12-client-nexus-server", "boringssl", "tls1.2", [],
        [], message=CLIENT_MSG + "\n")
    h.external_client_case(
        "boringssl-tls13-client-nexus-server-mtls", "boringssl", "tls1.3",
        ["--require-client-cert"], ["-cert", str(TMP / "client-rsa-chain.pem"),
                                    "-key", str(FIX / "client-rsa.key")],
        message=CLIENT_MSG + "\n")
    h.external_client_case(
        "boringssl-tls12-client-nexus-server-mtls", "boringssl", "tls1.2",
        ["--require-client-cert"], ["-cert", str(TMP / "client-rsa-chain.pem"),
                                    "-key", str(FIX / "client-rsa.key")],
        message=CLIENT_MSG + "\n")
    h.external_client_case(
        "boringssl-tls13-client-nexus-server-wrong-ca", "boringssl", "tls1.3", [],
        [], message=CLIENT_MSG + "\n", expected="failure", client_ca=str(TMP / "wrong-ca.crt"))
    h.external_client_case(
        "boringssl-tls13-client-nexus-server-version-mismatch", "boringssl", "tls1.2",
        [], [], message=CLIENT_MSG + "\n", expected="failure", client_version="tls1.3")
    h.external_client_case(
        "boringssl-tls13-client-nexus-server-alpn-mismatch", "boringssl", "tls1.3",
        ["--alpn", "http/1.1"], ["-alpn-protos", "h2"], message=CLIENT_MSG + "\n",
        expected="failure")
    h.resumption_client_case("boringssl-tls12-client-nexus-server-session", "boringssl", "tls1.2")
    h.resumption_client_case("boringssl-tls13-client-nexus-server-session", "boringssl", "tls1.3")
    h.skip("boringssl-dtls12-client-nexus-server", "bssl client has no DTLS mode")
    h.skip("boringssl-dtls13-client-nexus-server", "bssl client has no DTLS mode")

    # NexusForce self-fallback, especially DTLS1.3.
    h.self_case("nexus-self-tls12", "tcp", "tls1.2")
    h.self_case("nexus-self-tls13", "tcp", "tls1.3")
    h.self_case("nexus-self-dtls12", "udp", "dtls1.2")
    h.self_case("nexus-self-dtls13", "udp", "dtls1.3")
    h.self_case("nexus-self-tls12-session", "tcp", "tls1.2", session=True)
    h.self_case("nexus-self-tls13-session", "tcp", "tls1.3", session=True)
    h.self_case("nexus-self-tls13-session-server-flag", "tcp", "tls1.3", session=True,
                check_server_reused=True)
    h.skip("openssl-dtls13-external-peer", "OpenSSL 3.5.5 has no DTLS1.3; Nexus self DTLS1.3 runs above")
    h.skip("boringssl-dtls13-external-peer", "BoringSSL bssl tool has no DTLS; Nexus self DTLS1.3 runs above")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--probe", default=None, help="interop_probe executable")
    parser.add_argument("--openssl", default=None)
    parser.add_argument("--bssl", default=None)
    parser.add_argument("--timeout", type=float, default=18.0)
    parser.add_argument("--verbose", action="store_true")
    parser.add_argument("--filter", default=None, help="only run cases containing this text")
    parser.add_argument("--fail-on-defect", action="store_true",
                        help="return nonzero when known interop defects are reproduced")
    parser.add_argument("--require-boringssl", action="store_true",
                        help="return nonzero when the BoringSSL bssl tool is unavailable")
    args = parser.parse_args()

    probe = Path(args.probe) if args.probe else DEFAULT_PROBE
    if not probe.is_file():
        print(f"error: probe not found: {probe}", file=sys.stderr)
        print("build it with: python tests/integration/ssl/build_probe.py", file=sys.stderr)
        return 2
    peers = discover_peers(args.openssl, args.bssl)
    if not peers["openssl"]:
        print("error: OpenSSL executable not found (use --openssl)", file=sys.stderr)
        return 2
    if args.require_boringssl and not peers["boringssl"]:
        print("error: BoringSSL bssl tool not found (use --bssl)", file=sys.stderr)
        return 2
    for peer_name, info in peers.items():
        if info:
            print(f"PEER {peer_name} {json.dumps(info, sort_keys=True)}", flush=True)
        else:
            print(f"PEER {peer_name} unavailable", flush=True)
    prepare(peers["openssl"]["path"])
    env = probe_env(probe)
    harness = Harness(probe, peers, args.timeout, args.verbose, env, args.filter)
    build_cases(harness)
    passed = sum(1 for _, status, _ in harness.results if status == "PASS")
    failed = sum(1 for _, status, _ in harness.results if status == "FAIL")
    skipped = sum(1 for _, status, _ in harness.results if status == "SKIP")
    defects = sum(1 for _, status, _ in harness.results if status == "DEFECT")
    print(f"SUMMARY pass={passed} fail={failed} skip={skipped} defect={defects} total={len(harness.results)}")
    if harness.defects:
        print("KNOWN INTEROP DEFECTS:")
        for name, detail in harness.defects:
            print(f"  - {name}: {detail}")
    if failed:
        return 1
    if args.fail_on_defect and defects:
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
