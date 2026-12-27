"""Regenerate the deterministic seed corpus for the TLS/DTLS/X.509 fuzz targets."""

from pathlib import Path
import struct

RESOURCE = Path(__file__).resolve().parent
ROOT = RESOURCE.parent / "fuzz" / "corpus"


def extension(extension_type: int, value: bytes) -> bytes:
    return struct.pack(">HH", extension_type, len(value)) + value


def sni(host: str) -> bytes:
    name = host.encode("ascii")
    entry = bytes([0]) + struct.pack(">H", len(name)) + name
    return struct.pack(">H", len(entry)) + entry


def alpn(protocols: list[str]) -> bytes:
    items = b"".join(bytes([len(protocol)]) + protocol.encode("ascii") for protocol in protocols)
    return struct.pack(">H", len(items)) + items


def certificate_authorities(names: list[bytes]) -> bytes:
    entries = b"".join(struct.pack(">H", len(name)) + name for name in names)
    return struct.pack(">H", len(entries)) + entries


def oid_filters(rows: list[tuple[bytes, bytes]]) -> bytes:
    entries = b"".join(bytes([len(oid)]) + oid + struct.pack(">H", len(values)) + values for oid, values in rows)
    return struct.pack(">H", len(entries)) + entries


def tls_extensions_seed() -> bytes:
    groups = struct.pack(">H", 2) + struct.pack(">H", 0x001D)
    signatures = struct.pack(">H", 2) + struct.pack(">H", 0x0403)
    status_request = bytes([1]) + b"\x00\x00" + b"\x00\x00"
    key_share = struct.pack(">H", 2 + 32) + struct.pack(">H", 0x001D) + struct.pack(">H", 32) + bytes(32)
    return b"".join(
        [
            extension(0x0000, sni("localhost")),
            extension(0x0010, alpn(["h2", "http/1.1"])),
            extension(0x000A, groups),
            extension(0x000D, signatures),
            extension(0x0005, status_request),
            extension(0x002F, certificate_authorities([b"CA", b"Root CA"])),
            extension(0x0030, oid_filters([(b"\x2a", b"\x01\x02")])),
            extension(0x0033, key_share),
            extension(0x002B, bytes([2, 0x03, 0x04])),
            extension(0x002D, bytes([1, 1])),
        ]
    )


def handshake_fragment(*, body: bytes, message_type: int = 1, sequence: int = 0, offset: int = 0) -> bytes:
    return (
        bytes([message_type])
        + len(body).to_bytes(3, "big")
        + struct.pack(">H", sequence)
        + offset.to_bytes(3, "big")
        + len(body).to_bytes(3, "big")
        + body
    )


def dtls_record(record_type: int, version: int, epoch: int, sequence: int, payload: bytes) -> bytes:
    return (
        struct.pack(">BHH", record_type, version, epoch)
        + sequence.to_bytes(6, "big")
        + struct.pack(">H", len(payload))
        + payload
    )


def main() -> None:
    leaf = (RESOURCE / "vectors" / "x509" / "certs" / "leaf_cn_only.der").read_bytes()
    seeds = {
        "tls_extensions/extensions.bin": tls_extensions_seed(),
        "tls_extensions/sni_malformed.bin": extension(0x0000, b"\x00\x01\x00\x00\x01"),
        "tls_record/handshake.bin": b"\x01\x00\x00\x04\x00\x00\x00\x00",
        "tls_record/application_data.bin": b"application data",
        "dtls_record/dtls12_handshake.bin": dtls_record(22, 0xFEFD, 0, 0, handshake_fragment(body=b"\x00" * 8)),
        "dtls_record/dtls12_empty_replay.bin": dtls_record(20, 0xFEFD, 0, 0, b"\x01"),
        "dtls_record/dtls13_plaintext.bin": dtls_record(22, 0xFEFC, 1, 1, handshake_fragment(body=b"\x00" * 8)),
        "dtls_record/dtls13_ack.bin": struct.pack(">H", 16) + struct.pack(">QQ", 1, 2),
        "dtls_record/dtls13_key_update.bin": b"\x01",
        "dtls_record/handshake_fragment.bin": handshake_fragment(body=b"\x00" * 8),
        "x509_parse/leaf_cn_only.der": leaf,
        "x509_parse/test-server.pem": (RESOURCE / "test-server.crt").read_bytes(),
        "x509_parse/rsa_spki.der": (RESOURCE / "crypto" / "rsa_spki.der").read_bytes(),
        "x509_parse/rsa_private.der": (RESOURCE / "crypto" / "rsa_pkcs1_private.der").read_bytes(),
    }
    for relative, data in seeds.items():
        target = ROOT / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
    print(f"wrote {len(seeds)} seeds to {ROOT}")


if __name__ == "__main__":
    main()
