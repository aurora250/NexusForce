#!/usr/bin/env python3
"""Generate bigint differential vectors against Python int semantics."""

import random
from math import gcd
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / 'bigint'

MAX_BITS = 16384


def h(value: int) -> str:
    if value == 0:
        return '00'
    return format(value, 'x').rjust((value.bit_length() + 7) // 8 * 2, '0')


def rand(bits: int) -> int:
    if bits <= 0:
        return 0
    return random.getrandbits(bits) | (1 << (bits - 1))


def rand_odd(bits: int) -> int:
    return rand(bits) | 1


def emit(rows, op, i1='', i2='', i3='', o1='', o2=''):
    rows.append('|'.join([op, i1, i2, i3, o1, o2]))


SIZES = [1, 2, 7, 8, 9, 15, 16, 17, 31, 32, 33, 63, 64, 65, 127, 128, 129,
         255, 256, 257, 511, 512, 513, 1023, 1024, 1025, 2047, 2048, 2049,
         4095, 4096, 4097, 8191, 8192, 8193, 16383, 16384]


def fixed_values():
    values = [0, 1, 2, 3, 4, 255, 256, 65535, 65536, 65537,
              (1 << 32) - 1, 1 << 32, (1 << 32) + 1,
              (1 << 64) - 1, 1 << 64, (1 << 64) + 1,
              (1 << MAX_BITS) - 1, 1 << (MAX_BITS - 1),
              (1 << (MAX_BITS - 1)) - 1, 1 << (MAX_BITS - 2)]
    for bits in SIZES:
        values.append(rand(bits))
        values.append(rand_odd(bits))
    return values


def gen_arith(rows):
    pairs = []
    for bits in SIZES:
        a = rand(bits)
        b = rand(bits)
        pairs.extend([(a, b), (b, a), (a, a), (a, 0), (0, a), (a, 1), (1, a)])
    for _ in range(150):
        pairs.append((random.getrandbits(random.choice(SIZES)),
                      random.getrandbits(random.choice(SIZES))))
    for a, b in pairs:
        total = a + b
        emit(rows, 'add', h(a), h(b), '', h(total) if total.bit_length() <= MAX_BITS else 'ERR')
        emit(rows, 'sub', h(a), h(b), '', h(a - b) if a >= b else 'ERR')
        product = a * b
        emit(rows, 'mul', h(a), h(b), '', h(product) if product.bit_length() <= MAX_BITS else 'ERR')
    top = (1 << MAX_BITS) - 1
    half = 1 << (MAX_BITS - 1)
    emit(rows, 'add', h(top), h(1), '', 'ERR')
    emit(rows, 'add', h(top), h(0), '', h(top))
    emit(rows, 'add', h(half), h(half - 1), '', h(top))
    emit(rows, 'add', h(half - 1), h(half), '', h(top))
    emit(rows, 'sub', h(0), h(1), '', 'ERR')
    emit(rows, 'sub', h(top), h(top), '', h(0))
    emit(rows, 'mul', h(top), h(1), '', h(top))
    emit(rows, 'mul', h(1 << 8192), h(1 << 8192), '', 'ERR')
    emit(rows, 'mul', h((1 << 8192) - 1), h((1 << 8192) - 1), '', h(((1 << 8192) - 1) ** 2))
    emit(rows, 'mul', h(top), h(0), '', h(0))
    emit(rows, 'mul', h(top), h(2), '', 'ERR')


def gen_shift(rows):
    for bits in [0, 1, 31, 32, 33, 63, 64, 65, 127, 128, 129, 1023, 1024, 4096, 8191, 8192, 16383]:
        value = random.getrandbits(random.choice([1, 8, 33, 64, 129, 257, 1025, 4097]))
        for shift in [0, 1, 31, 32, 33, 63, 64, 100, 1024]:
            result = value << shift
            emit(rows, 'shl', h(value), str(shift), '', h(result) if result.bit_length() <= MAX_BITS else 'ERR')
            emit(rows, 'shr', h(value), str(shift), '', h(value >> shift))
        large = 1 << max(0, MAX_BITS - bits - 1)
        if large.bit_length() + bits <= MAX_BITS:
            emit(rows, 'shl', h(large), str(bits), '', h(large << bits))
            emit(rows, 'shr', h(large << bits), str(bits), '', h(large))
    top = (1 << MAX_BITS) - 1
    emit(rows, 'shl', h(top), '1', '', 'ERR')
    emit(rows, 'shl', h(top), '0', '', h(top))
    emit(rows, 'shl', h(0), '16384', '', h(0))
    emit(rows, 'shr', h(top), '16384', '', '00')
    emit(rows, 'shr', h(top), '16385', '', '00')
    emit(rows, 'shr', h(1), '16384', '', '00')


def gen_div_mod(rows):
    moduli = [
        1, 2, 3, 4, 5, 7, 8, 9, 15, 16, 17, 255, 256, 257, 65535, 65536, 65537,
        (1 << 32) - 1, 1 << 32, (1 << 32) + 1, (1 << 64) - 1, 1 << 64,
        (1 << 128) - 1, 1 << 128, (1 << 256) - 1, 1 << 256,
        (1 << 1024) - 1, 1 << 1024, (1 << 2048) - 1, 1 << 2048,
        (1 << 4096) - 1, 1 << 4096, (1 << 8192) - 1, 1 << 8192,
        (1 << 16384) - 1,
    ]
    moduli += [rand_odd(bits) for bits in [32, 64, 128, 256, 512, 1024, 2048, 4096, 8192, 16384]]
    moduli += [rand(bits) | 2 for bits in [8, 16, 64, 128, 256, 512, 1024, 2048]]
    dividends = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 255, 256, 257, 65536,
                 (1 << 32) - 1, 1 << 32, (1 << 64) - 1, 1 << 64, (1 << 128) - 1,
                 (1 << 256) - 1, 1 << 256, (1 << 1024) - 1, 1 << 1024,
                 (1 << 2048) - 1, (1 << 4096) - 1, (1 << 8192) - 1, (1 << 16384) - 1,
                 (1 << 16384) - 2, 3 << 16000]
    dividends += [random.getrandbits(bits) for bits in [1, 31, 32, 33, 63, 64, 65, 128, 256, 512, 1024, 2048, 4096, 8192, 16383]]
    for modulus in moduli:
        bits = modulus.bit_length()
        samples = 4 if bits <= 512 else (2 if bits <= 2048 else 1)
        for dividend in random.sample(dividends, samples):
            emit(rows, 'divmod', h(dividend), h(modulus), '', h(dividend // modulus), h(dividend % modulus))
            emit(rows, 'mod', h(dividend), h(modulus), '', h(dividend % modulus))
        for _ in range(1 if bits > 512 else 2):
            widths = [min(bits, MAX_BITS) for bits in
                      [modulus.bit_length(), modulus.bit_length() + 64, 2 * modulus.bit_length(),
                       4 * modulus.bit_length()]]
            a = random.getrandbits(random.choice(widths))
            b = random.getrandbits(random.choice(widths))
            emit(rows, 'modadd', h(a), h(b), h(modulus), h((a + b) % modulus))
            emit(rows, 'modsub', h(a), h(b), h(modulus), h((a - b) % modulus))
            emit(rows, 'modmul', h(a), h(b), h(modulus), h((a * b) % modulus))
    emit(rows, 'mod', h(7), h(0), '', 'ERR')
    emit(rows, 'divmod', h(7), h(0), '', 'ERR')
    emit(rows, 'modadd', h(7), h(7), h(0), 'ERR')
    emit(rows, 'modsub', h(7), h(7), h(0), 'ERR')
    emit(rows, 'modmul', h(7), h(7), h(0), 'ERR')


def gen_modexp(rows):
    # The constant-time mod_exp always runs modulus_bits + 128 rounds, so wide moduli are
    # covered by a small number of cases to keep the differential suite fast.
    small = [1, 2, 3, 4, 5, 7, 8, 9, 16, 255, 256, 257, 65537, (1 << 32) - 1, 1 << 32,
             (1 << 64) - 1, 1 << 64, (1 << 128) - 1, 1 << 128, (1 << 256) - 1, 1 << 256]
    small += [rand_odd(bits) for bits in [32, 64, 128, 256]]
    small += [rand(bits) | 2 for bits in [16, 64, 128, 256]]
    exponents = [0, 1, 2, 3, 4, 5, 17, 65537, (1 << 32) + 1, (1 << 64) - 1, 1 << 64,
                 (1 << 128) - 1, (1 << 256) - 1]
    exponents += [random.getrandbits(bits) for bits in [8, 64, 256]]
    for modulus in small:
        for exponent in random.sample(exponents, 3):
            bases = [0, 2, modulus - 1 if modulus > 1 else 0,
                     random.getrandbits(modulus.bit_length())]
            for base in bases:
                emit(rows, 'modexp', h(base), h(exponent), h(modulus), h(pow(base, exponent, modulus)))
    for modulus in [rand_odd(512)]:
        for exponent in [0, 65537]:
            for base in [2, modulus - 1, random.getrandbits(512)]:
                emit(rows, 'modexp', h(base), h(exponent), h(modulus), h(pow(base, exponent, modulus)))
    emit(rows, 'modexp', h(2), h(65537), h((1 << 1024) - 1), h(pow(2, 65537, (1 << 1024) - 1)))
    emit(rows, 'modexp', h(2), h(65537), h((1 << 2048) - 1), h(pow(2, 65537, (1 << 2048) - 1)))
    emit(rows, 'modexp', h(2), h(10), h(0), 'ERR')


def gen_modinv(rows):
    cases = [
        (0, 0), (0, 1), (1, 1), (0, 2), (1, 2), (2, 2), (3, 2), (2, 4), (3, 4),
        (5, 5), (5, 6), (7, 8), (8, 9), (9, 8), (65537, 1 << 32),
        ((1 << 256) - 1, 1 << 256), (1 << 256, (1 << 256) - 1),
        ((1 << 1024) - 1, 1 << 1024), (1 << 1024, (1 << 1024) - 1),
        ((1 << 2048) - 1, 1 << 2048), (1 << 2048, (1 << 2048) - 1),
        ((1 << 4096) - 1, 1 << 4096),
    ]
    for _ in range(60):
        modulus = random.choice([rand_odd(bits) for bits in [3, 5, 17, 33, 65, 129, 257, 1025]])
        value = random.getrandbits(modulus.bit_length() + random.choice([-1, 0, 0, 8, 64]))
        cases.append((value, modulus))
    for _ in range(80):
        modulus = rand(16) | 2
        cases.append((random.getrandbits(40), modulus))
    cases += [(0, 0), (3, 0)]
    for value, modulus in cases:
        if modulus == 0:
            emit(rows, 'modinv', h(value), h(modulus), '', 'ERR')
            continue
        if modulus == 1:
            emit(rows, 'modinv', h(value), h(modulus), '', 'NONE')
            continue
        reduced = value % modulus
        if gcd(reduced, modulus) != 1:
            emit(rows, 'modinv', h(value), h(modulus), '', 'NONE')
        else:
            emit(rows, 'modinv', h(value), h(modulus), '', h(pow(reduced, -1, modulus)))


def gen_bytes(rows):
    values = [0, 1, 2, 255, 256, 257, 65535, 65536, (1 << 63) - 1, 1 << 63, 1 << 64,
              (1 << 128) - 1, 1 << 128, (1 << 2047) - 1, 1 << 2048, 1 << 16383,
              (1 << 16384) - 1]
    values += [random.getrandbits(bits) for bits in [7, 8, 9, 15, 16, 17, 31, 32, 33]]
    for value in values:
        needed = 1 if value == 0 else (value.bit_length() + 7) // 8
        emit(rows, 'to_bytes', h(value), str(needed), 'be', h(value))
        emit(rows, 'to_bytes', h(value), '0', 'be', h(value))
        emit(rows, 'to_bytes', h(value), str(needed), 'le', value.to_bytes(needed, 'little').hex())
        if needed > 1:
            emit(rows, 'to_bytes', h(value), str(needed - 1), 'be', 'ERR')
            emit(rows, 'to_bytes', h(value), str(needed - 1), 'le', 'ERR')
        if needed + 1 <= 2048:
            emit(rows, 'to_bytes', h(value), str(needed + 1), 'be', value.to_bytes(needed + 1, 'big').hex())
        else:
            emit(rows, 'to_bytes', h(value), str(needed + 1), 'be', 'ERR')
        if needed + 7 <= 2048:
            emit(rows, 'to_bytes', h(value), str(needed + 7), 'le', value.to_bytes(needed + 7, 'little').hex())
        else:
            emit(rows, 'to_bytes', h(value), str(needed + 7), 'le', 'ERR')
        emit(rows, 'to_bytes', h(value), '2049', 'be', 'ERR')
    for value in values:
        needed = 1 if value == 0 else (value.bit_length() + 7) // 8
        for be in ('be', 'le'):
            data = value.to_bytes(needed, 'big' if be == 'be' else 'little').hex()
            emit(rows, 'from_bytes', data, be, '', h(value))
        if needed + 5 <= 2048:
            padded = '00' * 5 + value.to_bytes(needed, 'big').hex()
            emit(rows, 'from_bytes', padded, 'be', '', h(value))
    emit(rows, 'from_bytes', '', 'be', '', h(0))
    emit(rows, 'from_bytes', '', 'le', '', h(0))
    emit(rows, 'from_bytes', '00', 'be', '', h(0))
    emit(rows, 'from_bytes', '000000', 'be', '', h(0))
    emit(rows, 'from_bytes', 'ff' * 2048, 'be', '', h((1 << 16384) - 1))
    emit(rows, 'from_bytes', 'ff' * 2049, 'be', '', 'ERR')
    emit(rows, 'from_bytes', 'ff' * 2049, 'le', '', 'ERR')
    emit(rows, 'from_bytes', 'ff' * 2047, 'be', '', h((1 << 16376) - 1))


def gen_compare_bits(rows):
    values = [0, 1, 2, 3, 255, 256, (1 << 32) - 1, 1 << 32, (1 << 64) - 1, 1 << 64,
              (1 << 128) - 1, 1 << 128, (1 << 16384) - 1, (1 << 16384) - 2,
              1 << 16383, 1 << 16382]
    values += [random.getrandbits(bits) for bits in SIZES]
    for a in values:
        emit(rows, 'bitlen', h(a), '', '', str(a.bit_length()))
    for _ in range(250):
        a = values[random.randrange(len(values))]
        b = values[random.randrange(len(values))]
        emit(rows, 'compare', h(a), h(b), '', str((a > b) - (a < b)))
    for a in values:
        emit(rows, 'compare', h(a), h(a), '', '0')


def main():
    random.seed(20261210)
    rows = []
    gen_arith(rows)
    gen_shift(rows)
    gen_div_mod(rows)
    gen_modexp(rows)
    gen_modinv(rows)
    gen_bytes(rows)
    gen_compare_bits(rows)
    OUT.mkdir(parents=True, exist_ok=True)
    path = OUT / 'bigint_cases.tsv'
    header = '# op|in1|in2|in3|out1|out2 (hex fields; decimal only for shl/shr/to_bytes length)'
    path.write_text(header + '\n' + '\n'.join(rows) + '\n', encoding='ascii')
    print('bigint cases:', len(rows), '->', path)


if __name__ == '__main__':
    main()