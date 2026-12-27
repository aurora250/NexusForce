"""Regenerate the deterministic seed corpus for fuzz_http_chunked."""

from pathlib import Path

SEEDS = {
    "basic": b"5\r\nhello\r\n0\r\n\r\n",
    "empty": b"0\r\n\r\n",
    "hex16": b"10\r\n0123456789abcdef\r\n0\r\n\r\n",
    "trailers": b"a\r\n0123456789\r\n5\r\nhello\r\n0\r\nX-Trailer: 1\r\n\r\n",
}


def main() -> None:
    corpus = Path(__file__).resolve().parent.parent / "fuzz" / "corpus" / "chunked"
    corpus.mkdir(parents=True, exist_ok=True)
    for name, data in SEEDS.items():
        (corpus / name).write_bytes(data)
    print(f"wrote {len(SEEDS)} seeds to {corpus}")


if __name__ == "__main__":
    main()
