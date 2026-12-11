#!/usr/bin/env python3
"""Regenerate the offline reference fixtures for tests/unit/network/smtp/test_smtp_security.cpp.

The DKIM/SMTP security unit test must not link OpenSSL at runtime. Every key,
public-key encoding and RSA signature used by the test is produced here once with
the OpenSSL CLI and committed next to this script. The C++ test only loads these
bytes through NexusForce components (file, pem_decode, private_key::parse,
public_key::parse, base64, SHA-1/SHA-256).

OpenSSL version used to generate the committed fixtures:
    OpenSSL 3.6.0 1 Oct 2025 (Library: OpenSSL 3.6.0 1 Oct 2025)

Commands (equivalent to what this script runs):
    openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:2048 -out rsa-2048-private.pkcs8.txt
    openssl pkey -in rsa-2048-private.pkcs8.txt -pubout -outform DER -out rsa-2048-spki.der
    openssl genpkey -algorithm ED25519 -out ed25519-private.pkcs8.txt
    openssl pkey -in ed25519-private.pkcs8.txt -pubout -outform DER -out ed25519-spki.der
    openssl dgst -sha256 -sign rsa-2048-private.pkcs8.txt -out <case>.sig.bin <case>.signed.bin
    openssl dgst -sha1   -sign rsa-2048-private.pkcs8.txt -out <case>.sha1.sig.bin <case>.sha1.signed.bin

The <case>.signed.bin files hold the exact RFC 6376 header data (canonicalized
signed headers plus the DKIM-Signature header with an empty b= value) that the
C++ test reconstructs; <case>.sig.bin holds the RSA signature OpenSSL computed
over those bytes. The rsa-sha1 case additionally signs its own header data
because a= and bh= differ from the rsa-sha256 variant.

Usage: python tests/resource/crypto/smtp_dkim/generate_fixtures.py
"""

import base64
import hashlib
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))


def openssl_binary():
    candidate = r"D:/OpenSSL/OpenSSL-Win64/bin/openssl.exe"
    if os.path.isfile(candidate):
        return candidate
    found = shutil.which("openssl")
    if found:
        return found
    raise SystemExit("openssl CLI not found")


OPENSSL = openssl_binary()


def run(*args):
    subprocess.run([OPENSSL, *args], check=True, cwd=HERE)


def canon_header(raw, relaxed):
    if not relaxed:
        return raw + "\r\n"
    colon = raw.find(":")
    if colon < 0:
        name = raw.lower().strip()
        value = ""
    else:
        name = raw[:colon].lower().strip()
        value = raw[colon + 1:]
    unfolded = ""
    i = 0
    while i < len(value):
        if (
            value[i] == "\r"
            and i + 2 < len(value)
            and value[i + 1] == "\n"
            and value[i + 2] in " \t"
        ):
            i += 1
            i += 1
            unfolded += value[i]
            i += 1
            continue
        unfolded += value[i]
        i += 1
    collapsed = ""
    pending_space = False
    for chr in unfolded:
        if chr in " \t":
            pending_space = True
            continue
        if pending_space and collapsed:
            collapsed += " "
        pending_space = False
        collapsed += chr
    return name + ":" + collapsed + "\r\n"


def canon_body(body, relaxed):
    lines = []
    position = 0
    while position <= len(body):
        eol = body.find("\r\n", position)
        end = len(body) if eol < 0 else eol
        lines.append(body[position:end])
        if eol < 0:
            break
        position = eol + 2
    if relaxed:
        reduced_lines = []
        for line in lines:
            reduced = ""
            pending_space = False
            for chr in line:
                if chr in " \t":
                    pending_space = True
                    continue
                if pending_space:
                    reduced += " "
                pending_space = False
                reduced += chr
            reduced_lines.append(reduced)
        lines = reduced_lines
    while lines and lines[-1] == "":
        lines.pop()
    if not lines:
        return "" if relaxed else "\r\n"
    return "".join(line + "\r\n" for line in lines)


HEADER_LINES = [
    "From: Alice <alice@example.com>",
    "To: Bob <bob@example.com>",
    "Subject: Quarterly report",
    "Date: Tue, 01 Dec 2026 00:00:00 +0000",
    "Message-ID: <report-1@example.com>",
]

CASES = [
    ("relaxed-hello", True, False, "Hello world\r\n", False),
    ("simple-hello", False, False, "Hello world\r\n", False),
    ("relaxed-length", True, True, "Signed body\r\n", False),
    ("relaxed-hello", True, False, "Hello world\r\n", True),
]


def write(name, data):
    with open(os.path.join(HERE, name), "wb") as handle:
        handle.write(data)


def build_case(case_name, relaxed, include_length, body, use_sha1):
    canonicalization = "relaxed/relaxed" if relaxed else "simple/simple"
    digest_name = "sha1" if use_sha1 else "sha256"
    algorithm = "rsa-" + digest_name
    suffix = ".sha1" if use_sha1 else ""
    canonical_body = canon_body(body, relaxed)
    digest = hashlib.sha1(canonical_body.encode()).digest() if use_sha1 else hashlib.sha256(
        canonical_body.encode()
    ).digest()
    body_hash = base64.b64encode(digest).decode()
    signature_value = (
        "v=1; a="
        + algorithm
        + "; c="
        + canonicalization
        + "; d=example.com; s=sel; t=1700000000; h=from:to:subject:date:message-id; bh="
        + body_hash
    )
    if include_length:
        signature_value += "; l=" + str(len(canonical_body.encode()))
    signature_value += "; b="
    header_data = ""
    for line in HEADER_LINES:
        header_data += canon_header(line, relaxed)
    canonical_signature = canon_header("DKIM-Signature: " + signature_value, relaxed)
    header_data += canonical_signature[:-2]
    signed_name = case_name + suffix + ".signed.bin"
    signature_name = case_name + suffix + ".sig.bin"
    write(signed_name, header_data.encode())
    run("dgst", "-" + digest_name, "-sign", "rsa-2048-private.pkcs8.txt",
        "-out", signature_name, os.path.join(HERE, signed_name))
    with open(os.path.join(HERE, signature_name), "rb") as handle:
        return signature_name, handle.read(), header_data.encode(), use_sha1


def verify(case, signature, signed_bytes):
    from cryptography.hazmat.primitives import hashes, serialization
    from cryptography.hazmat.primitives.asymmetric import padding

    with open(os.path.join(HERE, "rsa-2048-spki.der"), "rb") as handle:
        public_key = serialization.load_der_public_key(handle.read())
    digest = hashes.SHA1() if case[4] else hashes.SHA256()
    public_key.verify(signature, signed_bytes, padding.PKCS1v15(), digest)
    print("verified", case[0], "sha1" if case[4] else "sha256", len(signature), "byte signature")


def main():
    print("using", OPENSSL)
    run("genpkey", "-algorithm", "RSA", "-pkeyopt", "rsa_keygen_bits:2048",
        "-out", "rsa-2048-private.pkcs8.txt")
    run("pkey", "-in", "rsa-2048-private.pkcs8.txt", "-pubout", "-outform", "DER",
        "-out", "rsa-2048-spki.der")
    run("genpkey", "-algorithm", "ED25519", "-out", "ed25519-private.pkcs8.txt")
    run("pkey", "-in", "ed25519-private.pkcs8.txt", "-pubout", "-outform", "DER",
        "-out", "ed25519-spki.der")

    with open(os.path.join(HERE, "ed25519-spki.der"), "rb") as handle:
        spki = handle.read()
    prefix = bytes.fromhex("302a300506032b6570032100")
    if len(spki) != 44 or not spki.startswith(prefix):
        raise SystemExit("unexpected Ed25519 SubjectPublicKeyInfo")
    write("ed25519-public-raw.bin", spki[len(prefix):])

    for case in CASES:
        signature_name, signature, signed_bytes, _ = build_case(*case)
        verify(case, signature, signed_bytes)
        print("  ", signature_name, "over", len(signed_bytes), "signed bytes")


if __name__ == "__main__":
    main()
