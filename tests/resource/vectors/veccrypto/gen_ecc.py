#!/usr/bin/env python3
"""Generate ECC differential vectors using independent Python curve arithmetic."""

import hashlib
import random
from pathlib import Path

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import ec

import ecmath
from ecmath import CURVES, P256, P384, P521, decode_point, encode_point, public_from_private
from ecmath import point_add, point_mul, rfc6979_nonce, sec1_private, sign
from vecder import integer, octet_string, sequence, context, oid, bit_string, sequence as seq

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / 'ecc'
OUT.mkdir(parents=True, exist_ok=True)
random.seed(424242)


def cryptography_curve(curve):
    return {'secp256r1': ec.SECP256R1(), 'secp384r1': ec.SECP384R1(),
            'secp521r1': ec.SECP521R1()}[curve.name]


def exports(curve, scalar: int, include_public: bool = True):
    private = ec.derive_private_key(scalar, cryptography_curve(curve))
    sec1 = private.private_bytes(serialization.Encoding.DER,
                                 serialization.PrivateFormat.TraditionalOpenSSL,
                                 serialization.NoEncryption())
    pkcs8 = private.private_bytes(serialization.Encoding.DER,
                                  serialization.PrivateFormat.PKCS8,
                                  serialization.NoEncryption())
    spki = private.public_key().public_bytes(serialization.Encoding.DER,
                                             serialization.PublicFormat.SubjectPublicKeyInfo)
    uncompressed = private.public_key().public_bytes(serialization.Encoding.X962,
                                                     serialization.PublicFormat.UncompressedPoint)
    compressed = private.public_key().public_bytes(serialization.Encoding.X962,
                                                   serialization.PublicFormat.CompressedPoint)
    manual = sec1_private(curve, scalar, include_public)
    no_params = sequence(integer(1), octet_string(scalar.to_bytes(curve.field_bytes, 'big')))
    return (sec1.hex(), no_params.hex(), pkcs8.hex(), spki.hex(), uncompressed.hex(),
            compressed.hex(), manual.hex())


def digest_of(hash_name: str, message: bytes) -> bytes:
    return hashlib.new(hash_name, message).digest()


def main():
    key_rows = []
    ecdsa_rows = []
    rfc6979_rows = []
    ecdh_rows = []
    point_rows = []
    keys = {}
    rfc_key = bytes.fromhex('C9AFA9D845BA75166B5C215767B1D6934E50C3DB36E89B127B8A622B120F6721')
    for curve in (P256, P384, P521):
        curve_keys = []
        for index in range(3):
            scalar = random.randrange(1, curve.n)
            curve_keys.append(scalar)
            (sec1, no_params, pkcs8, spki, uncompressed, compressed, manual) = exports(curve, scalar)
            key_rows.append('|'.join([curve.name, f'{curve.name}-{index}', manual, no_params,
                                      pkcs8, spki, uncompressed, compressed, f'{scalar:0{curve.field_bytes * 2}x}']))
        if curve is P256:
            scalar = int.from_bytes(rfc_key, 'big')
        else:
            scalar = random.randrange(1, curve.n)
        curve_keys.append(scalar)
        (sec1, no_params, pkcs8, spki, uncompressed, compressed, manual) = exports(curve, scalar)
        key_rows.append('|'.join([curve.name, f'{curve.name}-rfc6979', manual, no_params,
                                  pkcs8, spki, uncompressed, compressed, f'{scalar:0{curve.field_bytes * 2}x}']))
        keys[curve.name] = curve_keys
        # RFC 6979 exact r/s vectors through the library's deterministic signer.
        for size in [0, 1, 20, 28, 32, 48, 64, 66, 100, 255]:
            message = bytes((index * 131 + size) & 0xFF for index in range(size))
            digest = digest_of(curve.hash_name, message)
            r, s = sign(curve, scalar, digest, curve.hash_name)
            rfc6979_rows.append('|'.join([curve.name, manual, digest.hex(),
                                          r.to_bytes(curve.field_bytes, 'big').hex(),
                                          s.to_bytes(curve.field_bytes, 'big').hex()]))
        # Random-nonce signatures only need verification.
        for size in [0, 1, 32, 48, 64, 66, 128, 300]:
            message = bytes((index * 97 + size * 7) & 0xFF for index in range(size))
            digest = digest_of(curve.hash_name, message)
            scalar = random.choice(curve_keys)
            sec1 = sec1_private(curve, scalar)
            nonce = random.randrange(1, curve.n)
            r, s = sign(curve, scalar, digest, curve.hash_name, nonce)
            ecdsa_rows.append('|'.join([curve.name, sec1.hex(), digest.hex(),
                                        f'{r:0{curve.field_bytes * 2}x}',
                                        f'{s:0{curve.field_bytes * 2}x}', '1']))
            ecdsa_rows.append('|'.join([curve.name, sec1.hex(),
                                        digest_of(curve.hash_name, message + b'x').hex(),
                                        f'{r:0{curve.field_bytes * 2}x}',
                                        f'{s:0{curve.field_bytes * 2}x}', '0']))
        # ECDH: both directions against an independent x-coordinate computation.
        for _ in range(6):
            alice = random.choice(curve_keys)
            bob = random.choice(curve_keys)
            bob_public = public_from_private(curve, bob)
            shared = point_mul(curve, alice, bob_public)
            shared_hex = shared[0].to_bytes(curve.field_bytes, 'big').hex()
            ecdh_rows.append('|'.join([curve.name, sec1_private(curve, alice).hex(),
                                       encode_point(curve, bob_public).hex(), shared_hex]))
        # Point parsing verdicts.
        valid = public_from_private(curve, random.randrange(2, curve.n))
        valid_encoded = encode_point(curve, valid)
        compressed = encode_point(curve, valid, compressed=True)
        point_rows.append('|'.join([curve.name, valid_encoded.hex(), '1', valid_encoded.hex()]))
        point_rows.append('|'.join([curve.name, compressed.hex(), '1', valid_encoded.hex()]))
        point_rows.append('|'.join([curve.name, '', '0', '']))
        point_rows.append('|'.join([curve.name, '00', '0', '']))
        point_rows.append('|'.join([curve.name, '04', '0', '']))
        point_rows.append('|'.join([curve.name, valid_encoded[:-1].hex(), '0', '']))
        off_curve = (valid[0], (valid[1] + 1) % curve.p)
        point_rows.append('|'.join([curve.name, encode_point(curve, off_curve).hex(), '0', '']))
        out_of_range_x = curve.p.to_bytes(curve.field_bytes, 'big')
        point_rows.append('|'.join([curve.name, (b'\x04' + out_of_range_x + out_of_range_x).hex(),
                                    '0', '']))
        point_rows.append('|'.join([curve.name,
                                    (bytes([0x02]) + out_of_range_x).hex(), '0', '']))
        point_rows.append('|'.join([curve.name, (b'\x06' + valid_encoded[1:]).hex(), '0', '']))
        point_rows.append('|'.join([curve.name, (b'\x07' + valid_encoded[1:]).hex(), '0', '']))
        # Compressed encoding with an x that is not a quadratic residue.
        x = random.randrange(0, curve.p)
        while pow((pow(x, 3, curve.p) + curve.a * x + curve.b) % curve.p,
                  (curve.p - 1) // 2, curve.p) == 1:
            x = random.randrange(0, curve.p)
        point_rows.append('|'.join([curve.name,
                                    (bytes([0x02]) + x.to_bytes(curve.field_bytes, 'big')).hex(),
                                    '0', '']))
    (OUT / 'ecc_keys.tsv').write_text(
        '# curve|name|sec1_manual|sec1_no_params|pkcs8_der|spki_der|pub_uncompressed|pub_compressed|scalar\n'
        + '\n'.join(key_rows) + '\n', encoding='ascii')
    (OUT / 'ecc_ecdsa.tsv').write_text(
        '# curve|sec1_der|digest_hex|r_hex|s_hex|expect\n' + '\n'.join(ecdsa_rows) + '\n',
        encoding='ascii')
    (OUT / 'ecc_rfc6979.tsv').write_text(
        '# curve|sec1_der|digest_hex|r_hex|s_hex\n' + '\n'.join(rfc6979_rows) + '\n',
        encoding='ascii')
    (OUT / 'ecc_ecdh.tsv').write_text(
        '# curve|alice_sec1_der|peer_point|shared_x\n' + '\n'.join(ecdh_rows) + '\n',
        encoding='ascii')
    (OUT / 'ecc_points.tsv').write_text(
        '# curve|point_hex|expect|normalized_hex\n' + '\n'.join(point_rows) + '\n',
        encoding='ascii')
    print('ecc keys:', len(key_rows), 'ecdsa:', len(ecdsa_rows), 'rfc6979:', len(rfc6979_rows),
          'ecdh:', len(ecdh_rows), 'points:', len(point_rows))


if __name__ == '__main__':
    main()