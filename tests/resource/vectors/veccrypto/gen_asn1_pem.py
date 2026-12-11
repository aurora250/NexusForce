#!/usr/bin/env python3
"""Generate ASN.1 DER / PEM boundary vectors."""

import base64
import random
from pathlib import Path

from vecder import tlv, der_length, integer, octet_string, bit_string, sequence, set_of, context, oid

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / 'asn1'
PEM_OUT = ROOT / 'pem'
OUT.mkdir(parents=True, exist_ok=True)
PEM_OUT.mkdir(parents=True, exist_ok=True)
random.seed(6979)

UNIVERSAL = {'boolean': 0x01, 'integer': 0x02, 'bit_string': 0x03, 'octet_string': 0x04,
             'null': 0x05, 'oid': 0x06, 'object_descriptor': 0x07, 'real': 0x09,
             'enumerated': 0x0A, 'utf8_string': 0x0C, 'relative_oid': 0x0D,
             'numeric_string': 0x12, 'printable_string': 0x13, 't61_string': 0x14,
             'videotex_string': 0x15, 'ia5_string': 0x16, 'utc_time': 0x17,
             'generalized_time': 0x18, 'graphic_string': 0x19, 'visible_string': 0x1A,
             'general_string': 0x1B, 'universal_string': 0x1C, 'bmp_string': 0x1E}


def add(rows, data: bytes, expect: int, tag: int, constructed: int, header_size: int, value: bytes,
        tag_class: int, tag_number: int):
    rows.append('|'.join([data.hex(), str(expect), str(tag), str(constructed), str(header_size),
                          value.hex(), str(tag_class), str(tag_number)]))


def tlv_rows():
    rows = []
    for name, tag in UNIVERSAL.items():
        content = bytes([0x01, 0x02, 0x03])
        data = bytes([tag, len(content)]) + content
        add(rows, data, 1, tag, 0, 2, content, 0, tag)
    # Length boundaries on OCTET STRING.
    for length in [0, 1, 2, 126, 127, 128, 129, 255, 256, 1024, 65535]:
        content = bytes((index * 7 + length) & 0xFF for index in range(length))
        data = tlv(0x04, content)
        header = 2 if length < 128 else (3 if length < 256 else (4 if length < 65536 else 5))
        add(rows, data, 1, 0x04, 0, header, content, 0, 0x04)
    # SEQUENCE with nested elements and SET.
    inner = sequence(integer(1), octet_string(b'abc'))
    add(rows, inner, 1, 0x30, 1, 2, inner[2:], 0, 0x10)
    inner = set_of(integer(5), integer(7))
    add(rows, inner, 1, 0x31, 1, 2, inner[2:], 0, 0x11)
    # Context/application/private classes, constructed and primitive.
    for identifier, klass, number in [(0xA0, 2, 0), (0x80, 2, 0), (0xA3, 2, 3), (0x81, 2, 1),
                                       (0x42, 1, 2), (0xC5, 3, 5), (0xE1, 3, 1)]:
        content = b'\xAA\xBB'
        data = bytes([identifier, len(content)]) + content
        add(rows, data, 1, identifier, 1 if identifier & 0x20 else 0, 2, content, klass, number)
    # Structural rejections.
    add(rows, b'\x02\x01', 0, 0, 0, 0, b'', 0, 0)
    add(rows, b'\x02', 0, 0, 0, 0, b'', 0, 0)
    add(rows, b'\x02\x03\x01\x02', 0, 0, 0, 0, b'', 0, 0)
    add(rows, b'\x02\x80\x00\x00', 0, 0, 0, 0, b'', 0, 0)
    add(rows, b'\x04\x81\x7F' + bytes(127), 0, 0, 0, 0, b'', 0, 0)
    add(rows, b'\x04\x82\x00\x80' + bytes(128), 0, 0, 0, 0, b'', 0, 0)
    add(rows, b'\x04\x89' + bytes(8), 0, 0, 0, 0, b'', 0, 0)
    add(rows, b'\x04\x84\x01\x00\x00\x01', 0, 0, 0, 0, b'', 0, 0)
    add(rows, b'\x1F\x01\x00', 0, 0, 0, 0, b'', 0, 0)
    add(rows, b'\xBF\x02\xAA\xBB', 0, 0, 0, 0, b'', 0, 0)
    add(rows, b'\x9F\x02\xAA\xBB', 0, 0, 0, 0, b'', 0, 0)
    add(rows, b'\x00\x00', 0, 0, 0, 0, b'', 0, 0)
    add(rows, b'\x08\x01\x00', 0, 0, 0, 0, b'', 0, 0)
    add(rows, b'\x22\x00', 0, 0, 0, 0, b'', 0, 0)
    add(rows, b'\x10\x00', 0, 0, 0, 0, b'', 0, 0)
    add(rows, b'\x31\x00', 1, 0x31, 1, 2, b'', 0, 0x11)
    add(rows, b'\x1A\x20\x00', 0, 0, 0, 0, b'', 0, 0)
    add(rows, b'', 0, 0, 0, 0, b'', 0, 0)
    # Non-minimal but otherwise valid length forms that DER forbids.
    add(rows, b'\x04\x82\x00\x01\xAA', 0, 0, 0, 0, b'', 0, 0)
    add(rows, b'\x04\x81\x01\xAA', 0, 0, 0, 0, b'', 0, 0)
    return rows


def nested_element(depth: int, seed: int):
    leaf_value = bytes([seed & 0xFF])
    element = octet_string(leaf_value)
    leaves = [leaf_value.hex()]
    for _ in range(depth):
        element = sequence(element)
    return element, [leaf_value.hex()], depth


def nested_rows():
    rows = []
    for depth in [1, 2, 3, 8, 32, 63, 64, 65, 66]:
        element, leaves, _ = nested_element(depth, depth)
        max_leaf_depth = depth - 1
        expect = 1 if depth <= 64 else 0
        rows.append('|'.join([element.hex(), str(expect), ','.join(leaves), str(max_leaf_depth)]))
    # Mixed tree: sequence(set(integer, sequence(octet)), context(0) wrapping two leaves).
    tree = sequence(set_of(integer(1), sequence(octet_string(b'ab'), octet_string(b'cd'))),
                    context(0, octet_string(b'ef') + integer(2)))
    leaves = [b'\x01'.hex(), b'ab'.hex(), b'cd'.hex(), b'ef'.hex(), b'\x02'.hex()]
    rows.append('|'.join([tree.hex(), '1', ','.join(leaves), '2']))
    return rows


def writer_rows():
    rows = []
    values = [0, 1, 2, 127, 128, 255, 256, 65535, 65536, 2 ** 63 - 1, 2 ** 63, 2 ** 64 - 1,
              2 ** 128 - 1, 2 ** 1024 - 1]
    for value in values:
        rows.append('integer|' + value.to_bytes(max(1, (value.bit_length() + 7) // 8), 'big').hex() + '|' + integer(value).hex())
    for size in [0, 1, 127, 128, 255, 256]:
        content = bytes((index * 11 + size) & 0xFF for index in range(size))
        rows.append('octet|' + content.hex() + '|' + octet_string(content).hex())
    for unused in [0, 1, 3, 7]:
        content = bytes([0xF0, 0x0F])
        rows.append('bit|' + content.hex() + '|' + str(unused) + '|' + tlv(0x03, bytes([unused]) + content).hex())
    encoded_oids = [b'\x2A\x86\x48\x86\xF7\x0D\x01\x01\x0B', b'\x2B\x06\x01\x05\x05\x07\x02\x01',
                    b'\x55\x04\x03']
    for encoded in encoded_oids:
        rows.append('oid|' + encoded.hex() + '|' + oid(encoded).hex())
    return rows


def oid_rows():
    rows = []
    def decode_oid(encoded: bytes) -> str:
        first = 0
        index = 0
        while index < len(encoded):
            first = (first << 7) | (encoded[index] & 0x7F)
            index += 1
            if not encoded[index - 1] & 0x80:
                break
        arcs = [first // 40 if first < 80 else 2, first % 40 if first < 80 else first - 80]
        value = 0
        while index < len(encoded):
            value = (value << 7) | (encoded[index] & 0x7F)
            index += 1
            if not encoded[index - 1] & 0x80:
                arcs.append(value)
                value = 0
        return '.'.join(str(arc) for arc in arcs)

    valid = [
        '2a864886f70d01010b',
        '2b06010505070201',
        '550403',
        '2a8648ce3d030107',
        '810001',
        '8837',
        '2b81040022',
        '2b81040023',
        '2b6570',
        '2b6571',
        '00',
        '2a',
        '2a03',
        '0603',
    ]
    for encoded in valid:
        rows.append('|'.join([encoded, '1', decode_oid(bytes.fromhex(encoded))]))
    invalid = ['', '80', 'ff', '2a80', '2a8080', '2bffffffffffffffffffff7f']
    for encoded in invalid:
        rows.append('|'.join([encoded, '0', '']))
    return rows


def pem_text(label: str, der: bytes, width: int = 64, crlf: bool = False, trailing_newline: bool = True,
             leading: str = '', line_suffix: str = '') -> str:
    body = base64.b64encode(der).decode('ascii')
    lines = [body[index:index + width] for index in range(0, len(body), width)]
    text = leading + f'-----BEGIN {label}-----' + line_suffix
    for line in lines:
        text += line + line_suffix
    text += f'-----END {label}-----' + (line_suffix if trailing_newline else '')
    if crlf:
        text = text.replace('\n', '\r\n')
    return text


def plain(label, der):
    body = base64.b64encode(der).decode('ascii')
    text = f'-----BEGIN {label}-----\n'
    for index in range(0, len(body), 64):
        text += body[index:index + 64] + '\n'
    text += f'-----END {label}-----\n'
    return text


def pem_rows():
    rows = []
    der = bytes((index * 3 + 1) & 0xFF for index in range(200))
    der2 = bytes((index * 5 + 2) & 0xFF for index in range(77))
    rows.append('|'.join(['single', plain('CERTIFICATE', der).encode().hex(), '1', 'CERTIFICATE', der.hex()]))
    crlf = plain('CERTIFICATE', der).replace('\n', '\r\n')
    rows.append('|'.join(['crlf', crlf.encode().hex(), '1', 'CERTIFICATE', der.hex()]))
    no_trailing = plain('CERTIFICATE', der).rstrip('\n')
    rows.append('|'.join(['no_trailing_nl', no_trailing.encode().hex(), '1', 'CERTIFICATE', der.hex()]))
    leading = 'subject=/CN=test\nissuer=/CN=root\n' + plain('PRIVATE KEY', der)
    rows.append('|'.join(['leading_text', leading.encode().hex(), '1', 'PRIVATE KEY', der.hex()]))
    rows.append('|'.join(['width76', pem_text('CERTIFICATE', der, width=76).encode().hex(), '1', 'CERTIFICATE', der.hex()]))
    rows.append('|'.join(['crlf_no_trailing', pem_text('CERTIFICATE', der, crlf=True, trailing_newline=False).encode().hex(), '1', 'CERTIFICATE', der.hex()]))
    spaced = plain('CERTIFICATE', der).replace('\n', ' \n', 2)
    rows.append('|'.join(['spaces', spaced.encode().hex(), '1', 'CERTIFICATE', der.hex()]))
    rows.append('|'.join(['hyphen_label', plain('X509 CRL', der2).encode().hex(), '1', 'X509 CRL', der2.hex()]))
    rows.append('|'.join(['underscore_label', plain('OCSP_RESPONSE', der2).encode().hex(), '1', 'OCSP_RESPONSE', der2.hex()]))
    rows.append('|'.join(['empty_der', plain('CERTIFICATE', b'').encode().hex(), '1', 'CERTIFICATE', '']))
    rows.append('|'.join(['bad_base64', plain('CERTIFICATE', der).replace('A', '!', 1).encode().hex(), '0', '', '']))
    rows.append('|'.join(['missing_end', ('-----BEGIN CERTIFICATE-----\n' + base64.b64encode(der).decode() + '\n').encode().hex(), '0', '', '']))
    rows.append('|'.join(['mismatched_label', plain('CERTIFICATE', der).replace('END CERTIFICATE', 'END PRIVATE KEY').encode().hex(), '0', '', '']))
    rows.append('|'.join(['empty_label', ('-----BEGIN -----\nAAAA\n-----END -----\n').encode().hex(), '0', '', '']))
    rows.append('|'.join(['invalid_label', ('-----BEGIN A/B-----\nAAAA\n-----END A/B-----\n').encode().hex(), '0', '', '']))
    rows.append('|'.join(['bad_padding', ('-----BEGIN CERTIFICATE-----\nAAA\n-----END CERTIFICATE-----\n').encode().hex(), '0', '', '']))
    rows.append('|'.join(['end_before_begin', ('-----END CERTIFICATE-----\n-----BEGIN CERTIFICATE-----\nAAAA\n'
                                     '-----END CERTIFICATE-----\n').encode().hex(), '1', 'CERTIFICATE', '000000']))
    encrypted = ('-----BEGIN RSA PRIVATE KEY-----\nProc-Type: 4,ENCRYPTED\nDEK-Info: AES-128-CBC,00\n\n' +
                 base64.b64encode(der).decode() + '\n-----END RSA PRIVATE KEY-----\n')
    rows.append('|'.join(['pem_headers', encrypted.encode().hex(), '0', '', '']))
    return rows


def pem_multi_rows():
    der = bytes((index * 3 + 1) & 0xFF for index in range(200))
    der2 = bytes((index * 5 + 2) & 0xFF for index in range(77))
    text = 'noise\n' + plain('CERTIFICATE', der) + 'between\n' + plain('PRIVATE KEY', der2)
    rows = []
    rows.append('|'.join([text.encode().hex(), 'CERTIFICATE', der.hex(), 'PRIVATE KEY', der2.hex()]))
    text2 = plain('A B', b'') + 'trailing'
    rows.append('|'.join([text2.encode().hex(), 'A B', '', '', '']))
    return rows


def pem_encode_rows():
    rows = []
    der = bytes((index * 3 + 1) & 0xFF for index in range(200))
    for label in ['CERTIFICATE', 'PRIVATE KEY', 'EC PRIVATE KEY', 'X509 CRL', 'OCSP RESPONSE',
                  'A_B-C 123']:
        rows.append('|'.join([label.encode().hex(), der.hex(), plain(label, der).encode().hex()]))
    rows.append('|'.join(['CERTIFICATE'.encode().hex(), '', plain('CERTIFICATE', b'').encode().hex()]))
    for label in ['', 'A/B', 'A:B', 'A\nB', 'A= B']:
        rows.append('|'.join([label.encode().hex(), '', '']))
    return rows


def main():
    (OUT / 'asn1_tlv.tsv').write_text(
        '# der|expect|tag|constructed|header_size|value|class|tag_number\n' + '\n'.join(tlv_rows()) + '\n',
        encoding='ascii')
    (OUT / 'asn1_nested.tsv').write_text(
        '# der|expect|leaves|enterable_depth\n' + '\n'.join(nested_rows()) + '\n', encoding='ascii')
    (OUT / 'asn1_writer.tsv').write_text(
        '# kind|value|unused_bits_or_empty|expected\n' + '\n'.join(writer_rows()) + '\n', encoding='ascii')
    (OUT / 'asn1_oid.tsv').write_text(
        '# encoded|expect|text\n' + '\n'.join(oid_rows()) + '\n', encoding='ascii')
    (PEM_OUT / 'pem_cases.tsv').write_text(
        '# name|text|expect|label|der\n' + '\n'.join(pem_rows()) + '\n', encoding='ascii')
    (PEM_OUT / 'pem_multi.tsv').write_text(
        '# text|label1|der1|label2|der2\n' + '\n'.join(pem_multi_rows()) + '\n', encoding='ascii')
    (PEM_OUT / 'pem_encode.tsv').write_text(
        '# label|der|expected\n' + '\n'.join(pem_encode_rows()) + '\n', encoding='ascii')
    print('written asn1/pem vectors')


if __name__ == '__main__':
    main()