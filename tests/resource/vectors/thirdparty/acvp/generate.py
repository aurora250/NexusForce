#!/usr/bin/env python3
"""Normalize the selected ACVP-Server vectors into compact pipe-separated tables.

The upstream repository is pinned by ACVP_COMMIT.  Pass the root of an
ACVP-Server checkout/export as --source.  The script writes *.tsv and
MANIFEST.json next to itself.  It does not fetch or contact NIST.

Only the byte-oriented test groups implemented by NexusForce are imported.
The per-algorithm selection and the number of skipped groups are recorded in
MANIFEST.json.  The expected values are copied from the upstream
internalProjection.json files; no expected value is generated here.
"""
import argparse
import hashlib
import json
import struct
from pathlib import Path

ACVP_COMMIT = "3adf0837732eab0f801b387692b2db2166687208"
OUT = Path(__file__).resolve().parent
SUPPORTED_HASHES = ("SHA2-256", "SHA2-384", "SHA2-512")


def load(source, algorithm):
    path = source / "gen-val" / "json-files" / algorithm / "internalProjection.json"
    data = json.loads(path.read_text(encoding="utf-8"))
    digest = hashlib.sha256(path.read_bytes()).hexdigest()
    return data, digest


def write_tsv(name, header, rows):
    lines = ["# NexusForce ACVP normalized vectors", "# source: " + ACVP_COMMIT, "# " + header]
    lines.extend("|".join(str(value) for value in row) for row in rows)
    (OUT / name).write_text("\n".join(lines) + "\n", encoding="utf-8")
    return len(rows)


def flag(value):
    return "1" if str(value).lower() in ("true", "1") else "0"


def hex_party(party):
    result = party.get("partyId", "")
    result += party.get("ephemeralData", "")
    return result.lower()


def normalize_aes(source, record):
    total = {}
    # AES-128/192/256-ECB: the public API exposes AES-128 and AES-256 ECB.
    data, sha = load(source, "ACVP-AES-ECB-1.0")
    rows, skipped = [], 0
    for group in data["testGroups"]:
        if group.get("testType") != "AFT" or group.get("keyLen") not in (128, 256):
            skipped += 1
            continue
        for case in group["tests"]:
            encrypt = group["direction"] == "encrypt"
            rows.append([case["tcId"], group["keyLen"], group["direction"], case["key"],
                         case["pt"] if encrypt else case["ct"], case["ct"] if encrypt else case["pt"]])
    total["ACVP-AES-ECB-1.0"] = (write_tsv("aes_ecb.tsv", "id|key_bits|direction|key|input|output", rows), sha, skipped)

    # AES-CBC: only AES-256-CBC is exposed by the public API.
    data, sha = load(source, "ACVP-AES-CBC-1.0")
    rows, skipped = [], 0
    for group in data["testGroups"]:
        if group.get("testType") != "AFT" or group.get("keyLen") != 256:
            skipped += 1
            continue
        for case in group["tests"]:
            encrypt = group["direction"] == "encrypt"
            rows.append([case["tcId"], group["keyLen"], group["direction"], case["key"], case["iv"],
                         case["pt"] if encrypt else case["ct"], case["ct"] if encrypt else case["pt"]])
    total["ACVP-AES-CBC-1.0"] = (write_tsv("aes_cbc.tsv", "id|key_bits|direction|key|iv|input|output", rows), sha, skipped)

    data, sha = load(source, "ACVP-AES-GCM-1.0")
    rows, skipped = [], 0
    for group in data["testGroups"]:
        for case in group["tests"]:
            encrypt = group["direction"] == "encrypt"
            rows.append([case["tcId"], group["keyLen"], group["ivLen"], group["tagLen"], group["direction"],
                         case["key"], case["iv"], case["aad"],
                         case["pt"] if encrypt else case["ct"], case["ct"] if encrypt else case["pt"], case["tag"],
                         flag(case.get("testPassed", True))])
    total["ACVP-AES-GCM-1.0"] = (write_tsv(
        "aes_gcm.tsv", "id|key_bits|iv_bits|tag_bits|direction|key|iv|aad|input|output|tag|expect", rows), sha, skipped)
    return total


def normalize_sha(source, record, algorithm, output):
    data, sha = load(source, algorithm)
    rows, skipped = [], 0
    for group in data["testGroups"]:
        if group.get("testType") != "AFT":
            skipped += 1
            continue
        for case in group["tests"]:
            bits = int(case["len"])
            if bits % 8:
                skipped += 1
                continue
            rows.append([case["tcId"], bits, case["msg"], case["md"]])
    record[algorithm] = (write_tsv(output, "id|len_bits|msg|digest", rows), sha, skipped)


def normalize_shake(source, record):
    data, sha = load(source, "SHAKE-256-1.0")
    rows, skipped = [], 0
    for group in data["testGroups"]:
        if group.get("testType") not in ("AFT", "VOT"):
            skipped += 1
            continue
        for case in group["tests"]:
            in_bits = int(case["len"])
            out_bits = int(case["outLen"])
            if in_bits % 8 or out_bits % 8:
                skipped += 1
                continue
            rows.append([case["tcId"], in_bits, out_bits, case["msg"], case["md"]])
    record["SHAKE-256-1.0"] = (
        write_tsv("shake256.tsv", "id|in_bits|out_bits|msg|digest", rows), sha, skipped)


def normalize_hmac(source, record, algorithm, output):
    data, sha = load(source, algorithm)
    rows, skipped = [], 0
    for group in data["testGroups"]:
        if group.get("testType") != "AFT":
            skipped += 1
            continue
        for case in group["tests"]:
            if group["keyLen"] % 8 or group["msgLen"] % 8 or group["macLen"] % 8:
                skipped += 1
                continue
            rows.append([case["tcId"], group["keyLen"], group["msgLen"], group["macLen"],
                         case["key"], case["msg"], case["mac"]])
    record[algorithm] = (
        write_tsv(output, "id|key_bits|msg_bits|mac_bits|key|msg|mac", rows), sha, skipped)


def normalize_hkdf(source, record):
    data, sha = load(source, "KDA-HKDF-Sp800-56Cr2")
    rows, skipped = [], 0
    for group in data["testGroups"]:
        cfg = group.get("kdfConfiguration")
        if (group.get("testType") != "AFT" or cfg is None or group.get("multiExpansion") or
                cfg.get("hmacAlg") not in SUPPORTED_HASHES or
                cfg.get("fixedInfoPattern") != "uPartyInfo||vPartyInfo||l" or
                cfg.get("fixedInfoEncoding") != "concatenation"):
            skipped += 1
            continue
        for case in group["tests"]:
            parameter = case["kdfParameter"]
            ikm = parameter["z"].lower()
            if group.get("usesHybridSharedSecret") and "t" in parameter:
                ikm += parameter["t"].lower()
            info = hex_party(case["fixedInfoPartyU"]) + hex_party(case["fixedInfoPartyV"])
            info += struct.pack(">I", int(cfg["l"])).hex()
            rows.append([case["tcId"], cfg["hmacAlg"], ikm, parameter["salt"].lower(), info, case["dkm"].lower()])
    record["KDA-HKDF-Sp800-56Cr2"] = (
        write_tsv("hkdf.tsv", "id|hash|ikm|salt|info|dkm", rows), sha, skipped)


def normalize_ecdsa(source, record):
    data, sha = load(source, "ECDSA-SigVer-FIPS186-5")
    rows, skipped = [], 0
    for group in data["testGroups"]:
        if group.get("curve") not in ("P-256", "P-384", "P-521") or group.get("hashAlg") not in SUPPORTED_HASHES:
            skipped += 1
            continue
        for case in group["tests"]:
            rows.append([case["tcId"], group["curve"], group["hashAlg"], case["message"], case["qx"], case["qy"],
                         case["r"], case["s"], flag(case.get("testPassed"))])
    record["ECDSA-SigVer-FIPS186-5"] = (
        write_tsv("ecdsa_sigver.tsv", "id|curve|hash|message|qx|qy|r|s|expect", rows), sha, skipped)




def normalize_ecdsa_siggen(source, record):
    data, sha = load(source, "ECDSA-SigGen-FIPS186-5")
    rows, skipped = [], 0
    for group in data["testGroups"]:
        if (group.get("curve") not in ("P-256", "P-384", "P-521") or group.get("hashAlg") not in SUPPORTED_HASHES or
                group.get("conformance") is not None):
            skipped += 1
            continue
        for case in group["tests"]:
            rows.append([case["tcId"], group["curve"], group["hashAlg"], group["d"], group["qx"], group["qy"],
                         case["message"], case["r"], case["s"]])
    record["ECDSA-SigGen-FIPS186-5"] = (
        write_tsv("ecdsa_siggen.tsv", "id|curve|hash|d|qx|qy|message|r|s", rows), sha, skipped)


def normalize_rsa(source, record):
    data, sha = load(source, "RSA-SigVer-FIPS186-5")
    rows, skipped = [], 0
    for group in data["testGroups"]:
        if group.get("hashAlg") not in SUPPORTED_HASHES or int(group["e"], 16).bit_length() > 33:
            skipped += 1
            continue
        for case in group["tests"]:
            rows.append([case["tcId"], group["sigType"], group["hashAlg"], group["modulo"],
                         group.get("saltLen", 0), group["n"], group["e"], case["message"], case["signature"],
                         flag(case.get("testPassed"))])
    record["RSA-SigVer-FIPS186-5"] = (
        write_tsv("rsa_sigver.tsv", "id|sig_type|hash|modulo|salt_len|n|e|message|signature|expect", rows), sha, skipped)


def normalize_eddsa(source, record):
    data, sha = load(source, "EDDSA-SigVer-1.0")
    rows, skipped = [], 0
    for group in data["testGroups"]:
        if group.get("preHash"):
            skipped += 1
            continue
        for case in group["tests"]:
            if case.get("contextLength") not in (None, 0, "0"):
                skipped += 1
                continue
            rows.append([case["tcId"], group["curve"], case["q"], case["message"], case["signature"],
                         flag(case.get("testPassed"))])
    record["EDDSA-SigVer-1.0"] = (
        write_tsv("eddsa_sigver.tsv", "id|curve|q|message|signature|expect", rows), sha, skipped)

    data, sha = load(source, "EDDSA-SigGen-1.0")
    rows, skipped = [], 0
    for group in data["testGroups"]:
        if group.get("preHash"):
            skipped += 1
            continue
        for case in group["tests"]:
            if case.get("contextLength") not in (None, 0, "0"):
                skipped += 1
                continue
            rows.append([case["tcId"], group["curve"], group["d"], group["q"], case["message"], case["signature"]])
    record["EDDSA-SigGen-1.0"] = (
        write_tsv("eddsa_siggen.tsv", "id|curve|d|q|message|signature", rows), sha, skipped)


def normalize_tls12(source, record):
    data, sha = load(source, "TLS-v1.2-KDF-RFC7627")
    rows, skipped = [], 0
    for group in data["testGroups"]:
        if group.get("hashAlg") not in ("SHA2-256", "SHA2-384"):
            skipped += 1
            continue
        for case in group["tests"]:
            rows.append([case["tcId"], group["hashAlg"], group["keyBlockLength"], case["preMasterSecret"],
                         case["sessionHash"], case["clientRandom"], case["serverRandom"], case["masterSecret"],
                         case["keyBlock"]])
    record["TLS-v1.2-KDF-RFC7627"] = (
        write_tsv("tls12_kdf.tsv",
                  "id|hash|key_block_bits|pre_master|session_hash|client_random|server_random|master_secret|key_block",
                  rows), sha, skipped)


def normalize_tls13(source, record):
    data, sha = load(source, "TLS-v1.3-KDF-RFC8446")
    rows, skipped = [], 0
    expected = ("clientEarlyTrafficSecret", "earlyExporterMasterSecret", "clientHandshakeTrafficSecret",
                "serverHandshakeTrafficSecret", "clientApplicationTrafficSecret", "serverApplicationTrafficSecret",
                "exporterMasterSecret", "resumptionMasterSecret")
    for group in data["testGroups"]:
        if group.get("hmacAlg") not in ("SHA2-256", "SHA2-384"):
            skipped += 1
            continue
        for case in group["tests"]:
            rows.append([case["tcId"], group["hmacAlg"], group.get("runningMode", ""), case.get("psk", ""),
                         case.get("dhe", ""), case["helloClientRandom"], case["helloServerRandom"],
                         case["finishedClientRandom"], case["finishedServerRandom"]]
                        + [case.get(key, "") for key in expected])
    record["TLS-v1.3-KDF-RFC8446"] = (
        write_tsv("tls13_kdf.tsv",
                  "id|hash|mode|psk|dhe|hello_c|hello_s|finished_c|finished_s|"
                  "client_early|early_exporter|client_hs|server_hs|client_ap|server_ap|exporter|resumption",
                  rows), sha, skipped)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--source", required=True, type=Path)
    args = parser.parse_args()
    source = args.source
    record = {}
    record.update(normalize_aes(source, record))
    for algorithm, name in (("SHA2-256-1.0", "sha2_256.tsv"), ("SHA2-384-1.0", "sha2_384.tsv"),
                            ("SHA2-512-1.0", "sha2_512.tsv")):
        normalize_sha(source, record, algorithm, name)
    normalize_shake(source, record)
    for algorithm, name in (("HMAC-SHA-1-1.0", "hmac_sha1.tsv"), ("HMAC-SHA2-256-1.0", "hmac_sha256.tsv"),
                            ("HMAC-SHA2-384-1.0", "hmac_sha384.tsv"), ("HMAC-SHA2-512-1.0", "hmac_sha512.tsv")):
        normalize_hmac(source, record, algorithm, name)
    normalize_hkdf(source, record)
    normalize_ecdsa(source, record)
    normalize_ecdsa_siggen(source, record)
    normalize_rsa(source, record)
    normalize_eddsa(source, record)
    normalize_tls12(source, record)
    normalize_tls13(source, record)
    manifest = {
        "source_repository": "https://github.com/usnistgov/ACVP-Server",
        "source_commit": ACVP_COMMIT,
        "license": "NIST-developed software provided as a public service; see ACVP-Server README License section",
        "note": "Normalized test data, not a FIPS 140-3 or CAVP/ACVP validation claim.",
        "algorithms": {
            algo: {
                "included_tests": count,
                "skipped_groups": skipped,
                "upstream_internalProjection_sha256": sha,
            } for algo, (count, sha, skipped) in record.items()
        },
    }
    (OUT / "MANIFEST.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    print("wrote", sum(v[0] for v in record.values()), "tests in", len(record), "algorithms")
    for algo, (count, sha, skipped) in record.items():
        print(" ", algo, "tests", count, "skipped_groups", skipped)


if __name__ == "__main__":
    main()
