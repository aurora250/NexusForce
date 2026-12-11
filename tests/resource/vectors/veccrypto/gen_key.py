#!/usr/bin/env python3
"""Generate unified key/signature fixtures for key.hpp dispatch tests."""

import hashlib
from pathlib import Path

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec, ed25519, padding, rsa

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / 'key'
OUT.mkdir(parents=True, exist_ok=True)
RSA_KEYS = ROOT / 'rsa' / 'keys'

MESSAGES = [b'', b'key dispatch', bytes(range(55)), bytes(range(64)), bytes(range(136)),
            bytes(range(256)) * 4]


def rows():
    data = []
    rsa_private = serialization.load_der_private_key(
        (RSA_KEYS / 'rsa2048a_pkcs8.der').read_bytes(), password=None)
    for index, message in enumerate(MESSAGES):
        for hash_name, digest in [('sha256', hashes.SHA256()), ('sha384', hashes.SHA384()),
                                  ('sha512', hashes.SHA512())]:
            signature = rsa_private.sign(message, padding.PKCS1v15(), digest)
            data.append('|'.join(['rsa-pkcs1-' + hash_name + '-' + str(index), 'rsa', 'rsa2048a',
                                  'rsa_pkcs1_' + hash_name, message.hex(), signature.hex(), 'exact', '1']))
            pss = rsa_private.sign(message,
                                   padding.PSS(mgf=padding.MGF1(digest),
                                               salt_length=digest.digest_size), digest)
            data.append('|'.join(['rsa-pss-' + hash_name + '-' + str(index), 'rsa', 'rsa2048a',
                                  'rsa_pss_rsae_' + hash_name, message.hex(), pss.hex(), 'verify', '1']))
            tampered = bytearray(pss)
            tampered[-1] ^= 0x01
            data.append('|'.join(['rsa-pss-bad-' + hash_name + '-' + str(index), 'rsa', 'rsa2048a',
                                  'rsa_pss_rsae_' + hash_name, message.hex(), bytes(tampered).hex(),
                                  'verify', '0']))
    ec_keys = {}
    for line in (ROOT / 'ecc' / 'ecc_keys.tsv').read_text().splitlines():
        if not line or line.startswith('#'):
            continue
        fields = line.split('|')
        ec_keys[fields[1]] = {'curve': fields[0], 'sec1': fields[2], 'spki': fields[5]}
    curve_map = {'secp256r1': (ec.SECP256R1(), 'ecdsa_secp256r1_sha256', hashes.SHA256()),
                 'secp384r1': (ec.SECP384R1(), 'ecdsa_secp384r1_sha384', hashes.SHA384()),
                 'secp521r1': (ec.SECP521R1(), 'ecdsa_secp521r1_sha512', hashes.SHA512())}
    for key_name in ['secp256r1-0', 'secp384r1-0', 'secp521r1-0']:
        entry = ec_keys[key_name]
        curve, algorithm, digest = curve_map[entry['curve']]
        private = serialization.load_der_private_key(bytes.fromhex(entry['sec1']), password=None)
        for index, message in enumerate(MESSAGES):
            signature = private.sign(message, ec.ECDSA(digest))
            data.append('|'.join(['ec-' + key_name + '-' + str(index), 'ec', key_name, algorithm,
                                  message.hex(), signature.hex(), 'verify', '1']))
            tampered = bytearray(signature)
            tampered[-1] ^= 0x01
            data.append('|'.join(['ec-bad-' + key_name + '-' + str(index), 'ec', key_name, algorithm,
                                  message.hex(), bytes(tampered).hex(), 'verify', '0']))
    for index in range(4):
        seed = bytes((index * 37 + 11) & 0xFF for _ in range(32))
        key = ed25519.Ed25519PrivateKey.from_private_bytes(seed)
        (OUT / f'ed25519_{index}_pkcs8.der').write_bytes(key.private_bytes(
            serialization.Encoding.DER, serialization.PrivateFormat.PKCS8,
            serialization.NoEncryption()))
        (OUT / f'ed25519_{index}_pkcs8.pem').write_bytes(key.private_bytes(
            serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
            serialization.NoEncryption()))
        (OUT / f'ed25519_{index}_spki.der').write_bytes(key.public_key().public_bytes(
            serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo))
        for message_index, message in enumerate(MESSAGES):
            signature = key.sign(message)
            data.append('|'.join([f'ed25519-{index}-{message_index}', 'ed25519', f'ed25519_{index}',
                                  'ed25519', message.hex(), signature.hex(), 'exact', '1']))
    (OUT / 'key_signatures.tsv').write_text(
        '# case|family|key|algorithm|message|signature|mode|expect\n' + '\n'.join(data) + '\n',
        encoding='ascii')
    print('key signature cases:', len(data))


if __name__ == '__main__':
    main() if False else rows()