#!/usr/bin/env python3
"""Generate RSA interop vectors: keys, PKCS#1/PSS signatures, parser cases."""

import hashlib
from pathlib import Path

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import padding, rsa

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / 'rsa'
KEYS = OUT / 'keys'

MESSAGES = [b'', b'A', bytes(range(55)), bytes(range(56)), bytes(range(63)),
            bytes(range(64)), bytes(range(65)), bytes(range(127)), bytes(range(128)),
            bytes(range(129)), bytes(range(135)), bytes(range(136)), bytes(range(137)),
            bytes(range(256)) * 4, bytes(range(256)) * 4 + b'x',
            bytes(range(256)) * 256, bytes(range(256)) * 4096]

HASHES = {'sha1': hashes.SHA1(), 'sha256': hashes.SHA256(),
          'sha384': hashes.SHA384(), 'sha512': hashes.SHA512()}
HASHLIB = {'sha1': hashlib.sha1, 'sha256': hashlib.sha256,
           'sha384': hashlib.sha384, 'sha512': hashlib.sha512}


def der_length(length: int) -> bytes:
    if length < 0x80:
        return bytes([length])
    encoded = length.to_bytes((length.bit_length() + 7) // 8, 'big')
    return bytes([0x80 | len(encoded)]) + encoded


def tlv(tag: int, content: bytes) -> bytes:
    return bytes([tag]) + der_length(len(content)) + content


def integer_content(value: int, non_minimal: bool = False, negative: bool = False) -> bytes:
    if negative:
        raw = value.to_bytes((value.bit_length() + 8) // 8 or 1, 'big')
        raw = bytes([raw[0] | 0x80]) + raw[1:]
        return raw
    raw = value.to_bytes(max(1, (value.bit_length() + 7) // 8), 'big')
    if raw[0] & 0x80:
        raw = b'\x00' + raw
    if non_minimal:
        raw = b'\x00' + raw
    return raw


def der_integer(value: int, **kwargs) -> bytes:
    return tlv(0x02, integer_content(value, **kwargs))


def der_sequence(*items: bytes) -> bytes:
    return tlv(0x30, b''.join(items))


def der_algorithm_identifier(oid: bytes, params: bytes = b'') -> bytes:
    return der_sequence(tlv(0x06, oid), params) if params else der_sequence(tlv(0x06, oid))


RSA_OID = bytes([0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x01])
EC_OID = bytes([0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x02, 0x01])
NULL_DER = tlv(0x05, b'')


def pkcs1_public(n: int, e: int) -> bytes:
    return der_sequence(der_integer(n), der_integer(e))


def spki(n: int, e: int, oid: bytes = RSA_OID, params: bytes = NULL_DER) -> bytes:
    body = der_sequence(der_integer(n), der_integer(e))
    return der_sequence(der_algorithm_identifier(oid, params), tlv(0x03, b'\x00' + body))


def pkcs1_private(n, e, d, p, q, dp, dq, qinv, version: int = 0) -> bytes:
    return der_sequence(der_integer(version), der_integer(n), der_integer(e), der_integer(d),
                        der_integer(p), der_integer(q), der_integer(dp), der_integer(dq),
                        der_integer(qinv))


def pkcs8_private(n, e, d, p, q, dp, dq, qinv, version: int = 0, params: bytes = NULL_DER,
                 oid: bytes = RSA_OID) -> bytes:
    inner = pkcs1_private(n, e, d, p, q, dp, dq, qinv)
    return der_sequence(der_integer(version), der_algorithm_identifier(oid, params),
                        tlv(0x04, inner))


def key_numbers(key: rsa.RSAPrivateKey):
    numbers = key.private_numbers()
    public = numbers.public_numbers
    return (public.n, public.e, numbers.d, numbers.p, numbers.q,
            numbers.dmp1, numbers.dmq1, numbers.iqmp)


def write_bytes(path: Path, data: bytes):
    path.write_bytes(data)


def export_keys():
    KEYS.mkdir(parents=True, exist_ok=True)
    keys = {}
    for name, bits in [('rsa2048a', 2048), ('rsa2048b', 2048), ('rsa3072', 3072),
                       ('rsa4096', 4096), ('rsa1024', 1024)]:
        key = rsa.generate_private_key(public_exponent=65537, key_size=bits)
        keys[name] = key
        write_bytes(KEYS / f'{name}_pkcs8.der', key.private_bytes(
            serialization.Encoding.DER, serialization.PrivateFormat.PKCS8,
            serialization.NoEncryption()))
        write_bytes(KEYS / f'{name}_pkcs1priv.der', key.private_bytes(
            serialization.Encoding.DER, serialization.PrivateFormat.TraditionalOpenSSL,
            serialization.NoEncryption()))
        write_bytes(KEYS / f'{name}_pkcs8.pem', key.private_bytes(
            serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
            serialization.NoEncryption()))
        public = key.public_key()
        write_bytes(KEYS / f'{name}_spki.der', public.public_bytes(
            serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo))
        write_bytes(KEYS / f'{name}_spki.pem', public.public_bytes(
            serialization.Encoding.PEM, serialization.PublicFormat.SubjectPublicKeyInfo))
        write_bytes(KEYS / f'{name}_pkcs1pub.der', public.public_bytes(
            serialization.Encoding.DER, serialization.PublicFormat.PKCS1))
    return keys


def signature_rows(keys):
    rows = []
    for name, key in keys.items():
        if name == 'rsa1024':
            continue
        sizes = [0, 1, 55, 63, 64, 65, 127, 128, 129, 135, 136, 137, 1024, 1025, 65536]
        if name == 'rsa2048a':
            sizes += [1048576]
        for size in sizes:
            message = bytes(((index * 37 + size) & 0xFF) for index in range(size))
            for digest_name, digest in HASHLIB.items():
                digest_bytes = digest(message).digest()
                signature = key.sign(message, padding.PKCS1v15(), HASHES[digest_name])
                sign_here = name == 'rsa2048a' or size == 0
                check = 'sign_eq' if sign_here else 'verify'
                rows.append('|'.join(['pkcs1', name, digest_name, digest_name, '0',
                                      digest_bytes.hex(), signature.hex(), '1', check]))
            for digest_name, salt in [('sha1', 0), ('sha1', 20), ('sha256', 0),
                                      ('sha256', 20), ('sha256', 32), ('sha256', 48),
                                      ('sha256', 64), ('sha384', 48), ('sha512', 64)]:
                if digest_name not in HASHLIB:
                    continue
                digest_bytes = HASHLIB[digest_name](message).digest()
                pss = padding.PSS(mgf=padding.MGF1(HASHES[digest_name]), salt_length=salt)
                signature = key.sign(message, pss, HASHES[digest_name])
                rows.append('|'.join(['pss', name, digest_name, digest_name, str(salt),
                                      digest_bytes.hex(), signature.hex(), '1', 'verify']))
        # Largest legal PSS salt length for the key with SHA-256.
        modulus_bytes = (key.key_size + 7) // 8
        max_salt = modulus_bytes - 32 - 2
        message = b'max salt'
        digest_bytes = hashlib.sha256(message).digest()
        pss = padding.PSS(mgf=padding.MGF1(hashes.SHA256()), salt_length=max_salt)
        signature = key.sign(message, pss, hashes.SHA256())
        rows.append('|'.join(['pss', name, 'sha256', 'sha256', str(max_salt),
                              digest_bytes.hex(), signature.hex(), '1', 'verify']))
    # MGF digest differing from the message digest.
    key = keys['rsa2048a']
    message = b'mgf mismatch interop'
    for digest_name, mgf_name in [('sha256', 'sha1'), ('sha256', 'sha384'), ('sha384', 'sha256'),
                                  ('sha512', 'sha256'), ('sha1', 'sha256')]:
        digest_bytes = HASHLIB[digest_name](message).digest()
        pss = padding.PSS(mgf=padding.MGF1(HASHES[mgf_name]), salt_length=32)
        signature = key.sign(message, pss, HASHES[digest_name])
        rows.append('|'.join(['pss', 'rsa2048a', digest_name, mgf_name, '32',
                              digest_bytes.hex(), signature.hex(), '1', 'verify']))
    # Negative cross checks: flipped signature byte, wrong salt length, wrong mgf, wrong digest.
    message = b'negative interop'
    digest_bytes = hashlib.sha256(message).digest()
    for digest_name in ('sha256', 'sha384', 'sha512'):
        message = b'negative interop ' + digest_name.encode()
        digest_bytes = HASHLIB[digest_name](message).digest()
        signature = key.sign(message, padding.PKCS1v15(), HASHES[digest_name])
        tampered = bytearray(signature)
        tampered[len(tampered) // 2] ^= 0x01
        rows.append('|'.join(['pkcs1', 'rsa2048a', digest_name, digest_name, '0',
                              digest_bytes.hex(), bytes(tampered).hex(), '0', 'verify']))
        other_digest = HASHLIB[digest_name](message + b'other').digest()
        rows.append('|'.join(['pkcs1', 'rsa2048a', digest_name, digest_name, '0',
                              other_digest.hex(), signature.hex(), '0', 'verify']))
        rows.append('|'.join(['pkcs1', 'rsa2048a', digest_name, digest_name, '0',
                              digest_bytes.hex()[:-2], signature.hex(), '0', 'verify']))
        signature = key.sign(message, padding.PSS(mgf=padding.MGF1(HASHES[digest_name]),
                                                  salt_length=32), HASHES[digest_name])
        rows.append('|'.join(['pss', 'rsa2048a', digest_name, digest_name, '31',
                              digest_bytes.hex(), signature.hex(), '0', 'verify']))
        rows.append('|'.join(['pss', 'rsa2048a', digest_name, digest_name, '32',
                              digest_bytes.hex(), signature.hex(), '1', 'verify']))
    return rows


def parse_rows(keys):
    rows = []
    for name, key in keys.items():
        n, e, d, p, q, dp, dq, qinv = key_numbers(key)
        bits = (key.key_size + 7) // 8 * 8 - (8 - key.key_size % 8) % 8
        bits = key.key_size
        rows.append(f'pub|ok|{bits}|{pkcs1_public(n, e).hex()}')
        rows.append(f'pub|ok|{bits}|{spki(n, e).hex()}')
        rows.append(f'priv|ok|{bits}|{pkcs1_private(n, e, d, p, q, dp, dq, qinv).hex()}')
        rows.append(f'priv|ok|{bits}|{pkcs8_private(n, e, d, p, q, dp, dq, qinv).hex()}')
    numbers = key_numbers(keys['rsa2048a'])
    n, e, d, p, q, dp, dq, qinv = numbers
    # Structural rejections.
    trailing_public = pkcs1_public(n, e) + bytes([0x00])
    rows.append('pub|none|0|' + trailing_public.hex())
    rows.append(f'pub|none|0|{pkcs1_public(n, e)[:-1].hex()}')
    rows.append(f'pub|none|0|{der_sequence(der_integer(n)).hex()}')
    rows.append(f'pub|none|0|{der_sequence(der_integer(n), der_integer(e), der_integer(e)).hex()}')
    rows.append(f'pub|none|0|{der_sequence(der_integer(n, negative=True), der_integer(e)).hex()}')
    rows.append(f'pub|none|0|{der_sequence(der_integer(n, non_minimal=True), der_integer(e)).hex()}')
    rows.append(f'pub|none|0|{(der_sequence(der_integer(n), tlv(0x02, b""), der_integer(e))).hex()}')
    rows.append(f'pub|none|0|{spki(n, e, oid=EC_OID, params=NULL_DER).hex()}')
    rows.append(f'pub|none|0|{spki(n, e, params=der_sequence()).hex()}')
    body = der_sequence(der_integer(n), der_integer(e))
    bad_unused = der_sequence(der_algorithm_identifier(RSA_OID, NULL_DER), tlv(0x03, bytes([0x01]) + body))
    rows.append('pub|none|0|' + bad_unused.hex())
    rows.append(f'pub|none|0|{der_sequence(der_algorithm_identifier(RSA_OID, NULL_DER), tlv(0x03, b"")).hex()}')
    # Semantic rejections on the public key.
    rows.append(f'pub|none|0|{pkcs1_public(n - 1, e).hex()}')
    rows.append(f'pub|none|0|{pkcs1_public(n, 1).hex()}')
    rows.append(f'pub|none|0|{pkcs1_public(n, 2).hex()}')
    rows.append(f'pub|none|0|{pkcs1_public(n, 4).hex()}')
    rows.append(f'pub|none|0|{pkcs1_public(n, (1 << 33) + 1).hex()}')
    rows.append(f'pub|none|0|{pkcs1_public(n, 0).hex()}')
    small = (1 << 1023) - 1
    rows.append(f'pub|none|0|{pkcs1_public(small, 65537).hex()}')
    exactly = (1 << 1023) | (1 << 1022) | 1
    rows.append(f'pub|ok|1024|{pkcs1_public(exactly, 65537).hex()}')
    rows.append(f'pub|ok|8192|{pkcs1_public((1 << 8192) - 1, 65537).hex()}')
    rows.append(f'pub|none|0|{pkcs1_public((1 << 8193) - 1, 65537).hex()}')
    rows.append(f'pub|ok|2048|{pkcs1_public((1 << 2047) | 1, (1 << 32) + 1).hex()}')
    # Private key structural rejections.
    rows.append(f'priv|none|0|{pkcs1_private(n, e, d, p, q, dp, dq, qinv, version=1).hex()}')
    rows.append(f'priv|none|0|{pkcs1_private(n, e, 0, p, q, dp, dq, qinv).hex()}')
    rows.append(f'priv|none|0|{pkcs1_private(n, e, d, p, q + 2, dp, dq, qinv).hex()}')
    rows.append(f'priv|none|0|{pkcs8_private(n, e, d, p, q, dp, dq, qinv, version=1).hex()}')
    rows.append(f'priv|none|0|{pkcs8_private(n, e, d, p, q, dp, dq, qinv, oid=EC_OID).hex()}')
    rows.append(f'priv|none|0|{pkcs8_private(n, e, d, p, q, dp, dq, qinv, params=der_sequence()).hex()}')
    inner = pkcs1_private(n, e, d, p, q, dp, dq, qinv)
    trailing_inner = der_sequence(der_integer(0), der_algorithm_identifier(RSA_OID, NULL_DER), tlv(0x04, inner + bytes([0x00])))
    rows.append('priv|none|0|' + trailing_inner.hex())
    rows.append(f'priv|none|0|{pkcs1_private(n, e, d, p, q, dp, dq, qinv)[:-1].hex()}')
    # CRT fields may be absent (all zero) and the key still signs through d.
    rows.append(f'priv|ok|2048|{pkcs1_private(n, e, d, 0, 0, 0, 0, 0).hex()}')
    # Inconsistent CRT values parse but must not produce a verifiable signature.
    rows.append(f'priv|ok|2048|{pkcs1_private(n, e, d, p, q, dp + 2, dq, qinv).hex()}')
    rows.append(f'priv|ok|2048|{pkcs1_private(n, e, d, p, q, dp, dq, qinv + 2).hex()}')
    rows.append(f'priv|ok|2048|{pkcs1_private(n, e, d + 2, p, q, dp, dq, qinv).hex()}')
    # Encrypted PKCS#8 container is not supported and must be rejected.
    encrypted = keys['rsa2048a'].private_bytes(
        serialization.Encoding.DER, serialization.PrivateFormat.PKCS8,
        serialization.BestAvailableEncryption(b'secret'))
    rows.append(f'priv|none|0|{encrypted.hex()}')
    return rows


def crt_rows(keys):
    n, e, d, p, q, dp, dq, qinv = key_numbers(keys['rsa2048a'])
    rows = []
    # No CRT parameters: private exponentiation through d must stay correct.
    rows.append('1|' + pkcs1_private(n, e, d, 0, 0, 0, 0, 0).hex())
    # Inconsistent CRT inputs: parsing succeeds but the signature must not verify.
    rows.append('0|' + pkcs1_private(n, e, d, p, q, dp + 2, dq, qinv).hex())
    rows.append('0|' + pkcs1_private(n, e, d, p, q, dp, dq + 2, qinv).hex())
    rows.append('0|' + pkcs1_private(n, e, d, p, q, dp, dq, qinv + 2).hex())
    # d is ignored while the CRT parameters are present, so this still signs correctly.
    rows.append('1|' + pkcs1_private(n, e, d + 2, p, q, dp, dq, qinv).hex())
    return rows


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    keys = export_keys()
    signature_rows_data = signature_rows(keys)
    (OUT / 'rsa_signatures.tsv').write_text(
        '# kind|key|alg|mgf|salt|digest_hex|signature_hex|expect|check\n' +
        '\n'.join(signature_rows_data) + '\n', encoding='ascii')
    parse_rows_data = parse_rows(keys)
    crt_rows_data = crt_rows(keys)
    (OUT / 'rsa_crt.tsv').write_text(
        '# sign_ok|der_hex\n' + '\n'.join(crt_rows_data) + '\n', encoding='ascii')
    (OUT / 'rsa_parse.tsv').write_text(
        '# kind|expect|bits|der_hex\n' + '\n'.join(parse_rows_data) + '\n', encoding='ascii')
    properties = []
    for name, key in keys.items():
        properties.append(f'{name}|{key.key_size}|{(key.key_size + 7) // 8}')
    (OUT / 'rsa_keys.tsv').write_text(
        '# key|bits|modulus_size\n' + '\n'.join(properties) + '\n', encoding='ascii')
    print('rsa signatures:', len(signature_rows_data), 'parse cases:', len(parse_rows_data),
          'keys:', len(properties))


if __name__ == '__main__':
    main()