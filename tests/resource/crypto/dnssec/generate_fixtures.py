#!/usr/bin/env python3
# Regenerate the DNSSEC fixtures consumed by tests/unit/network/dns/test_dnssec.cpp.
#
# Every key and every signature in this directory is produced by the OpenSSL command
# line tool (reference version: OpenSSL 3.6.0, 2025-10-01); Python cryptography is used
# only to derive the DNSKEY public-key encoding and to verify each generated signature,
# plus to convert ECDSA DER signatures into the fixed-width r || s form used by DNSSEC.
# This script is a maintenance tool and is not part of the CMake build.
#
# Commands used per key (label is the fixture stem):
#   openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:2048 -outform DER -out keys/<label>.der
#   openssl genpkey -algorithm EC -pkeyopt ec_paramgen_curve:P-256 -outform DER -out keys/<label>.der
#   openssl genpkey -algorithm EC -pkeyopt ec_paramgen_curve:P-384 -outform DER -out keys/<label>.der
#   openssl genpkey -algorithm ED25519 -outform DER -out keys/<label>.der
#   openssl genpkey -algorithm ED448 -outform DER -out keys/<label>.der
#
# Signature commands:
#   RSA/ECDSA: openssl dgst -<sha1|sha256|sha384|sha512> -sign keys/<label>.der -out sig.bin data.bin
#   Ed25519/Ed448: openssl pkeyutl -sign -rawin -inkey keys/<label>.der -in data.bin -out sig.bin
#   digest fixtures: openssl dgst -<sha1|sha256|sha384> -binary (data on stdin)
#   NSEC3 iterative SHA-1 chains: one batched "openssl dgst -sha1 -binary file1 file2 ..."
#   call per iteration round (all chains advance in lockstep), so every digest is OpenSSL output
#
# Run from any directory: python generate_fixtures.py
# Existing fixtures are replaced; commit the regenerated directory.

import os
import subprocess
import tempfile

from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.asymmetric import ec, padding, rsa
from cryptography.hazmat.primitives.asymmetric.utils import decode_dss_signature, encode_dss_signature
from cryptography.hazmat.primitives.serialization import (
    Encoding,
    NoEncryption,
    PrivateFormat,
    PublicFormat,
    load_der_private_key,
)

HERE = os.path.dirname(os.path.abspath(__file__))
KEY_DIR = os.path.join(HERE, 'keys')
OPENSSL = os.environ.get('OPENSSL', 'D:/OpenSSL/OpenSSL-Win64/bin/openssl.exe')

TEST_NOW = 1700000000
FIXTURE_INCEPTION = 1600000000
FIXTURE_EXPIRATION = 4102444800
TTL = 3600
CLASS_IN = 1

TYPE_A = 1
TYPE_CNAME = 5
TYPE_DS = 43
TYPE_NSEC = 47
TYPE_DNSKEY = 48
TYPE_NSEC3 = 50

TAB = chr(9)
NL = chr(10)

KEYS = {}
REQUESTS = []
SIGNATURES = {}
NSEC3_CACHE = {}


def u16(value):
    return bytes([(value >> 8) & 0xFF, value & 0xFF])


def u32(value):
    return bytes([(value >> 24) & 0xFF, (value >> 16) & 0xFF, (value >> 8) & 0xFF, value & 0xFF])


def append_name(name):
    if name == '' or name == '.':
        return bytes([0])
    out = b''
    for label in name.split('.'):
        encoded = label.lower().encode('ascii')
        out += bytes([len(encoded)]) + encoded
    return out + bytes([0])


def name_wire(name):
    return append_name(name)


def label_count(name):
    if name == '':
        return 0
    return 1 + name.count('.')


def last_labels(name, count):
    if count == 0:
        return ''
    pos = len(name)
    remaining = count
    while remaining > 0:
        dot = name.rfind('.', 0, pos) if pos > 0 else name.rfind('.', 0, 1)
        if dot < 0:
            return name
        pos = dot
        remaining -= 1
    return name[pos + 1:]


def key_tag(rdata):
    accumulator = 0
    for index, byte in enumerate(rdata):
        accumulator += (byte << 8) if (index % 2) == 0 else byte
    accumulator += (accumulator >> 16) & 0xFFFF
    return accumulator & 0xFFFF


def make_signed_data(owner, signer, rtype, labels, keytag, algorithm, rdatas, expiration, inception):
    data = u16(rtype) + bytes([algorithm, labels]) + u32(TTL) + u32(expiration) + u32(inception)
    data += u16(keytag) + append_name(signer)
    signed_owner = owner
    if label_count(owner) > labels:
        signed_owner = '*' if labels == 0 else '*.' + last_labels(owner, labels)
    for rdata in sorted(rdatas):
        data += append_name(signed_owner) + u16(rtype) + u16(CLASS_IN) + u32(TTL) + u16(len(rdata)) + rdata
    return data


BASE32_HEX = '0123456789ABCDEFGHIJKLMNOPQRSTUV'


def base32hex(data):
    bits = ''
    for byte in data:
        bits += format(byte, '08b')
    while len(bits) % 5 != 0:
        bits += '0'
    return ''.join(BASE32_HEX[int(bits[index:index + 5], 2)] for index in range(0, len(bits), 5))


def openssl_digest(data, algorithm):
    result = subprocess.run([OPENSSL, 'dgst', '-' + algorithm, '-binary'], input=data, capture_output=True,
                            check=True)
    return result.stdout


NSEC3_TARGETS = [
    ('example.com', 0, b''),
    ('host.example.com', 0, b''),
    ('zzz.example.com', 0, b''),
    ('child.example.com', 0, b''),
    ('host.example.com', 3000, b''),
    ('zzz.example.com', 3000, b''),
    ('host.example.com', 5000, b''),
    ('zzz.example.com', 5000, b''),
]


def nsec3_hash(name, iterations, salt=b''):
    cache_key = (name, iterations, salt)
    if cache_key not in NSEC3_CACHE:
        raise RuntimeError('missing NSEC3 target ' + name + ' / ' + str(iterations))
    return NSEC3_CACHE[cache_key]


def compute_nsec3_hashes(targets):
    # Each RFC 5155 chain is H(x) = SHA1(x) and H(i) = SHA1(H(i-1) || salt), so all
    # chains can advance one round at a time. openssl accepts several input files in a
    # single call and emits their raw digests concatenated in argument order.
    states = []
    for name, iterations, salt in targets:
        states.append({
            'key': (name, iterations, salt),
            'salt': salt,
            'steps': iterations + 1,
            'payload': name_wire(name) + salt,
            'digest': None,
        })
    with tempfile.TemporaryDirectory() as directory:
        paths = [os.path.join(directory, 'preimage_' + str(index)) for index in range(len(states))]
        for path, state in zip(paths, states):
            write_bytes(path, state['payload'])
        for step in range(max(state['steps'] for state in states)):
            active = [index for index, state in enumerate(states) if step < state['steps']]
            command = [OPENSSL, 'dgst', '-sha1', '-binary'] + [paths[index] for index in active]
            output = subprocess.run(command, check=True, capture_output=True).stdout
            if len(output) != 20 * len(active):
                raise RuntimeError('unexpected openssl dgst output length')
            for offset, index in enumerate(active):
                digest = output[offset * 20:(offset + 1) * 20]
                state = states[index]
                if step == state['steps'] - 1:
                    state['digest'] = digest
                else:
                    write_bytes(paths[index], digest + state['salt'])
    return {state['key']: state['digest'] for state in states}


def make_bitmap(types):
    windows = {}
    for value in types:
        window = value // 256
        bit = value % 256
        block = windows.setdefault(window, bytearray(32))
        block[bit // 8] |= 0x80 >> (bit % 8)
    out = b''
    for window in sorted(windows):
        block = windows[window]
        length = len(block)
        while length > 0 and block[length - 1] == 0:
            length -= 1
        out += bytes([window, length]) + bytes(block[:length])
    return out


def nsec_rdata(next_name, types):
    return name_wire(next_name) + make_bitmap(types)


def nsec3_rdata(flags, iterations, salt, next_hash, types):
    out = bytes([1, flags]) + u16(iterations) + bytes([len(salt)]) + salt
    out += bytes([len(next_hash)]) + next_hash + make_bitmap(types)
    return out


def digest_algorithm_name(digest_type):
    if digest_type == 1:
        return 'sha1'
    if digest_type == 2:
        return 'sha256'
    return 'sha384'


def ds_rdata(dnskey_rdata, tag, algorithm, digest_type):
    digest = openssl_digest(dnskey_rdata, digest_algorithm_name(digest_type))
    return u16(tag) + bytes([algorithm, digest_type]) + digest


def write_bytes(path, data):
    with open(path, 'wb') as handle:
        handle.write(data)


def write_text(path, text):
    with open(path, 'w', encoding='ascii', newline=NL) as handle:
        handle.write(text)


def keygen(label, arguments):
    path = os.path.join(KEY_DIR, label + '.der')
    command = [OPENSSL, 'genpkey'] + arguments + ['-outform', 'DER', '-out', path]
    subprocess.run(command, check=True, capture_output=True)
    with open(path, 'rb') as handle:
        return load_der_private_key(handle.read(), None)


def has_tail_collision(dnskey):
    # DnssecTrustAnchorStore.RejectsContradictoryAndRevokedUnknownKeys rewrites the last
    # two RDATA bytes of the anchor until the key tag collides, so make sure the anchor
    # fixture admits such a collision (all 65536 two-byte variants are searched there).
    tag = key_tag(dnskey)
    for attempt in range(65536):
        candidate = bytearray(dnskey)
        candidate[-1] = attempt & 0xFF
        candidate[-2] = (attempt >> 8) & 0xFF
        if key_tag(bytes(candidate)) == tag:
            return True
    return False


def public_key_bytes(private):
    if isinstance(private, rsa.RSAPrivateKey):
        numbers = private.public_key().public_numbers()
        exponent = numbers.e.to_bytes((numbers.e.bit_length() + 7) // 8, 'big')
        modulus = numbers.n.to_bytes((numbers.n.bit_length() + 7) // 8, 'big')
        if len(exponent) < 256:
            return bytes([len(exponent)]) + exponent + modulus
        return bytes([0]) + u16(len(exponent)) + exponent + modulus
    if isinstance(private, ec.EllipticCurvePrivateKey):
        numbers = private.public_key().public_numbers()
        size = (numbers.curve.key_size + 7) // 8
        return numbers.x.to_bytes(size, 'big') + numbers.y.to_bytes(size, 'big')
    return private.public_key().public_bytes(Encoding.Raw, PublicFormat.Raw)


def sign_with_openssl(path, algorithm, data):
    digest_name = {5: 'sha1', 7: 'sha1', 8: 'sha256', 10: 'sha512', 13: 'sha256', 14: 'sha384'}.get(algorithm)
    with tempfile.TemporaryDirectory() as directory:
        data_path = os.path.join(directory, 'data.bin')
        signature_path = os.path.join(directory, 'signature.bin')
        write_bytes(data_path, data)
        if algorithm in (15, 16):
            command = [OPENSSL, 'pkeyutl', '-sign', '-rawin', '-inkey', path, '-in', data_path, '-out',
                       signature_path]
        else:
            command = [OPENSSL, 'dgst', '-' + digest_name, '-sign', path, '-out', signature_path, data_path]
        subprocess.run(command, check=True, capture_output=True)
        with open(signature_path, 'rb') as handle:
            return handle.read()


def normalize_signature(algorithm, signature):
    if algorithm not in (13, 14):
        return signature
    r, s = decode_dss_signature(signature)
    size = 32 if algorithm == 13 else 48
    return r.to_bytes(size, 'big') + s.to_bytes(size, 'big')


def verify_signature(private, algorithm, data, signature):
    public = private.public_key()
    if algorithm in (5, 7):
        public.verify(signature, data, padding.PKCS1v15(), hashes.SHA1())
    elif algorithm == 8:
        public.verify(signature, data, padding.PKCS1v15(), hashes.SHA256())
    elif algorithm == 10:
        public.verify(signature, data, padding.PKCS1v15(), hashes.SHA512())
    elif algorithm in (13, 14):
        size = 32 if algorithm == 13 else 48
        r = int.from_bytes(signature[:size], 'big')
        s = int.from_bytes(signature[size:], 'big')
        digest = hashes.SHA256() if algorithm == 13 else hashes.SHA384()
        public.verify(encode_dss_signature(r, s), data, ec.ECDSA(digest))
    else:
        public.verify(signature, data)


KEY_SPECS = [
    ('rsa_sha256', 8, ['-algorithm', 'RSA', '-pkeyopt', 'rsa_keygen_bits:2048']),
    ('rsa_sha1', 5, ['-algorithm', 'RSA', '-pkeyopt', 'rsa_keygen_bits:2048']),
    ('rsa_sha1_alt', 7, ['-algorithm', 'RSA', '-pkeyopt', 'rsa_keygen_bits:2048']),
    ('rsa_sha512', 10, ['-algorithm', 'RSA', '-pkeyopt', 'rsa_keygen_bits:2048']),
    ('rsa_wrong', 8, ['-algorithm', 'RSA', '-pkeyopt', 'rsa_keygen_bits:2048']),
    ('ec_p256', 13, ['-algorithm', 'EC', '-pkeyopt', 'ec_paramgen_curve:P-256']),
    ('ec_p384', 14, ['-algorithm', 'EC', '-pkeyopt', 'ec_paramgen_curve:P-384']),
    ('ed25519', 15, ['-algorithm', 'ED25519']),
    ('ed448', 16, ['-algorithm', 'ED448']),
    ('ed448_wrong', 16, ['-algorithm', 'ED448']),
    ('chain_root', 8, ['-algorithm', 'RSA', '-pkeyopt', 'rsa_keygen_bits:2048']),
    ('chain_com', 8, ['-algorithm', 'RSA', '-pkeyopt', 'rsa_keygen_bits:2048']),
    ('chain_example', 8, ['-algorithm', 'RSA', '-pkeyopt', 'rsa_keygen_bits:2048']),
    ('anchor', 8, ['-algorithm', 'RSA', '-pkeyopt', 'rsa_keygen_bits:2048']),
    ('candidate', 8, ['-algorithm', 'RSA', '-pkeyopt', 'rsa_keygen_bits:2048']),
    ('unknown', 8, ['-algorithm', 'RSA', '-pkeyopt', 'rsa_keygen_bits:2048']),
]


def add_request(key_label, owner, signer, rtype, labels, rdatas, metadata_label=None,
                expiration=FIXTURE_EXPIRATION, inception=FIXTURE_INCEPTION):
    REQUESTS.append({
        'key': key_label,
        'owner': owner,
        'signer': signer,
        'type': rtype,
        'labels': labels,
        'rdatas': list(rdatas),
        'metadata': metadata_label if metadata_label is not None else key_label,
        'expiration': expiration,
        'inception': inception,
    })


ADDR1 = bytes([192, 0, 2, 1])
ADDR2 = bytes([192, 0, 2, 2])


def nsec3_owner(name, iterations, salt=b''):
    return base32hex(nsec3_hash(name, iterations, salt)) + '.example.com'


def build_requests():
    for label in ('rsa_sha256', 'ec_p256', 'ed25519', 'rsa_sha1', 'rsa_sha1_alt', 'rsa_sha512', 'ec_p384',
                  'ed448'):
        add_request(label, 'www.example.com', 'example.com', TYPE_A, 3, [ADDR1, ADDR2])
    add_request('ed448', 'www.example.com', 'example.com', TYPE_A, 3, [bytes([192, 0, 2, 16])])

    add_request('ec_p256', 'www.example.com', 'example.com', TYPE_A, 3, [ADDR1],
                expiration=TEST_NOW - 1000, inception=TEST_NOW - 5000)
    add_request('ec_p256', 'www.example.com', 'example.com', TYPE_A, 3, [ADDR1],
                expiration=TEST_NOW + 5000, inception=TEST_NOW + 1000)
    add_request('ec_p256', 'www.example.com', 'example.com', TYPE_A, 3, [ADDR1],
                expiration=TEST_NOW - 100, inception=TEST_NOW + 200)

    add_request('ec_p256', 'a.example.com', 'example.com', TYPE_A, 2, [bytes([192, 0, 2, 9])])
    add_request('ec_p256', 'a.example.com', 'example.com', TYPE_A, 4, [bytes([192, 0, 2, 9])])

    root = KEYS['chain_root']
    com = KEYS['chain_com']
    example = KEYS['chain_example']
    add_request('chain_root', '', '', TYPE_DNSKEY, 0, [root['dnskey']])
    com_ds = ds_rdata(com['dnskey'], key_tag(com['dnskey']), com['algorithm'], 2)
    add_request('chain_root', 'com', '', TYPE_DS, 1, [com_ds])
    add_request('chain_com', 'com', 'com', TYPE_DNSKEY, 1, [com['dnskey']])
    example_ds = ds_rdata(example['dnskey'], key_tag(example['dnskey']), example['algorithm'], 2)
    add_request('chain_com', 'example.com', 'com', TYPE_DS, 2, [example_ds])
    corrupted_ds = bytearray(example_ds)
    corrupted_ds[4] ^= 0xFF
    add_request('chain_com', 'example.com', 'com', TYPE_DS, 2, [bytes(corrupted_ds)])
    add_request('chain_example', 'example.com', 'example.com', TYPE_DNSKEY, 2, [example['dnskey']])

    add_request('chain_example', 'www.example.com', 'example.com', TYPE_A, 3, [ADDR1])
    add_request('chain_com', 'www.example.com', 'example.com', TYPE_A, 3, [ADDR1],
                metadata_label='chain_example')
    add_request('chain_example', 'www.example.com', 'example.com', TYPE_CNAME, 3,
                [name_wire('host.example.com')])
    add_request('chain_example', 'host.example.com', 'example.com', TYPE_A, 3, [ADDR1])

    add_request('chain_example', 'host.example.com', 'example.com', TYPE_NSEC, 3,
                [nsec_rdata('zzz.example.com', [28, 46, 47])])
    add_request('chain_example', 'a.example.com', 'example.com', TYPE_NSEC, 3,
                [nsec_rdata('z.example.com', [46, 47])])
    add_request('chain_example', 'example.com', 'example.com', TYPE_NSEC, 2,
                [nsec_rdata('a.example.com', [2, 6, 46, 47, 48])])
    add_request('chain_example', 'host.example.com', 'example.com', TYPE_NSEC, 3,
                [nsec_rdata('zzz.example.com', [1, 46, 47])])

    salt = b''
    zero_hash = bytes(20)
    ones_hash = bytes([255]) * 20
    add_request('chain_example', nsec3_owner('host.example.com', 0), 'example.com', TYPE_NSEC3, 3,
                [nsec3_rdata(0, 0, salt, nsec3_hash('zzz.example.com', 0), [28, 46, 50])])
    add_request('chain_example', nsec3_owner('example.com', 0), 'example.com', TYPE_NSEC3, 3,
                [nsec3_rdata(0, 0, salt, nsec3_hash('example.com', 0), [2, 6, 46, 48, 50])])
    for flags in (0, 1):
        add_request('chain_example', base32hex(zero_hash) + '.example.com', 'example.com', TYPE_NSEC3, 3,
                    [nsec3_rdata(flags, 0, salt, ones_hash, [46, 50])])
    add_request('chain_example', nsec3_owner('child.example.com', 0), 'example.com', TYPE_NSEC3, 3,
                [nsec3_rdata(1, 0, salt, nsec3_hash('zzz.example.com', 0), [2, 46, 50])])
    add_request('chain_example', nsec3_owner('example.com', 0), 'example.com', TYPE_NSEC3, 3,
                [nsec3_rdata(1, 0, salt, nsec3_hash('example.com', 0), [2, 6, 46, 50])])
    add_request('chain_example', nsec3_owner('host.example.com', 0), 'example.com', TYPE_NSEC3, 3,
                [nsec3_rdata(0, 0, salt, nsec3_hash('zzz.example.com', 0), [1, 46, 50])])
    for iterations in (3000, 5000):
        add_request('chain_example', nsec3_owner('host.example.com', iterations), 'example.com', TYPE_NSEC3, 3,
                    [nsec3_rdata(0, iterations, salt, nsec3_hash('zzz.example.com', iterations),
                                 [28, 46, 50])])


def build_signatures():
    for request in REQUESTS:
        signing = KEYS[request['key']]
        metadata = KEYS[request['metadata']]
        data = make_signed_data(request['owner'], request['signer'], request['type'], request['labels'],
                                key_tag(metadata['dnskey']), metadata['algorithm'], request['rdatas'],
                                request['expiration'], request['inception'])
        signature = sign_with_openssl(signing['der'], signing['algorithm'], data)
        signature = normalize_signature(signing['algorithm'], signature)
        verify_signature(signing['private'], signing['algorithm'], data, signature)
        SIGNATURES[(signing['label'], data.hex())] = signature


def write_fixtures():
    signature_lines = []
    for (label, data_hex), signature in sorted(SIGNATURES.items()):
        signature_lines.append(label + TAB + data_hex + TAB + signature.hex())
    write_text(os.path.join(HERE, 'signatures.tsv'), NL.join(signature_lines) + NL)

    digest_lines = []
    seen_digests = {}
    for label in sorted(KEYS):
        entry = KEYS[label]
        for digest_type in (1, 2, 3, 4):
            cache_key = (entry['dnskey'], digest_type)
            if cache_key not in seen_digests:
                seen_digests[cache_key] = openssl_digest(entry['dnskey'],
                                                         digest_algorithm_name(digest_type))
            digest_lines.append(entry['dnskey'].hex() + TAB + str(digest_type) + TAB +
                                seen_digests[cache_key].hex())
    write_text(os.path.join(HERE, 'ds_digests.tsv'), NL.join(digest_lines) + NL)

    hash_lines = []
    for (name, iterations, salt), digest in sorted(NSEC3_CACHE.items()):
        salt_text = salt.hex() if salt else '-'
        hash_lines.append(name + TAB + str(iterations) + TAB + salt_text + TAB + digest.hex())
    write_text(os.path.join(HERE, 'nsec3_hashes.tsv'), NL.join(hash_lines) + NL)


def main():
    if not os.path.isdir(KEY_DIR):
        os.makedirs(KEY_DIR)
    for label, algorithm, arguments in KEY_SPECS:
        for _ in range(64):
            private = keygen(label, arguments)
            dnskey = u16(257) + bytes([3, algorithm]) + public_key_bytes(private)
            if label != 'anchor' or has_tail_collision(dnskey):
                break
        write_bytes(os.path.join(KEY_DIR, label + '.dnskey'), dnskey)
        if algorithm == 16:
            seed = private.private_bytes(Encoding.Raw, PrivateFormat.Raw, NoEncryption())
            write_bytes(os.path.join(KEY_DIR, label + '.seed'), seed)
        KEYS[label] = {
            'label': label,
            'algorithm': algorithm,
            'dnskey': dnskey,
            'private': private,
            'der': os.path.join(KEY_DIR, label + '.der'),
        }
    NSEC3_CACHE.update(compute_nsec3_hashes(NSEC3_TARGETS))
    build_requests()
    build_signatures()
    write_fixtures()
    print('generated ' + str(len(KEYS)) + ' keys, ' + str(len(SIGNATURES)) + ' signatures, ' +
          str(len(NSEC3_CACHE)) + ' NSEC3 hashes')


if __name__ == '__main__':
    main()
