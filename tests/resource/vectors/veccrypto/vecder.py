"""Minimal DER encoder helpers shared by the vector generators."""


def der_length(length: int) -> bytes:
    if length < 0x80:
        return bytes([length])
    encoded = length.to_bytes((length.bit_length() + 7) // 8, 'big')
    return bytes([0x80 | len(encoded)]) + encoded


def tlv(tag: int, content: bytes) -> bytes:
    return bytes([tag]) + der_length(len(content)) + content


def integer_content(value: int) -> bytes:
    raw = value.to_bytes(max(1, (value.bit_length() + 7) // 8), 'big')
    if raw[0] & 0x80:
        raw = bytes([0x00]) + raw
    return raw


def integer(value: int) -> bytes:
    return tlv(0x02, integer_content(value))


def octet_string(content: bytes) -> bytes:
    return tlv(0x04, content)


def bit_string(content: bytes) -> bytes:
    return tlv(0x03, bytes([0x00]) + content)


def oid(content: bytes) -> bytes:
    return tlv(0x06, content)


def sequence(*items: bytes) -> bytes:
    return tlv(0x30, b''.join(items))


def set_of(*items: bytes) -> bytes:
    return tlv(0x31, b''.join(items))


def context(tag_number: int, content: bytes, constructed: bool = True) -> bytes:
    return tlv((0xA0 if constructed else 0x80) | tag_number, content)


NULL = tlv(0x05, b'')

RSA_OID = bytes([0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x01])
EC_PUBLIC_KEY_OID = bytes([0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x02, 0x01])


def algorithm_identifier(oid_bytes: bytes, parameters: bytes = NULL) -> bytes:
    return sequence(oid(oid_bytes), parameters)