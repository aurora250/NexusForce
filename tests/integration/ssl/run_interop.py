import os
import socket
import subprocess
import sys
import time

ROOT = os.path.abspath(".")
BUILD = os.path.join(ROOT, ".tmp", "build-dtls")
PROBE = os.path.join(BUILD, "bin", "Debug", "DtlsProbe.exe")
OPENSSL = r"D:\OpenSSL\OpenSSL-Win64\bin\openssl.exe"
CERTS = os.path.join(ROOT, ".tmp", "dtls-certs")

ENV = dict(os.environ)
ENV["PATH"] = os.path.join(BUILD, "bin", "Debug") + ";" + \
    os.path.join(ROOT, "build", "vcpkg_installed", "x64-windows", "debug", "bin") + ";" + ENV.get("PATH", "")


def free_port():
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind(("127.0.0.1", 0))
    port = sock.getsockname()[1]
    sock.close()
    return port


def run(cmd, timeout, stdin_text=None):
    try:
        result = subprocess.run(cmd, input=stdin_text.encode() if stdin_text else None,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                timeout=timeout, env=ENV)
        return result.returncode, result.stdout.decode(errors="replace")
    except subprocess.TimeoutExpired as error:
        output = (error.stdout or b"").decode(errors="replace")
        return -1, output + "\n<TIMEOUT>"


def client_against_openssl(label, server_cert, server_key, extra_server, extra_client, expect_alpn):
    port = free_port()
    cmd = [OPENSSL, "s_server", "-dtls1_2", "-listen", "-accept", str(port),
           "-cert", server_cert, "-key", server_key, "-quiet", "-naccept", "1"] + extra_server
    server = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=ENV)
    server.stdin.write(b"server-hello\n")
    server.stdin.flush()
    time.sleep(0.8)
    rc, out = run([PROBE, "client", "127.0.0.1", str(port), "--sni", "localhost",
                   "--message", "hello-openssl-server"] + extra_client, 20)
    server.kill()
    server_out = server.stdout.read().decode(errors="replace")
    ok = rc == 0 and "HANDSHAKE" in out and "READ" in out
    if expect_alpn is not None:
        ok = ok and ("alpn=" + expect_alpn) in out
    print("=== CLIENT->OPENSSL", label, "OK" if ok else "FAIL")
    print(out)
    if not ok:
        print("-- openssl s_server output --")
        print(server_out[-3000:])
    return ok


def server_against_openssl(label, server_cert, server_key, extra_server, extra_client, expect_alpn):
    port = free_port()
    cmd = [PROBE, "server", str(port), "--cert", server_cert, "--key", server_key,
           "--message", "hello-from-neforce"] + extra_server
    server = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=ENV)
    time.sleep(0.5)
    cmd_client = [OPENSSL, "s_client", "-dtls1_2", "-connect", "127.0.0.1:" + str(port),
                  "-quiet", "-keylogfile", os.path.join(ROOT, ".tmp", "keylog.txt")] + extra_client
    rc, out = run(cmd_client, 12, "hello-openssl-client\n")
    try:
        server_out, _ = server.communicate(timeout=10)
    except subprocess.TimeoutExpired:
        server.kill()
        server_out, _ = server.communicate()
    server_text = server_out.decode(errors="replace")
    ok = "HANDSHAKE" in server_text and "ACCEPT_FAIL" not in server_text
    if expect_alpn is not None:
        ok = ok and ("alpn=" + expect_alpn) in server_text
    print("=== OPENSSL->SERVER", label, "OK" if ok else "FAIL")
    print("-- our server --")
    print(server_text)
    print("-- openssl s_client --")
    print(out[-3000:])
    return ok


def main():
    results = []
    rsa_cert = os.path.join(CERTS, "server-rsa.crt")
    rsa_key = os.path.join(CERTS, "server-rsa.key")
    ec_cert = os.path.join(CERTS, "server-ec.crt")
    ec_key = os.path.join(CERTS, "server-ec.key")
    ca = os.path.join(CERTS, "ca.crt")
    client_cert = os.path.join(CERTS, "client-rsa.crt")
    client_key = os.path.join(CERTS, "client-rsa.key")
    if not os.path.exists(OPENSSL):
        print("SKIP: openssl not found")
        return 0
    results.append(client_against_openssl("rsa", rsa_cert, rsa_key, [], [], None))
    results.append(client_against_openssl("ecdsa", ec_cert, ec_key, [], [], None))
    results.append(client_against_openssl(
        "rsa-alpn", rsa_cert, rsa_key, ["-alpn", "h2,http/1.1"], ["--alpn", "h2,http/1.1"], "h2"))
    results.append(client_against_openssl(
        "eca-client-cert", ec_cert, ec_key, ["-Verify", "1", "-CAfile", ca],
        ["--cert", client_cert, "--key", client_key, "--ca", ca], None))
    results.append(server_against_openssl("rsa", rsa_cert, rsa_key, [], [], None))
    results.append(server_against_openssl("ecdsa", ec_cert, ec_key, [], [], None))
    results.append(server_against_openssl(
        "alpn", rsa_cert, rsa_key, ["--alpn", "h2,http/1.1"], ["-alpn", "h2,http/1.1"], "h2"))
    results.append(server_against_openssl(
        "client-cert", ec_cert, ec_key, ["--require-client-cert", "--ca", ca],
        ["-cert", client_cert, "-key", client_key, "-CAfile", ca], None))
    print("SUMMARY", sum(1 for r in results if r), "/", len(results), "passed")
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
