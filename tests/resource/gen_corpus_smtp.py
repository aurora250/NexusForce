"""Regenerate the deterministic seed corpus for the SMTP fuzzers."""

from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent / "fuzz" / "corpus"

MIME_SEED = """From: sender@example.com
To: receiver@example.com
Subject: =?UTF-8?B?5rWL6K+V?=
MIME-Version: 1.0
Content-Type: multipart/mixed; boundary="b"

--b
Content-Type: text/plain; charset=utf-8

hello
--b
Content-Type: application/octet-stream
Content-Disposition: attachment; filename="a.bin"
Content-Transfer-Encoding: base64

AQIDBA==
--b--
"""

POLICY_SEED = """version: STSv1
mode: enforce
mx: *.example.com
max_age: 86400
"""

SECURITY_SEED = "v=spf1 ip4:192.0.2.1 include:_spf.example.com -all\n"


def main() -> None:
    seeds = {
        "smtp_mime/seed.eml": MIME_SEED,
        "smtp_policy/seed.txt": POLICY_SEED,
        "smtp_security/seed.txt": SECURITY_SEED,
    }
    for relative, content in seeds.items():
        target = ROOT / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(content, encoding="utf-8", newline="\n")
    print(f"wrote {len(seeds)} seeds to {ROOT}")


if __name__ == "__main__":
    main()
