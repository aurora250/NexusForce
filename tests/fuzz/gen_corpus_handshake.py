#!/usr/bin/env python3
"""Generate deterministic seed inputs for the TLS/DTLS handshake and X.509 store fuzzers."""

from pathlib import Path
import argparse
import struct
import sys

ROOT = Path(__file__).resolve().parents[2]
CORPUS = Path(__file__).resolve().parent / "corpus"
RESOURCE = ROOT / "tests" / "resource"

X25519_PUBLIC = bytes.fromhex("8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a")
HELLO_RETRY_RANDOM = bytes.fromhex("cf21ad74e59a6111be1d8c021e65b891c2a211167abb8c5e079e09e2c8a8339c")


def be16(value: int) -> bytes:
    return struct.pack(">H", value)


def be24(value: int) -> bytes:
    return value.to_bytes(3, "big")


def extension(extension_type: int, value: bytes) -> bytes:
    return struct.pack(">HH", extension_type, len(value)) + value


def sni_extension() -> bytes:
    name = b"localhost"
    entry = b"\x00" + be16(len(name)) + name
    return extension(0x0000, be16(len(entry)) + entry)


def alpn_extension(protocols: tuple[bytes, ...] = (b"h2", b"http/1.1")) -> bytes:
    items = b"".join(bytes([len(protocol)]) + protocol for protocol in protocols)
    return extension(0x0010, be16(len(items)) + items)


def groups_extension(group: int = 0x001D) -> bytes:
    return extension(0x000A, be16(2) + be16(group))


def signature_algorithms_extension() -> bytes:
    algorithms = (0x0403, 0x0804, 0x0805, 0x0806)
    return extension(0x000D, be16(len(algorithms) * 2) + b"".join(be16(item) for item in algorithms))


def key_share_extension(public_key: bytes = X25519_PUBLIC) -> bytes:
    share = be16(0x001D) + be16(len(public_key)) + public_key
    return extension(0x0033, be16(len(share)) + share)


def tls13_extensions() -> bytes:
    supported_versions = extension(0x002B, bytes([2]) + be16(0x0304))
    psk_modes = extension(0x002D, bytes([1, 1]))
    return b"".join([
        sni_extension(),
        alpn_extension(),
        groups_extension(),
        signature_algorithms_extension(),
        key_share_extension(),
        supported_versions,
        psk_modes,
    ])


def dtls13_extensions() -> bytes:
    supported_versions = extension(0x002B, bytes([2]) + be16(0xFEFC))
    psk_modes = extension(0x002D, bytes([1, 1]))
    return b"".join([
        sni_extension(),
        alpn_extension(),
        groups_extension(),
        signature_algorithms_extension(),
        key_share_extension(),
        supported_versions,
        psk_modes,
    ])


def tls12_extensions() -> bytes:
    point_formats = extension(0x000B, bytes([1, 0]))
    ems = extension(0x0017, b"")
    return b"".join([
        sni_extension(),
        groups_extension(),
        point_formats,
        signature_algorithms_extension(),
        ems,
    ])


def tls_client_hello(version: int, extensions: bytes, suites: tuple[int, ...]) -> bytes:
    body = be16(version)
    body += bytes([0x42]) * 32
    body += b"\x00"
    body += be16(len(suites) * 2) + b"".join(be16(suite) for suite in suites)
    body += b"\x01\x00"
    body += be16(len(extensions)) + extensions
    return bytes([1]) + be24(len(body)) + body


def tls_server_hello(version: int, extensions: bytes, cipher: int, random: bytes,
                     session_id: bytes = b"") -> bytes:
    body = be16(version) + random + bytes([len(session_id)]) + session_id
    body += be16(cipher) + b"\x00"
    body += be16(len(extensions)) + extensions
    return bytes([2]) + be24(len(body)) + body


def tls_certificate_message(certificate_der: bytes) -> bytes:
    listed = be24(len(certificate_der)) + certificate_der
    body = be24(len(listed)) + listed
    return bytes([11]) + be24(len(body)) + body


def tls_record(content_type: int, version: int, payload: bytes) -> bytes:
    return struct.pack(">BHH", content_type, version, len(payload)) + payload


def dtls_handshake_fragment(message_type: int, body: bytes, sequence: int = 0, offset: int = 0) -> bytes:
    return (
        bytes([message_type])
        + be24(len(body))
        + be16(sequence)
        + be24(offset)
        + be24(len(body))
        + body
    )


def dtls_record(content_type: int, version: int, epoch: int, sequence: int, payload: bytes) -> bytes:
    return (
        struct.pack(">BHH", content_type, version, epoch)
        + sequence.to_bytes(6, "big")
        + be16(len(payload))
        + payload
    )


def dtls_client_hello(version: int, extensions: bytes, suites: tuple[int, ...]) -> bytes:
    body = be16(version)
    body += bytes([0x42]) * 32
    body += b"\x00"
    body += b"\x00"
    body += be16(len(suites) * 2) + b"".join(be16(suite) for suite in suites)
    body += b"\x01\x00"
    body += be16(len(extensions)) + extensions
    return bytes([1]) + be24(len(body)) + body


def dtls_server_hello(version: int, extensions: bytes, cipher: int, random: bytes) -> bytes:
    body = be16(version) + random + b"\x00" + be16(cipher) + b"\x00"
    body += be16(len(extensions)) + extensions
    return bytes([2]) + be24(len(body)) + body


def tls13_server_extensions() -> bytes:
    return b"".join([
        extension(0x002B, be16(0x0304)),
        key_share_extension(),
    ])


def tls12_server_extensions() -> bytes:
    renegotiation_info = extension(0xFF01, b"\x00")
    ems = extension(0x0017, b"")
    return b"".join([renegotiation_info, ems])


def frame_datagram(datagram: bytes) -> bytes:
    return be16(len(datagram)) + datagram


def build_tls_seeds() -> dict[str, bytes]:
    leaf = (RESOURCE / "vectors" / "x509" / "certs" / "leaf_ok.der").read_bytes()
    tls12_hello = tls_record(22, 0x0301, tls_client_hello(0x0303, tls12_extensions(),
                                                          (0xC02F, 0xC030, 0xCCA8)))
    tls13_hello = tls_record(22, 0x0301, tls_client_hello(0x0303, tls13_extensions(),
                                                          (0x1301, 0x1302, 0x1303)))
    tls13_server_hello = tls_record(
        22, 0x0303, tls_server_hello(0x0303, tls13_server_extensions(), 0x1301, bytes([0x11]) * 32))
    tls13_hrr = tls_record(
        22, 0x0303,
        tls_server_hello(
            0x0303,
            b"".join([
                extension(0x002B, be16(0x0304)),
                extension(0x0033, be16(0x001D)),
                extension(0x002C, be16(2) + b"ab"),
            ]),
            0x1301,
            HELLO_RETRY_RANDOM,
        ),
    )
    tls12_server_hello = tls_record(
        22, 0x0303, tls_server_hello(0x0303, tls12_server_extensions(), 0xC02F, bytes([0x22]) * 32))
    tls12_server_hello_certificate = tls12_server_hello + tls_record(22, 0x0303, tls_certificate_message(leaf))
    return {
        "tls_handshake_server/clienthello_tls12.bin": tls12_hello,
        "tls_handshake_server/clienthello_tls13.bin": tls13_hello,
        "tls_handshake_server/clienthello_tls13_trailing_garbage.bin": tls13_hello + b"\x16\x03\x01\x00\x04\xaa\xbb\xcc\xdd",
        "tls_handshake_client/serverhello_tls12.bin": tls12_server_hello,
        "tls_handshake_client/serverhello_tls12_certificate.bin": tls12_server_hello_certificate,
        "tls_handshake_client/serverhello_tls13.bin": tls13_server_hello,
        "tls_handshake_client/helloretryrequest_tls13.bin": tls13_hrr,
    }


def build_dtls_seeds() -> dict[str, bytes]:
    dtls12_hello = dtls_record(
        22,
        0xFEFD,
        0,
        0,
        dtls_handshake_fragment(1, dtls_client_hello(0xFEFD, tls12_extensions(), (0xC02F, 0xC030, 0xCCA8))),
    )
    dtls13_hello = dtls_record(
        22,
        0xFEFD,
        0,
        0,
        dtls_handshake_fragment(
            1,
            dtls_client_hello(
                0xFEFD,
                dtls13_extensions(),
                (0x1301, 0x1302, 0x1303),
            ),
        ),
    )
    dtls12_server_hello = dtls_record(
        22,
        0xFEFD,
        0,
        0,
        dtls_handshake_fragment(2, dtls_server_hello(0xFEFD, tls12_server_extensions(), 0xC02F, bytes([0x33]) * 32)),
    )
    dtls13_server_hello = dtls_record(
        22,
        0xFEFD,
        0,
        0,
        dtls_handshake_fragment(
            2,
            dtls_server_hello(
                0xFEFD,
                b"".join([extension(0x002B, be16(0xFEFC)), key_share_extension()]),
                0x1301,
                bytes([0x44]) * 32,
            ),
        ),
    )
    seeds = {
        "dtls_handshake/dtls12_clienthello.bin": frame_datagram(dtls12_hello),
        "dtls_handshake/dtls13_clienthello.bin": frame_datagram(dtls13_hello),
        "dtls_handshake/dtls12_clienthello_duplicate.bin": frame_datagram(dtls12_hello) + frame_datagram(dtls12_hello),
        "dtls_handshake/dtls13_clienthello_duplicate.bin": frame_datagram(dtls13_hello) + frame_datagram(dtls13_hello),
        "dtls_handshake/dtls12_serverhello.bin": frame_datagram(dtls12_server_hello),
        "dtls_handshake/dtls13_serverhello.bin": frame_datagram(dtls13_server_hello),
        "dtls_handshake/dtls12_clienthello_two_records.bin": frame_datagram(
            dtls12_hello + dtls_record(22, 0xFEFD, 0, 1, dtls_handshake_fragment(1, b"\x00" * 16, 1))
        ),
    }
    source = CORPUS / "dtls_record"
    if source.is_dir():
        for path in sorted(source.iterdir()):
            if path.is_file():
                seeds[f"dtls_handshake/record_{path.name}"] = frame_datagram(path.read_bytes())
    return seeds


def build_x509_seeds() -> dict[str, bytes]:
    selected = {
        "certs": (
            "root_rsa.der",
            "root_ec.der",
            "root_ed25519.der",
            "inter_a.der",
            "inter_nc.der",
            "leaf_ok.der",
            "leaf_forged.der",
            "leaf_expired.der",
            "leaf_cn_only.der",
            "leaf_nc_ok.der",
            "leaf_nc_violation.der",
            "leaf_wildcard.der",
            "leaf_ip.der",
            "leaf_unknown_critical.der",
            "leaf_ed25519.der",
        ),
        "crl": (
            "crl_leaf_revoked.der",
            "crl_leaf_clean.der",
            "crl_bad_signature.der",
            "crl_expired.der",
            "crl_unknown_critical.der",
            "crl_delta_indicator.der",
        ),
        "ocsp": (
            "ocsp_good_sha256.der",
            "ocsp_revoked_sha256.der",
            "ocsp_unknown_sha256.der",
            "ocsp_expired.der",
            "ocsp_foreign_signer.der",
            "ocsp_delegated_key.der",
        ),
    }
    seeds = {}
    for kind, names in selected.items():
        for name in names:
            seeds[f"x509_store/{kind}_{name}"] = (RESOURCE / "vectors" / "x509" / kind / name).read_bytes()
    return seeds


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="verify generated seeds without writing")
    args = parser.parse_args()
    seeds = {}
    seeds.update(build_tls_seeds())
    seeds.update(build_dtls_seeds())
    seeds.update(build_x509_seeds())
    if args.check:
        mismatched = []
        for relative, data in seeds.items():
            target = CORPUS / relative
            if not target.is_file() or target.read_bytes() != data:
                mismatched.append(relative)
        if mismatched:
            print("corpus drift:", ", ".join(mismatched), file=sys.stderr)
            return 1
        print(f"checked {len(seeds)} seeds")
        return 0
    for relative, data in seeds.items():
        target = CORPUS / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
    print(f"wrote {len(seeds)} seeds to {CORPUS}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
