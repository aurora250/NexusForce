"""Regenerate the deterministic seed corpus for fuzz_dns_message and fuzz_dns_response."""

from pathlib import Path
import struct

ROOT = Path(__file__).resolve().parent.parent / "fuzz" / "corpus"


def encode_name(name: str) -> bytes:
    out = bytearray()
    for label in name.strip(".").split("."):
        if label:
            out.append(len(label))
            out.extend(label.encode("ascii"))
    out.append(0)
    return bytes(out)


def query_with_edns() -> bytes:
    header = struct.pack(">HHHHHH", 0x1234, 0x0100, 1, 0, 0, 1)
    question = encode_name("example.com") + struct.pack(">HH", 1, 1)
    padding = struct.pack(">HH", 12, 8) + bytes(8)
    opt = b"\x00" + struct.pack(">HHIH", 41, 1232, 0, len(padding)) + padding
    return header + question + opt


def a_response() -> bytes:
    header = struct.pack(">HHHHHH", 0x1234, 0x8180, 1, 1, 0, 0)
    question = encode_name("example.com") + struct.pack(">HH", 1, 1)
    answer = b"\xc0\x0c" + struct.pack(">HHIH", 1, 1, 60, 4) + bytes([93, 184, 216, 34])
    return header + question + answer


def cname_response() -> bytes:
    header = struct.pack(">HHHHHH", 0x2222, 0x8180, 1, 2, 0, 0)
    question = encode_name("www.example.com") + struct.pack(">HH", 1, 1)
    cname = b"\xc0\x0c" + struct.pack(">HHIH", 5, 1, 60, len(encode_name("target.example.com"))) + encode_name(
        "target.example.com"
    )
    target = encode_name("target.example.com") + struct.pack(">HHIH", 1, 1, 30, 4) + bytes([192, 0, 2, 5])
    return header + question + cname + target


def caa_response() -> bytes:
    header = struct.pack(">HHHHHH", 0x3333, 0x8180, 1, 1, 0, 0)
    question = encode_name("example.com") + struct.pack(">HH", 257, 1)
    rdata = bytes([0, 5]) + b"issue;"
    answer = b"\xc0\x0c" + struct.pack(">HHIH", 257, 1, 60, len(rdata)) + rdata
    return header + question + answer


def main() -> None:
    seeds = {
        "dns_message/query_edns.bin": query_with_edns(),
        "dns_message/a_response.bin": a_response(),
        "dns_message/cname_response.bin": cname_response(),
        "dns_message/caa_response.bin": caa_response(),
        "dns_response/a_response.bin": a_response(),
        "dns_response/cname_response.bin": cname_response(),
        "dns_response/caa_response.bin": caa_response(),
    }
    for relative, data in seeds.items():
        target = ROOT / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
    print(f"wrote {len(seeds)} seeds to {ROOT}")


if __name__ == "__main__":
    main()
