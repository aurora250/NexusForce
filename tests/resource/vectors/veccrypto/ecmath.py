"""Pure Python NIST prime curve arithmetic and RFC 6979 (reference for differential tests)."""

import hashlib
import hmac


class Curve:
    def __init__(self, name, p, a, b, n, gx, gy, oid, field_bytes, hash_name):
        self.name = name
        self.p = p
        self.a = a
        self.b = b
        self.n = n
        self.gx = gx
        self.gy = gy
        self.oid = oid
        self.field_bytes = field_bytes
        self.hash_name = hash_name

    @property
    def generator(self):
        return (self.gx, self.gy)


def _inverse(value, modulus):
    return pow(value, -1, modulus)


def point_add(curve, first, second):
    if first is None:
        return second
    if second is None:
        return first
    x1, y1 = first
    x2, y2 = second
    p = curve.p
    if x1 == x2:
        if (y1 + y2) % p == 0:
            return None
        slope = (3 * x1 * x1 + curve.a) * _inverse(2 * y1 % p, p) % p
    else:
        slope = (y2 - y1) * _inverse((x2 - x1) % p, p) % p
    x3 = (slope * slope - x1 - x2) % p
    y3 = (slope * (x1 - x3) - y1) % p
    return (x3, y3)


def point_mul(curve, scalar, point=None):
    result = None
    addend = curve.generator if point is None else point
    while scalar:
        if scalar & 1:
            result = point_add(curve, result, addend)
        addend = point_add(curve, addend, addend)
        scalar >>= 1
    return result


def bits2int(data: bytes, qlen: int) -> int:
    value = int.from_bytes(data, 'big')
    excess = len(data) * 8 - qlen
    if excess > 0:
        value >>= excess
    return value


def int2octets(value: int, length: int) -> bytes:
    return value.to_bytes(length, 'big')


def rfc6979_nonce(curve: Curve, private: int, digest: bytes, hash_name: str) -> int:
    qlen = curve.n.bit_length()
    rlen = (qlen + 7) // 8
    hlen = hashlib.new(hash_name).digest_size
    v = b'\x01' * hlen
    k = b'\x00' * hlen

    def mac(key, data):
        return hmac.new(key, data, hash_name).digest()

    reduced = bits2int(digest, qlen) % curve.n
    seed = int2octets(private, rlen) + int2octets(reduced, rlen)
    k = mac(k, v + b'\x00' + seed)
    v = mac(k, v)
    k = mac(k, v + b'\x01' + seed)
    v = mac(k, v)
    while True:
        candidate = b''
        while len(candidate) < rlen:
            v = mac(k, v)
            candidate += v
        nonce = bits2int(candidate[:rlen], qlen)
        if 1 <= nonce < curve.n:
            return nonce
        k = mac(k, v + b'\x00')
        v = mac(k, v)


def sign(curve: Curve, private: int, digest: bytes, hash_name: str, nonce: int = None):
    if nonce is None:
        nonce = rfc6979_nonce(curve, private, digest, hash_name)
    point = point_mul(curve, nonce)
    r = point[0] % curve.n
    e = bits2int(digest, curve.n.bit_length()) % curve.n
    s = (_inverse(nonce, curve.n) * (e + r * private)) % curve.n
    return r, s


def public_from_private(curve: Curve, private: int):
    return point_mul(curve, private)


def encode_point(curve: Curve, point, compressed: bool = False) -> bytes:
    if point is None:
        return b'\x00'
    x, y = point
    xb = int2octets(x, curve.field_bytes)
    if compressed:
        return bytes([0x02 | (y & 1)]) + xb
    return b'\x04' + xb + int2octets(y, curve.field_bytes)


def decode_point(curve: Curve, data: bytes):
    if len(data) == 1 + curve.field_bytes and data[0] in (0x02, 0x03):
        x = int.from_bytes(data[1:], 'big')
        if x >= curve.p:
            return None
        alpha = (pow(x, 3, curve.p) + curve.a * x + curve.b) % curve.p
        beta = pow(alpha, (curve.p + 1) // 4, curve.p)
        if beta * beta % curve.p != alpha:
            return None
        y = beta if (beta & 1) == (data[0] & 1) else curve.p - beta
        return (x, y)
    if len(data) == 1 + 2 * curve.field_bytes and data[0] == 0x04:
        x = int.from_bytes(data[1:1 + curve.field_bytes], 'big')
        y = int.from_bytes(data[1 + curve.field_bytes:], 'big')
        if x >= curve.p or y >= curve.p:
            return None
        if (y * y - (pow(x, 3, curve.p) + curve.a * x + curve.b)) % curve.p != 0:
            return None
        return (x, y)
    return None


P256 = Curve(
    'secp256r1',
    p=0xFFFFFFFF00000001000000000000000000000000FFFFFFFFFFFFFFFFFFFFFFFF,
    a=0xFFFFFFFF00000001000000000000000000000000FFFFFFFFFFFFFFFFFFFFFFFC,
    b=0x5AC635D8AA3A93E7B3EBBD55769886BC651D06B0CC53B0F63BCE3C3E27D2604B,
    n=0xFFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551,
    gx=0x6B17D1F2E12C4247F8BCE6E563A440F277037D812DEB33A0F4A13945D898C296,
    gy=0x4FE342E2FE1A7F9B8EE7EB4A7C0F9E162BCE33576B315ECECBB6406837BF51F5,
    oid=bytes([0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x03, 0x01, 0x07]),
    field_bytes=32, hash_name='sha256')

P384 = Curve(
    'secp384r1',
    p=0xFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFEFFFFFFFF0000000000000000FFFFFFFF,
    a=0xFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFEFFFFFFFF0000000000000000FFFFFFFC,
    b=0xB3312FA7E23EE7E4988E056BE3F82D19181D9C6EFE8141120314088F5013875AC656398D8A2ED19D2A85C8EDD3EC2AEF,
    n=0xFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFC7634D81F4372DDF581A0DB248B0A77AECEC196ACCC52973,
    gx=0xAA87CA22BE8B05378EB1C71EF320AD746E1D3B628BA79B9859F741E082542A385502F25DBF55296C3A545E3872760AB7,
    gy=0x3617DE4A96262C6F5D9E98BF9292DC29F8F41DBD289A147CE9DA3113B5F0B8C00A60B1CE1D7E819D7A431D7C90EA0E5F,
    oid=bytes([0x2B, 0x81, 0x04, 0x00, 0x22]),
    field_bytes=48, hash_name='sha384')

P521 = Curve(
    'secp521r1',
    p=(1 << 521) - 1,
    a=(1 << 521) - 4,
    b=0x0051953EB9618E1C9A1F929A21A0B68540EEA2DA725B99B315F3B8B489918EF109E156193951EC7E937B1652C0BD3BB1BF073573DF883D2C34F1EF451FD46B503F00,
    n=0x01FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFA51868783BF2F966B7FCC0148F709A5D03BB5C9B8899C47AEBB6FB71E91386409,
    gx=0x00C6858E06B70404E9CD9E3ECB662395B4429C648139053FB521F828AF606B4D3DBAA14B5E77EFE75928FE1DC127A2FFA8DE3348B3C1856A429BF97E7E31C2E5BD66,
    gy=0x011839296A789A3BC0045C8A5FB42C7D1BD998F54449579B446817AFBD17273E662C97EE72995EF42640C550B9013FAD0761353C7086A272C24088BE94769FD16650,
    oid=bytes([0x2B, 0x81, 0x04, 0x00, 0x23]),
    field_bytes=66, hash_name='sha512')

CURVES = {'secp256r1': P256, 'secp384r1': P384, 'secp521r1': P521}


def sec1_private(curve: Curve, scalar: int, include_public: bool = True) -> bytes:
    """Encode a SEC1 ECPrivateKey structure with the named curve parameters."""
    from vecder import integer, octet_string, sequence, context, oid, bit_string
    items = [integer(1), octet_string(int2octets(scalar, curve.field_bytes))]
    items.append(context(0, oid(curve.oid), constructed=True))
    if include_public:
        point = encode_point(curve, public_from_private(curve, scalar))
        items.append(context(1, bit_string(point), constructed=True))
    return sequence(*items)