"""Regenerate the deterministic seed corpus for fuzz_dns_message and fuzz_dns_response."""

from pathlib import Path
import struct

ROOT = Path(__file__).resolve().parent.parent / "fuzz" / "corpus"
RRSIG_FIELDS = struct.pack(">HBBIIIH", 1, 8, 2, 300, 1700000000, 1690000000, 1234)


def encode_name(name: str) -> bytes:
    out = bytearray()
    for label in name.strip(".").split("."):
        if label:
            out.append(len(label))
            out.extend(label.encode("ascii"))
    out.append(0)
    return bytes(out)


def header(ident: int, flags: int, qdcount: int, ancount: int, nscount: int = 0, arcount: int = 0) -> bytes:
    return struct.pack(">HHHHHH", ident, flags, qdcount, ancount, nscount, arcount)


def question(name: str, qtype: int) -> bytes:
    return encode_name(name) + struct.pack(">HH", qtype, 1)


def record(name: str, rtype: int, rdata: bytes, ttl: int = 60) -> bytes:
    return encode_name(name) + struct.pack(">HHIH", rtype, 1, ttl, len(rdata)) + rdata


def response(ident: int, qname: str, qtype: int, answers: list, additionals: list = ()) -> bytes:
    return (
        header(ident, 0x8180, 1, len(answers), 0, len(additionals))
        + question(qname, qtype)
        + b"".join(answers)
        + b"".join(additionals)
    )


def query_with_edns() -> bytes:
    header_bytes = struct.pack(">HHHHHH", 0x1234, 0x0100, 1, 0, 0, 1)
    question_bytes = encode_name("example.com") + struct.pack(">HH", 1, 1)
    padding = struct.pack(">HH", 12, 8) + bytes(8)
    opt = b"\x00" + struct.pack(">HHIH", 41, 1232, 0, len(padding)) + padding
    return header_bytes + question_bytes + opt


def a_response() -> bytes:
    header_bytes = struct.pack(">HHHHHH", 0x1234, 0x8180, 1, 1, 0, 0)
    question_bytes = encode_name("example.com") + struct.pack(">HH", 1, 1)
    answer = b"\xc0\x0c" + struct.pack(">HHIH", 1, 1, 60, 4) + bytes([93, 184, 216, 34])
    return header_bytes + question_bytes + answer


def cname_response() -> bytes:
    header_bytes = struct.pack(">HHHHHH", 0x2222, 0x8180, 1, 2, 0, 0)
    question_bytes = encode_name("www.example.com") + struct.pack(">HH", 1, 1)
    cname = b"\xc0\x0c" + struct.pack(">HHIH", 5, 1, 60, len(encode_name("target.example.com"))) + encode_name(
        "target.example.com"
    )
    target = encode_name("target.example.com") + struct.pack(">HHIH", 1, 1, 30, 4) + bytes([192, 0, 2, 5])
    return header_bytes + question_bytes + cname + target


def caa_response() -> bytes:
    header_bytes = struct.pack(">HHHHHH", 0x3333, 0x8180, 1, 1, 0, 0)
    question_bytes = encode_name("example.com") + struct.pack(">HH", 257, 1)
    rdata = bytes([0, 5]) + b"issue;"
    answer = b"\xc0\x0c" + struct.pack(">HHIH", 257, 1, 60, len(rdata)) + rdata
    return header_bytes + question_bytes + answer


def svcb_response() -> bytes:
    rdata = struct.pack(">H", 1) + encode_name("svc.example.com") + struct.pack(">HHH", 3, 2, 443)
    return response(0x5A01, "example.com", 64, [record("example.com", 64, rdata)])


def svcb_root_response() -> bytes:
    rdata = struct.pack(">H", 1) + encode_name(".")
    return response(0x5A02, "example.com", 64, [record("example.com", 64, rdata)])


def https_response() -> bytes:
    alpn = b"\x02h2"
    rdata = struct.pack(">H", 1) + encode_name("svc.example.com") + struct.pack(">HH", 1, len(alpn)) + alpn
    return response(0x5A03, "example.com", 65, [record("example.com", 65, rdata)])


def rrsig_response() -> bytes:
    rdata = RRSIG_FIELDS + encode_name("signer.example.com") + bytes([1, 2, 3, 4])
    return response(0x5A04, "example.com", 46, [record("example.com", 46, rdata)])


def rrsig_signer_end_response() -> bytes:
    rdata = RRSIG_FIELDS + encode_name("signer.example.com")
    return response(0x5A05, "example.com", 46, [record("example.com", 46, rdata)])


def nsec_response() -> bytes:
    rdata = encode_name("next.example.com") + bytes([0x00, 0x06, 0x40])
    return response(0x5A06, "example.com", 47, [record("example.com", 47, rdata)])


def nsec3_response() -> bytes:
    salt = bytes([0xAA, 0xBB])
    next_hash = bytes([0x01, 0x02, 0x03])
    rdata = (
        struct.pack(">BBH", 1, 0, 10)
        + bytes([len(salt)])
        + salt
        + bytes([len(next_hash)])
        + next_hash
        + bytes([0x00, 0x01, 0x40])
    )
    return response(0x5A07, "hash.example.com", 50, [record("hash.example.com", 50, rdata)])


def edns_options_response() -> bytes:
    ecs_data = struct.pack(">HBB", 1, 24, 0) + bytes([192, 0, 2])
    cookie_data = bytes(range(1, 17))
    padding_data = bytes(4)
    options = (
        struct.pack(">HH", 8, len(ecs_data))
        + ecs_data
        + struct.pack(">HH", 10, len(cookie_data))
        + cookie_data
        + struct.pack(">HH", 12, len(padding_data))
        + padding_data
    )
    answer = record("example.com", 1, bytes([93, 184, 216, 34]))
    additional = b"\x00" + struct.pack(">HHIH", 41, 1232, 0x8000, len(options)) + options
    return response(0x5A08, "example.com", 1, [answer], [additional])


def malformed_svcb(with_https: bool) -> bytes:
    rtype = 65 if with_https else 64
    rdata = struct.pack(">H", 1) + bytes([0x01, ord("a")])
    wire = response(0x5B01 if with_https else 0x5B02, "example.com", rtype, [record("example.com", rtype, rdata)])
    return wire + b"\x00"


def malformed_sig(rtype: int) -> bytes:
    wire = response(
        0x5B03 if rtype == 46 else 0x5B04,
        "example.com",
        rtype,
        [record("example.com", rtype, RRSIG_FIELDS)],
    )
    return wire + b"\x00"


def main() -> None:
    response_seeds = {
        "a_response.bin": a_response(),
        "cname_response.bin": cname_response(),
        "caa_response.bin": caa_response(),
        "svcb_response.bin": svcb_response(),
        "svcb_root_response.bin": svcb_root_response(),
        "https_response.bin": https_response(),
        "rrsig_response.bin": rrsig_response(),
        "rrsig_signer_end_response.bin": rrsig_signer_end_response(),
        "nsec_response.bin": nsec_response(),
        "nsec3_response.bin": nsec3_response(),
        "edns_options_response.bin": edns_options_response(),
        "svcb_unterminated_target.bin": malformed_svcb(False),
        "https_unterminated_target.bin": malformed_svcb(True),
        "rrsig_truncated_signer.bin": malformed_sig(46),
        "sig_truncated_signer.bin": malformed_sig(24),
    }
    seeds = {"dns_message/query_edns.bin": query_with_edns()}
    for name, data in response_seeds.items():
        seeds[f"dns_message/{name}"] = data
        seeds[f"dns_response/{name}"] = data

    for relative, data in seeds.items():
        target = ROOT / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
    print(f"wrote {len(seeds)} seeds to {ROOT}")


if __name__ == "__main__":
    main()
