#!/usr/bin/env python3
"""Generate the TLS/DTLS/QUIC differential vector corpus.

Every fixture under tests/resource/vectors/{tls,dtls,quic} is produced by this
script, so the expected values never come from the library under test:

* KDF/SHA/HMAC/PRF expectations use hashlib + hmac only.
* AEAD expectations use `cryptography` (AES-GCM, ChaCha20-Poly1305).
* RFC 8448 / RFC 9001 values are copied literally from the RFC text; the script
  re-derives them from the RFC inputs and fails loudly on any mismatch, so a
  transcription error cannot silently poison a fixture.

The C++ tests read the fixtures at run time and never invoke Python.

Requirements: Python 3.8+, `cryptography` (`python -m pip install --user cryptography`).
Usage: python tests/resource/vectors/generate_tls_vectors.py
"""

import base64
import hashlib
import hmac
import os
import struct
import sys

try:
    from cryptography.hazmat.primitives.ciphers.aead import AESGCM, ChaCha20Poly1305
except ImportError:  # pragma: no cover
    sys.exit("cryptography is required: python -m pip install --user cryptography")

HERE = os.path.dirname(os.path.abspath(__file__))
TLS_DIR = os.path.join(HERE, "tls")
DTLS_DIR = os.path.join(HERE, "dtls")
QUIC_DIR = os.path.join(HERE, "quic")
CERT_DIR = os.path.join(QUIC_DIR, "certs")

HASH_CONST = {"sha256": hashlib.sha256, "sha384": hashlib.sha384}
HASH_LEN = {"sha256": 32, "sha384": 48}
BLOCK_LEN = {"sha256": 64, "sha384": 128}

# RFC 8448 (Simple 1-RTT Handshake) and RFC 9001 (QUIC-TLS) literals.
RFC = {
'app_data': '000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f202122232425262728292a2b2c2d2e2f3031',
    'certificate': '0b0001b9000001b50001b0308201ac30820115a003020102020102300d06092a864886f70d01010b0500300e310c300a06035504031303727361301e170d3136303733303031323335395a170d3236303733303031323335395a300e310c300a0603550403130372736130819f300d06092a864886f70d010101050003818d0030818902818100b4bb498f8279303d980836399b36c6988c0c68de55e1bdb826d3901a2461eafd2de49a91d015abbc9a95137ace6c1af19eaa6af98c7ced43120998e187a80ee0ccb0524b1b018c3e0b63264d449a6d38e22a5fda430846748030530ef0461c8ca9d9efbfae8ea6d1d03e2bd193eff0ab9a8002c47428a6d35a8d88d79f7f1e3f0203010001a31a301830090603551d1304023000300b0603551d0f0404030205a0300d06092a864886f70d01010b05000381810085aad2a0e5b9276b908c65f73a7267170618a54c5f8a7b337d2df7a594365417f2eae8f8a58c8f8172f9319cf36b7fd6c55b80f21a03015156726096fd335e5e67f2dbf102702e608ccae6bec1fc63a42a99be5c3eb7107c3c54e9b9eb2bd5203b1c3b84e0a8b2f759409ba3eac9d91d402dcc0cc8f8961229ac9187b42b4de10000',
    'certificate_verify': '0f000084080400805a747c5d88fa9bd2e55ab085a61015b7211f824cd484145ab3ff52f1fda8477b0b7abc90db78e2d33a5c141a078653fa6bef780c5ea248eeaaa785c4f394cab6d30bbe8d4859ee511f602957b15411ac027671459e46445c9ea58c181e818e95b8c3fb0bf3278409d3be152a3da5043e063dda65cdf5aea20d53dfacd42f74f3',
    'chacha_hp': '25a282b9e82f06f21f488917a4fc8f1b73573685608597d0efcb076b0ab7a7a4',
    'chacha_iv': 'e0459b3474bdd0e44a41c144',
    'chacha_key': 'c6d98ff3441c3fe1b2182094f69caa2ed4b716b65488960a7a984979fb23e1c8',
    'chacha_secret': '9ac312a7f877468ebe69422748ad00a15443f18203a07d6060f688f30f21632b',
    'client_alert_record': '1703030013c9872760655666b74d7ff1153efd6db6d0b0e3',
    'client_ap_iv': '5b78923dee08579033e523d9',
    'client_ap_key': '17422dda596ed5d9acd890e3c63f5051',
    'client_ap_secret': '9e40646ce79a7f9dc05af8889bce6552875afa0b06df0087f792ebb7c17504a5',
    'client_app_record': '1703030043a23f7054b62c94d0affafe8228ba55cbefacea42f914aa66bcab3f2b9819a8a5b46b395bd54a9a20441e2b62974e1f5a6292a2977014bd1e3deae63aeebb21694915e4',
    'client_finished': '14000020a8ec436d677634ae525ac1fcebe11a039ec17694fac6e98527b642f2edd5ce61',
    'client_finished_key': 'b80ad01015fb2f0bd65ff7d4da5d6bf83f84821d1f87fdc7d3c75b5a7b42d9c4',
    'client_finished_record': '170303003575ec4dc238cce60b298044a71e219c56cc77b0517fe9b93c7a4bfc44d87f38f80338ac98fc46deb384bd1caeacab6867d726c40546',
    'client_hello': '010000c00303cb34ecb1e78163ba1c38c6dacb196a6dffa21a8d9912ec18a2ef6283024dece7000006130113031302010000910000000b0009000006736572766572ff01000100000a00140012001d0017001800190100010101020103010400230000003300260024001d002099381de560e4bd43d23d8e435a7dbafeb3c06e51c13cae4d5413691e529aaf2c002b0003020304000d0020001e040305030603020308040805080604010501060102010402050206020202002d00020101001c00024001',
    'client_hs_iv': '5bd3c71b836e0b76bb73265f',
    'client_hs_key': 'dbfaa693d1762c5b666af5d950258d01',
    'client_hs_secret': 'b3eddb126e067f35a780b3abf45e2d8f3b1a950738f52e9600746a0e27a55a21',
    'client_initial_hp': '9f50449e04a0e810283a1e9933adedd2',
    'client_initial_iv': 'fa044b2f42a3fd3b46fb255c',
    'client_initial_key': '1f369613dd76d5467730efcbe3b1a22d',
    'client_initial_secret': 'c00cf151ca5be075ed0ebfb5c80323c42d6b7db67881289af4008f1f6c357aea',
    'client_verify_data': 'a8ec436d677634ae525ac1fcebe11a039ec17694fac6e98527b642f2edd5ce61',
    'dcid': '8394c8f03e515708',
    'derived_early': '6f2615a108c702c5678f54fc9dbab69716c076189c48250cebeac3576c3611ba',
    'derived_master': '43de77e0c77713859a944db9db2590b53190a65b3ee2e4f12dd7a0bb7ce254b4',
    'early_secret': '33ad0a1c607ec03b09e6cd9893680ce210adf300aa1f2660e1b22e10f170f92a',
    'ecdhe': '8bd4054fb55b9d63fdfbacf9f04b9f0d35e6d63f537563efd46272900f89492d',
    'encrypted_extensions': '080000240022000a00140012001d00170018001901000101010201030104001c0002400100000000',
    'exporter_secret': 'fe22f881176eda18eb8f44529e6792c50c9a3f89452f68d8ae311b4309d3cf50',
    'handshake_secret': '1dc826e93606aa6fdc0aadc12f741b01046aa6b99f691ed221a9f0ca043fbeac',
    'hello_hash': '860c06edc07858ee8e78f0e7428c58edd6b43f2ca3e6e95f02ed063cf0e1cad8',
    'hp_mask': '437b9aec36',
    'hp_sample': 'd1b1c98dd7689fb8ec11d242b123dc9b',
    'initial_secret': '7db5df06e7a69e432496adedb00851923595221596ae2ae9fb8115c1e9ed0a44',
    'master_secret': '18df06843d13a08bf2a449844c5f8a478001bc4d4c627984d5a41da8d0402919',
    'nst_record': '17030300de3a6b8f90414a97d6959c3487680de5134a2b240e6cffac116e95d41d6af8f6b580dcf3d11d63c758db289a015940252f55713e061dc13e078891a38efbcf5753ad8ef170ad3c7353d16d9da773b9ca7f2b9fa1b6c0d4a3d03f75e09c30ba1e62972ac46f75f7b981be63439b2999ce13064615139891d5e4c5b406f16e3fc181a77ca475840025db2f0a77f81b5ab05b94c01346755f69232c86519d86cbeeac87aac347d143f9605d64f650db4d023e70e952ca49fe5137121c74bc2697687e248746d6df353005f3bce18696129c8153556b3b6c6779b37bf15985684f',
    'server_alert_record': '1703030013b58fd67166ebf599d24720cfbe7efa7a8864a9',
    'server_ap_iv': 'cf782b88dd83549aadf1e984',
    'server_ap_key': '9f02283b6c9c07efc26bb9f2ac92e356',
    'server_ap_secret': 'a11af9f05531f856ad47116b45a950328204b4f44bfb6b3a4b4f1f3fcb631643',
    'server_app_record': '17030300432e937e11ef4ac740e538ad36005fc4a46932fc3225d05f82aa1b36e30efaf97d90e6dffc602dcb501a59a8fcc49c4bf2e5f0a21c0047c2abf332540dd032e167c2955d',
    'server_finished': '140000209b9b141d906337fbd2cbdce71df4deda4ab42c309572cb7fffee5454b78f0718',
    'server_finished_hash': '9608102a0f1ccc6db6250b7b7e417b1a000eaada3daae4777a7686c9ff83df13',
    'server_finished_key': '008d3b66f816ea559f96b537e885c31fc068bf492c652f01f288a1d8cdc19fc8',
    'server_flight': '080000240022000a00140012001d00170018001901000101010201030104001c00024001000000000b0001b9000001b50001b0308201ac30820115a003020102020102300d06092a864886f70d01010b0500300e310c300a06035504031303727361301e170d3136303733303031323335395a170d3236303733303031323335395a300e310c300a0603550403130372736130819f300d06092a864886f70d010101050003818d0030818902818100b4bb498f8279303d980836399b36c6988c0c68de55e1bdb826d3901a2461eafd2de49a91d015abbc9a95137ace6c1af19eaa6af98c7ced43120998e187a80ee0ccb0524b1b018c3e0b63264d449a6d38e22a5fda430846748030530ef0461c8ca9d9efbfae8ea6d1d03e2bd193eff0ab9a8002c47428a6d35a8d88d79f7f1e3f0203010001a31a301830090603551d1304023000300b0603551d0f0404030205a0300d06092a864886f70d01010b05000381810085aad2a0e5b9276b908c65f73a7267170618a54c5f8a7b337d2df7a594365417f2eae8f8a58c8f8172f9319cf36b7fd6c55b80f21a03015156726096fd335e5e67f2dbf102702e608ccae6bec1fc63a42a99be5c3eb7107c3c54e9b9eb2bd5203b1c3b84e0a8b2f759409ba3eac9d91d402dcc0cc8f8961229ac9187b42b4de100000f000084080400805a747c5d88fa9bd2e55ab085a61015b7211f824cd484145ab3ff52f1fda8477b0b7abc90db78e2d33a5c141a078653fa6bef780c5ea248eeaaa785c4f394cab6d30bbe8d4859ee511f602957b15411ac027671459e46445c9ea58c181e818e95b8c3fb0bf3278409d3be152a3da5043e063dda65cdf5aea20d53dfacd42f74f3140000209b9b141d906337fbd2cbdce71df4deda4ab42c309572cb7fffee5454b78f0718',
    'server_flight_record': '17030302a2d1ff334a56f5bff6594a07cc87b580233f500f45e489e7f33af35edf7869fcf40aa40aa2b8ea73f848a7ca07612ef9f945cb960b4068905123ea78b111b429ba9191cd05d2a389280f526134aadc7fc78c4b729df828b5ecf7b13bd9aefb0e57f271585b8ea9bb355c7c79020716cfb9b1183ef3ab20e37d57a6b9d7477609aee6e122a4cf51427325250c7d0e509289444c9b3a648f1d71035d2ed65b0e3cdd0cbae8bf2d0b227812cbb360987255cc744110c453baa4fcd610928d809810e4b7ed1a8fd991f06aa6248204797e36a6a73b70a2559c09ead686945ba246ab66e5edd8044b4c6de3fcf2a89441ac66272fd8fb330ef8190579b3684596c960bd596eea520a56a8d650f563aad27409960dca63d3e688611ea5e22f4415cf9538d51a200c27034272968a264ed6540c84838d89f72c24461aad6d26f59ecaba9acbbb317b66d902f4f292a36ac1b639c637ce343117b659622245317b49eeda0c6258f100d7d961ffb138647e92ea330faeea6dfa31c7a84dc3bd7e1b7a6c7178af36879018e3f252107f243d243dc7339d5684c8b0378bf30244da8c87c843f5e56eb4c5e8280a2b48052cf93b16499a66db7cca71e4599426f7d461e66f99882bd89fc50800becca62d6c74116dbd2972fda1fa80f85df881edbe5a37668936b335583b599186dc5c6918a396fa48a181d6b6fa4f9d62d513afbb992f2b992f67f8afe67f76913fa388cb5630c8ca01e0c65d11c66a1e2ac4c85977b7c7a6999bbf10dc35ae69f5515614636c0b9b68c19ed2e31c0b3b66763038ebba42f3b38edc0399f3a9f23faa63978c317fc9fa66a73f60f0504de93b5b845e275592c12335ee340bbc4fddd502784016e4b3be7ef04dda49f4b440a30cb5d2af939828fd4ae3794e44f94df5a631ede42c1719bfdabf0253fe5175be898e750edc53370d2b',
    'server_hello': '020000560303a6af06a4121860dc5e6e60249cd34c95930c8ac5cb1434dac155772ed3e2692800130100002e00330024001d0020c9828876112095fe66762bdbf7c672e156d6cc253b833df1dd69b1b04e751f0f002b00020304',
    'server_hs_iv': '5d313eb2671276ee13000b30',
    'server_hs_key': '3fce516009c21727d0f2e4e86ee403bc',
    'server_hs_secret': 'b67b7d690cc16c4e75e54213cb2d37b4e9c912bcded9105d42befd59d391ad38',
    'server_initial_hp': 'c206b8d9b9f0f37644430b490eeaa314',
    'server_initial_iv': '0ac1493ca1905853b0bba03e',
    'server_initial_key': 'cf3a5331653c364c88f0f379b6067e37',
    'server_initial_secret': '3c199828fd139efd216c155ad844cc81fb82fa8d7446fa7d78be803acdda951b',
    'server_verify_data': '9b9b141d906337fbd2cbdce71df4deda4ab42c309572cb7fffee5454b78f0718',
}


def h(text):
    return bytes.fromhex(text)


def hx(data):
    return bytes(data).hex()


def sha(alg, data):
    return HASH_CONST[alg](data).digest()


def hmac_digest(alg, key, data):
    return hmac.new(bytes(key), bytes(data), HASH_CONST[alg]).digest()


def hkdf_extract(alg, salt, ikm):
    if not salt:
        salt = b"\x00" * HASH_LEN[alg]
    return hmac_digest(alg, salt, ikm)


def hkdf_expand(alg, prk, info, length):
    n = HASH_LEN[alg]
    if length > 255 * n:
        raise ValueError("HKDF output length exceeds 255 * HashLen")
    out = b""
    block = b""
    counter = 1
    while len(out) < length:
        block = hmac_digest(alg, prk, block + bytes(info) + bytes([counter]))
        out += block
        counter += 1
    return out[:length]


def expand_label(alg, secret, label, context, length):
    full = b"tls13 " + label
    info = struct.pack(">HB", length, len(full)) + full + bytes([len(context)]) + bytes(context)
    return hkdf_expand(alg, secret, info, length)


def derive_secret(alg, secret, label, transcript):
    return expand_label(alg, secret, label, sha(alg, transcript), HASH_LEN[alg])


def tls12_prf(alg, secret, label, seed, length):
    label_seed = bytes(label) + bytes(seed)
    a = hmac_digest(alg, secret, label_seed)
    out = b""
    while len(out) < length:
        out += hmac_digest(alg, secret, a + label_seed)
        a = hmac_digest(alg, secret, a)
    return out[:length]


def xor_nonce12(iv, sequence):
    nonce = bytearray(iv)
    for index in range(8):
        nonce[11 - index] ^= (sequence >> (8 * index)) & 0xFF
    return bytes(nonce)


def aead_seal(chacha, key, nonce, aad, plaintext):
    cipher = ChaCha20Poly1305(bytes(key)) if chacha else AESGCM(bytes(key))
    return cipher.encrypt(bytes(nonce), bytes(plaintext), bytes(aad))


def aead_open(chacha, key, nonce, aad, body):
    cipher = ChaCha20Poly1305(bytes(key)) if chacha else AESGCM(bytes(key))
    return cipher.decrypt(bytes(nonce), bytes(body), bytes(aad))


# suite -> (record version, aead family, key len, fixed iv bytes used by tls_crypto, tag len)
SUITES = {
    0x1301: ("tls13", "aes", 16, 12),
    0x1302: ("tls13", "aes", 32, 12),
    0x1303: ("tls13", "chacha", 32, 12),
    0xC02B: ("tls12", "aes", 16, 4),
    0xC02C: ("tls12", "aes", 32, 4),
    0xC02F: ("tls12", "aes", 16, 4),
    0xC030: ("tls12", "aes", 32, 4),
    0xCCA8: ("tls12", "chacha", 32, 12),
    0xCCA9: ("tls12", "chacha", 32, 12),
}


def pattern(length, seed):
    """xorshift64* byte stream; the C++ fixture loader expands the same spec."""
    state = seed & 0xFFFFFFFFFFFFFFFF
    if state == 0:
        state = 0x9E3779B97F4A7C15
    out = bytearray()
    for _ in range(length):
        state ^= (state >> 12) & 0xFFFFFFFFFFFFFFFF
        state ^= (state << 25) & 0xFFFFFFFFFFFFFFFF
        state ^= (state >> 27) & 0xFFFFFFFFFFFFFFFF
        state &= 0xFFFFFFFFFFFFFFFF
        out.append(((state * 0x2545F4914F6CDD1D) & 0xFFFFFFFFFFFFFFFF) >> 56)
    return bytes(out)


class VectorWriter:
    """Text fixture writer: `case <name>` blocks of `key = hex` lines."""

    def __init__(self, path, title):
        self.path = path
        self.lines = ["# " + title, "# generated by tests/resource/vectors/generate_tls_vectors.py"]

    def case(self, name, **fields):
        self.lines.append("")
        self.lines.append("case " + name)
        for key, value in fields.items():
            if value is None:
                continue
            if isinstance(value, int):
                value = format(value, "x")
            elif isinstance(value, (bytes, bytearray)):
                value = bytes(value).hex()
            self.lines.append("%s = %s" % (key, value))

    def pattern_field(self, length, seed):
        return "pattern:%d:%x" % (length, seed)

    def close(self):
        os.makedirs(os.path.dirname(self.path), exist_ok=True)
        with open(self.path, "w", encoding="utf-8", newline="\n") as handle:
            handle.write("\n".join(self.lines) + "\n")


# ---------------------------------------------------------------------------
# helpers shared by the area generators
# ---------------------------------------------------------------------------

SMALL_INLINE = 137


def blob(length, seed):
    """Inline hex for short inputs, a pattern spec for long ones."""
    if length <= SMALL_INLINE:
        return pattern(length, seed).hex()
    return "pattern:%d:%x" % (length, seed)


def gen_kdf():
    writer = VectorWriter(os.path.join(TLS_DIR, "kdf.txt"), "tls_crypto KDF differential vectors (hashlib/hmac)")
    lengths = [0, 1, 2, 55, 56, 63, 64, 65, 127, 128, 129, 135, 136, 137, 1024, 1 << 20]
    for alg in ("sha256", "sha384"):
        for index, length in enumerate(lengths):
            data = pattern(length, 0x51A0 + index)
            writer.case("hash_%s_%d" % (alg, length), kind="hash", hash=alg,
                        input=data.hex() if length <= SMALL_INLINE else "pattern:%d:%x" % (length, 0x51A0 + index),
                        expect=sha(alg, data).hex())
        for key_length in (0, 1, 16, 32, 63, 64, 65, 127, 128, 129, 1024):
            for data_length in (0, 1, 55, 56, 63, 64, 65, 127, 128, 129, 1024):
                key = pattern(key_length, 0x2200 + key_length)
                data = pattern(data_length, 0x3300 + data_length)
                writer.case("hmac_%s_%d_%d" % (alg, key_length, data_length), kind="hmac", hash=alg,
                            key=blob(key_length, 0x2200 + key_length), data=blob(data_length, 0x3300 + data_length),
                            expect=hmac_digest(alg, key, data).hex())
        for salt_length in (0, 1, 32, 64, 128):
            for ikm_length in (0, 1, 32, 64, 128):
                salt = pattern(salt_length, 0x4400 + salt_length)
                ikm = pattern(ikm_length, 0x5500 + ikm_length)
                writer.case("hkdf_extract_%s_%d_%d" % (alg, salt_length, ikm_length), kind="hkdf_extract", hash=alg,
                            salt=blob(salt_length, 0x4400 + salt_length), ikm=blob(ikm_length, 0x5500 + ikm_length),
                            expect=hkdf_extract(alg, salt, ikm).hex())
        n = HASH_LEN[alg]
        max_expand = 255 * n
        for info_length in (0, 1, 32, 128):
            for out_length in (0, 1, 15, 16, 17, 31, 32, 33, 48, max_expand, max_expand + 1):
                prk = pattern(n, 0x6600 + info_length)
                info = pattern(info_length, 0x7700 + out_length)
                fields = dict(kind="hkdf_expand", hash=alg, prk=prk.hex(), info=blob(info_length, 0x7700 + out_length),
                              length=out_length)
                if out_length > max_expand:
                    fields["expect_error"] = 1
                else:
                    fields["expect"] = hkdf_expand(alg, prk, info, out_length).hex()
                writer.case("hkdf_expand_%s_%d_%d" % (alg, info_length, out_length), **fields)
        for label in ("key", "iv", "finished", "derived", "c hs traffic", "s ap traffic", "ext binder", "res binder"):
            for context_length in (0, 1, 32, 48, 255):
                for out_length in (1, 12, 16, 32, 33, 48):
                    secret = pattern(n, 0x8800)
                    context = pattern(context_length, 0x9900 + context_length)
                    fields = dict(kind="expand_label", hash=alg, secret=secret.hex(), label=label.encode().hex(),
                                  context=blob(context_length, 0x9900 + context_length), length=out_length)
                    try:
                        fields["expect"] = expand_label(alg, secret, label.encode(), context, out_length).hex()
                    except ValueError:
                        fields["expect_error"] = 1
                    writer.case("expand_label_%s_%s_%d_%d"
                                % (alg, label.replace(" ", "_"), context_length, out_length), **fields)
        for label in ("c hs traffic", "s ap traffic", "finished"):
            for transcript_length in (0, 1, 32, 64, 1024):
                secret = pattern(n, 0xAA00)
                transcript = pattern(transcript_length, 0xBB00 + transcript_length)
                writer.case("derive_secret_%s_%s_%d" % (alg, label.replace(" ", "_"), transcript_length),
                            kind="derive_secret", hash=alg, secret=secret.hex(), label=label.encode().hex(),
                            transcript=blob(transcript_length, 0xBB00 + transcript_length),
                            expect=derive_secret(alg, secret, label.encode(), transcript).hex())
        for secret_length in (0, 1, 16, 48, 64, 128):
            for seed_length in (0, 1, 32, 64):
                for out_length in (0, 1, 48, 96, 4096):
                    secret = pattern(secret_length, 0xCC00 + secret_length)
                    seed = pattern(seed_length, 0xDD00 + seed_length)
                    writer.case("prf_%s_%d_%d_%d" % (alg, secret_length, seed_length, out_length), kind="prf",
                                hash=alg, secret=blob(secret_length, 0xCC00 + secret_length),
                                label=b"master secret".hex(), seed=blob(seed_length, 0xDD00 + seed_length),
                                length=out_length,
                                expect=tls12_prf(alg, secret, b"master secret", seed, out_length).hex())
    writer.close()
    return writer.path


def gen_rfc8448():
    writer = VectorWriter(os.path.join(TLS_DIR, "rfc8448.txt"), "RFC 8448 TLS 1.3 key schedule and record vectors")
    empty_hash = sha("sha256", b"")
    if empty_hash.hex() != "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855":
        raise SystemExit("RFC 8448 self-check: unexpected SHA-256 of the empty string")
    zeros32 = b"\x00" * 32

    # key schedule, re-derived from the RFC inputs and checked against the RFC output
    early = hkdf_extract("sha256", b"", zeros32)
    assert early.hex() == RFC["early_secret"], "early_secret mismatch"
    derived_early = expand_label("sha256", early, b"derived", empty_hash, 32)
    assert derived_early.hex() == RFC["derived_early"], "derived_early mismatch"
    handshake = hkdf_extract("sha256", derived_early, h(RFC["ecdhe"]))
    assert handshake.hex() == RFC["handshake_secret"], "handshake_secret mismatch"
    hello_hash = h(RFC["hello_hash"])
    server_finished_hash = h(RFC["server_finished_hash"])
    client_hs = expand_label("sha256", handshake, b"c hs traffic", hello_hash, 32)
    server_hs = expand_label("sha256", handshake, b"s hs traffic", hello_hash, 32)
    assert client_hs.hex() == RFC["client_hs_secret"], "c hs traffic mismatch"
    assert server_hs.hex() == RFC["server_hs_secret"], "s hs traffic mismatch"
    derived_master = expand_label("sha256", handshake, b"derived", empty_hash, 32)
    assert derived_master.hex() == RFC["derived_master"], "derived_master mismatch"
    master = hkdf_extract("sha256", derived_master, zeros32)
    assert master.hex() == RFC["master_secret"], "master_secret mismatch"
    client_ap = expand_label("sha256", master, b"c ap traffic", server_finished_hash, 32)
    server_ap = expand_label("sha256", master, b"s ap traffic", server_finished_hash, 32)
    exporter = expand_label("sha256", master, b"exp master", server_finished_hash, 32)
    assert client_ap.hex() == RFC["client_ap_secret"], "c ap traffic mismatch"
    assert server_ap.hex() == RFC["server_ap_secret"], "s ap traffic mismatch"
    assert exporter.hex() == RFC["exporter_secret"], "exp master mismatch"

    for name, secret, label, expected in (
            ("derived_early", early, b"derived", RFC["derived_early"]),
            ("derived_master", handshake, b"derived", RFC["derived_master"]),
            ("client_hs_traffic", handshake, b"c hs traffic", RFC["client_hs_secret"]),
            ("server_hs_traffic", handshake, b"s hs traffic", RFC["server_hs_secret"]),
            ("client_ap_traffic", master, b"c ap traffic", RFC["client_ap_secret"]),
            ("server_ap_traffic", master, b"s ap traffic", RFC["server_ap_secret"]),
            ("exporter_master", master, b"exp master", RFC["exporter_secret"])):
        context = server_finished_hash if b"ap traffic" in label or label == b"exp master" else (
            hello_hash if b"hs traffic" in label else empty_hash)
        writer.case("expand_label_" + name, kind="expand_label", hash="sha256", secret=secret.hex(),
                    label=label.hex(), context=context.hex(), length=32, expect=expected)
    for name, key_secret, key_expected, iv_expected in (
            ("server_hs", server_hs, RFC["server_hs_key"], RFC["server_hs_iv"]),
            ("client_hs", client_hs, RFC["client_hs_key"], RFC["client_hs_iv"]),
            ("server_ap", server_ap, RFC["server_ap_key"], RFC["server_ap_iv"]),
            ("client_ap", client_ap, RFC["client_ap_key"], RFC["client_ap_iv"])):
        assert expand_label("sha256", key_secret, b"key", b"", 16).hex() == key_expected, name + " key mismatch"
        assert expand_label("sha256", key_secret, b"iv", b"", 12).hex() == iv_expected, name + " iv mismatch"
        writer.case("traffic_key_" + name, kind="expand_label", hash="sha256", secret=key_secret.hex(),
                    label=b"key".hex(), context="", length=16, expect=key_expected)
        writer.case("traffic_iv_" + name, kind="expand_label", hash="sha256", secret=key_secret.hex(),
                    label=b"iv".hex(), context="", length=12, expect=iv_expected)
    pre_finished_transcript = (h(RFC["client_hello"]) + h(RFC["server_hello"]) +
                               h(RFC["encrypted_extensions"]) + h(RFC["certificate"]) +
                               h(RFC["certificate_verify"]))
    pre_finished_hash = sha("sha256", pre_finished_transcript)
    if sha("sha256", pre_finished_transcript + h(RFC["server_finished"])).hex() != RFC["server_finished_hash"]:
        raise SystemExit("RFC 8448 self-check: transcript hash through server Finished mismatch")
    for name, base, transcript, expected in (
            ("server", server_hs, pre_finished_hash, RFC["server_finished_key"]),
            ("client", client_hs, server_finished_hash, RFC["client_finished_key"])):
        assert expand_label("sha256", base, b"finished", b"", 32).hex() == expected, name + " finished key mismatch"
        writer.case("finished_key_" + name, kind="expand_label", hash="sha256", secret=base.hex(),
                    label=b"finished".hex(), context="", length=32, expect=expected)
        verify = hmac_digest("sha256", h(expected), transcript).hex()
        writer.case("finished_verify_" + name, kind="hmac", hash="sha256", key=expected,
                    data=transcript.hex(), expect=verify)
        if name == "server":
            assert verify == RFC["server_verify_data"], "server verify_data mismatch"
        else:
            assert verify == RFC["client_verify_data"], "client verify_data mismatch"
    for name, ikm, expected in (("early", zeros32, RFC["early_secret"]),
                                ("handshake", h(RFC["ecdhe"]), RFC["handshake_secret"]),
                                ("master", zeros32, RFC["master_secret"])):
        salt = b"" if name == "early" else (derived_early if name == "handshake" else derived_master)
        assert hkdf_extract("sha256", salt, ikm).hex() == expected
        writer.case("extract_" + name, kind="hkdf_extract", hash="sha256", salt=salt.hex(), ikm=ikm.hex(),
                    expect=expected)

    # record protection: the RFC records must decrypt with the RFC keys and re-encrypt byte for byte
    record_cases = (
        ("client_finished", "client_hs", 0, RFC["client_finished_record"], RFC["client_finished"],
         RFC["client_hs_key"], RFC["client_hs_iv"], 22),
        ("server_flight", "server_hs", 0, RFC["server_flight_record"], RFC["server_flight"],
         RFC["server_hs_key"], RFC["server_hs_iv"], 22),
        ("new_session_ticket", "server_ap", 0, RFC["nst_record"], None, RFC["server_ap_key"], RFC["server_ap_iv"], 22),
        ("client_application", "client_ap", 0, RFC["client_app_record"], RFC["app_data"],
         RFC["client_ap_key"], RFC["client_ap_iv"], 23),
        ("server_application", "server_ap", 1, RFC["server_app_record"], RFC["app_data"],
         RFC["server_ap_key"], RFC["server_ap_iv"], 23),
        ("client_alert", "client_ap", 1, RFC["client_alert_record"], "0100", RFC["client_ap_key"],
         RFC["client_ap_iv"], 21),
        ("server_alert", "server_ap", 2, RFC["server_alert_record"], "0100", RFC["server_ap_key"],
         RFC["server_ap_iv"], 21),
    )
    for name, level, sequence, record_hex, plaintext_hex, key, iv, inner in record_cases:
        payload = h(record_hex)[5:]
        plaintext = None if plaintext_hex != "" else None
        if inner == 22:
            # handshake records are read without their content type; aead_open returns plaintext+type+padding
            raw = aead_open(False, h(key), xor_nonce12(h(iv), sequence), b"\x17\x03\x03" + struct.pack(">H", len(payload)), payload)
            stripped = raw.rstrip(b"\x00")
            assert stripped[-1:] == b"\x16", name + " inner type mismatch"
            decrypted = stripped[:-1]
            if plaintext_hex is not None:
                assert decrypted.hex() == plaintext_hex, name + " plaintext mismatch"
            plaintext_hex = decrypted.hex()
        elif plaintext_hex is not None:
            raw = aead_open(False, h(key), xor_nonce12(h(iv), sequence),
                            b"\x17\x03\x03" + struct.pack(">H", len(payload)), payload)
            stripped = raw.rstrip(b"\x00")
            assert stripped[-1:] == bytes([inner]), name + " inner type mismatch"
            assert stripped[:-1].hex() == plaintext_hex, name + " plaintext mismatch"
        writer.case("record_open_" + name, kind="record_open", suite=0x1301, version=0x0304, key=key, iv=iv,
                    seq=sequence, outer=23, payload=payload.hex(), expect_ok=1, expect_plaintext=plaintext_hex,
                    expect_inner=inner)
        writer.case("record_seal_" + name, kind="record_seal", suite=0x1301, version=0x0304, key=key, iv=iv,
                    seq=sequence, type=inner, plaintext=plaintext_hex, record=payload.hex())
    writer.close()
    return writer.path


def tls_record_payload(suite, version, key, iv, sequence, content_type, plaintext, padding=0):
    """Reference TLS record protection, byte for byte."""
    family, aead, key_length, iv_length = SUITES[suite][1], SUITES[suite][1], SUITES[suite][2], SUITES[suite][3]
    aead = SUITES[suite][1]
    key_length = SUITES[suite][2]
    iv_length = SUITES[suite][3]
    if version == 0x0304:
        inner = bytes(plaintext) + bytes([content_type]) + b"\x00" * padding
        aad = bytes([0x17, 0x03, 0x03]) + struct.pack(">H", len(inner) + 16)
        nonce = xor_nonce12(iv, sequence)
        return aad, aead_seal(aead == "chacha", key, nonce, aad, inner)
    explicit = sequence.to_bytes(8, "big")
    if aead == "chacha":
        aad = explicit + bytes([content_type]) + b"\x03\x03" + struct.pack(">H", len(plaintext))
        nonce = xor_nonce12(iv, sequence)
        return aad, aead_seal(True, key, nonce, aad, plaintext)
    aad = explicit + bytes([content_type]) + b"\x03\x03" + struct.pack(">H", len(plaintext))
    nonce = bytes(iv) + explicit
    return aad, explicit + aead_seal(False, key, nonce, aad, plaintext)


def gen_record():
    writer = VectorWriter(os.path.join(TLS_DIR, "record.txt"), "TLS record layer differential vectors (AES-GCM/ChaCha20-Poly1305)")
    lengths = (0, 1, 15, 16, 17, 55, 56, 63, 64, 65, 127, 128, 129, 1024, 16384)
    for suite in sorted(SUITES):
        version = 0x0304 if SUITES[suite][0] == "tls13" else 0x0303
        key = pattern(SUITES[suite][2], 0x1100 + suite)
        iv = pattern(SUITES[suite][3], 0x2200 + suite)
        for index, length in enumerate(lengths):
            plaintext = pattern(length, 0x3300 + length)
            for sequence in (0, 3):
                if sequence and length not in (0, 1, 16, 128):
                    continue
                content_type = (22, 23)[index % 2]
                _, payload = tls_record_payload(suite, version, key, iv, sequence, content_type, plaintext)
                fields = dict(kind="record_seal", suite=suite, version=version, key=key.hex(), iv=iv.hex(),
                              seq=sequence, type=content_type, plaintext=plaintext.hex(), inner=content_type)
                if len(payload) <= 512:
                    fields["record"] = payload.hex()
                else:
                    fields["record_sha256"] = hashlib.sha256(payload).hexdigest()
                    fields["record_length"] = len(payload)
                writer.case("seal_%04x_s%d_l%d" % (suite, sequence, length), **fields)
                writer.case("open_%04x_s%d_l%d" % (suite, sequence, length), kind="record_open", suite=suite,
                            version=version, key=key.hex(), iv=iv.hex(), seq=sequence,
                            outer=23 if version == 0x0304 else content_type, type=content_type,
                            payload=payload.hex(), expect_ok=1, expect_plaintext=plaintext.hex(),
                            expect_inner=content_type)
    # TLS 1.3 inner plaintext parsing: padding and the inner content type
    suite = 0x1301
    key = pattern(16, 0x4400)
    iv = pattern(12, 0x4500)
    for padding in (0, 1, 2, 3, 31):
        for content_type in (20, 21, 22, 23, 255):
            plaintext = b"inner-type" if content_type != 20 else b""
            _, payload = tls_record_payload(suite, 0x0304, key, iv, 0, content_type, plaintext, padding)
            writer.case("inner_type_%d_pad_%d" % (content_type, padding), kind="record_open", suite=suite,
                        version=0x0304, key=key.hex(), iv=iv.hex(), seq=0, outer=23, payload=payload.hex(),
                        expect_ok=1, expect_plaintext=plaintext.hex(), expect_inner=content_type)
    empty_inner = aead_seal(False, key, xor_nonce12(iv, 0), bytes([0x17, 0x03, 0x03, 0x10]),
                            b"\x00" * 16)
    writer.case("all_zero_inner", kind="record_open", suite=suite, version=0x0304, key=key.hex(), iv=iv.hex(),
                seq=0, outer=23, payload=empty_inner.hex(), expect_ok=0, reason="no content type")
    # malformed records: truncated, tampered, wrong outer type
    plaintext = b"tamper-me"
    _, payload = tls_record_payload(suite, 0x0304, key, iv, 0, 23, plaintext)
    writer.case("truncated_empty", kind="record_open", suite=suite, version=0x0304, key=key.hex(), iv=iv.hex(),
                seq=0, outer=23, payload="", expect_ok=0, reason="empty")
    for cut in (1, 8, 15, 16):
        writer.case("truncated_%d" % cut, kind="record_open", suite=suite, version=0x0304, key=key.hex(),
                    iv=iv.hex(), seq=0, outer=23, payload=payload[:-cut].hex(), expect_ok=0, reason="truncated")
    for position in (0, 1, len(payload) // 2, len(payload) - 17, len(payload) - 1):
        mutated = bytearray(payload)
        mutated[position] ^= 0x01
        writer.case("tampered_%d" % position, kind="record_open", suite=suite, version=0x0304, key=key.hex(),
                    iv=iv.hex(), seq=0, outer=23, payload=bytes(mutated).hex(), expect_ok=0, reason="tag")
    writer.case("wrong_sequence", kind="record_open", suite=suite, version=0x0304, key=key.hex(), iv=iv.hex(),
                seq=1, outer=23, payload=payload.hex(), expect_ok=0, reason="sequence")
    writer.case("wrong_iv", kind="record_open", suite=suite, version=0x0304, key=key.hex(),
                iv=(bytes(iv[:11]) + bytes([iv[11] ^ 1])).hex(), seq=0, outer=23, payload=payload.hex(),
                expect_ok=0, reason="nonce")
    writer.case("wrong_key", kind="record_open", suite=suite, version=0x0304,
                key=(bytes(key[:15]) + bytes([key[15] ^ 1])).hex(), iv=iv.hex(), seq=0, outer=23,
                payload=payload.hex(), expect_ok=0, reason="key")
    # TLS 1.3 ignores the outer record type by design
    writer.case("outer_type_ignored", kind="record_open", suite=suite, version=0x0304, key=key.hex(), iv=iv.hex(),
                seq=0, outer=22, payload=payload.hex(), expect_ok=1, expect_plaintext=plaintext.hex(),
                expect_inner=23)
    # TLS 1.2 binds the outer type into the AAD
    for suite, iv_length in ((0xC02F, 4), (0xCCA8, 12)):
        key = pattern(16 if suite == 0xC02F else 32, 0x4600 + suite)
        iv = pattern(iv_length, 0x4700 + suite)
        _, payload = tls_record_payload(suite, 0x0303, key, iv, 0, 23, plaintext)
        writer.case("tls12_outer_type_%04x" % suite, kind="record_open", suite=suite, version=0x0303, key=key.hex(),
                    iv=iv.hex(), seq=0, outer=22, payload=payload.hex(), expect_ok=0, reason="outer type")
        writer.case("tls12_open_%04x" % suite, kind="record_open", suite=suite, version=0x0303, key=key.hex(),
                    iv=iv.hex(), seq=0, outer=23, payload=payload.hex(), expect_ok=1,
                    expect_plaintext=plaintext.hex(), expect_inner=23)
        explicit = bytearray(payload)
        explicit[0] ^= 0x80
        writer.case("tls12_explicit_nonce_%04x" % suite, kind="record_open", suite=suite, version=0x0303,
                    key=key.hex(), iv=iv.hex(), seq=0, outer=23, payload=bytes(explicit).hex(), expect_ok=0,
                    reason="explicit nonce")
    writer.close()
    return writer.path


def gen_extensions():
    writer = VectorWriter(os.path.join(TLS_DIR, "extensions.txt"), "tls_parse_extensions differential vectors")

    def encode(items):
        out = b""
        for ext_type, value in items:
            out += struct.pack(">HH", ext_type, len(value)) + value
        return out

    def emit(name, items=None, raw=None, expect_ok=True, count=None, reason=None):
        data = raw if raw is not None else encode(items)
        fields = dict(kind="extensions", input=data.hex(), expect_ok=1 if expect_ok else 0)
        if expect_ok:
            fields["count"] = count if count is not None else len(items)
            for index, (ext_type, value) in enumerate(items or []):
                fields["e%d" % index] = "%04x:%s" % (ext_type, value.hex())
        else:
            fields["reason"] = reason
        writer.case(name, **fields)

    emit("empty", items=[])
    emit("single_empty", items=[(0x0000, b"")])
    emit("single_255", items=[(0x002b, bytes(range(255)))])
    emit("server_name", items=[(0x0000, b"\x00\x0e\x00\x00\x0bgood.example")])
    emit("duplicate_pair", items=[(0x000a, b"\x00\x02\x00\x1d"), (0x000a, b"\x00\x02\x00\x1d")], expect_ok=False,
         reason="duplicate")
    emit("duplicate_triple", items=[(0x0001, b""), (0x0002, b""), (0x0001, b"")], expect_ok=False,
         reason="duplicate")
    emit("many_zero_length", items=[(index, b"") for index in range(1000)])
    emit("max_type", items=[(0xFFFF, b"\xaa\xbb")])
    emit("two_one_byte", items=[(0x000b, b"\x01"), (0x000c, b"\x02")])
    emit("truncated_header_1", raw=b"\x00", expect_ok=False, reason="truncated header")
    emit("truncated_header_2", raw=b"\x00\x00", expect_ok=False, reason="truncated header")
    emit("truncated_header_3", raw=b"\x00\x00\x00", expect_ok=False, reason="truncated header")
    emit("truncated_value", raw=struct.pack(">HH", 0x000a, 4) + b"\x00\x02", expect_ok=False, reason="length")
    emit("length_overflow", raw=struct.pack(">HH", 0x000a, 0xFFFF) + b"\x00" * 8, expect_ok=False, reason="length")
    emit("trailing_byte", raw=struct.pack(">HH", 0x000a, 0) + b"\x00", expect_ok=False, reason="trailing")
    emit("trailing_three", raw=struct.pack(">HH", 0x000a, 0) + b"\x00\x00\x00", expect_ok=False, reason="trailing")
    emit("zero_length_then_garbage", raw=struct.pack(">HH", 0x000a, 0) + struct.pack(">HH", 0x000b, 9), expect_ok=False,
         reason="length")

    # randomised differential corpus against the RFC 8446 4.2 rules
    for index in range(160):
        if index < 80:
            items = []
            offset = 0
            while offset < index % 12 + 1:
                items.append((0x0100 + offset, pattern(offset % 17, 0xEC00 + index + offset)))
                offset += 1
            raw = b"".join(struct.pack(">HH", ext_type, len(value)) + value for ext_type, value in items)
        else:
            raw = pattern(index % 40 + 1, 0xEE00 + index)
        parsed = []
        offset = 0
        accepted = True
        while offset < len(raw):
            if offset + 4 > len(raw):
                accepted = False
                break
            ext_type = struct.unpack(">H", raw[offset:offset + 2])[0]
            length = struct.unpack(">H", raw[offset + 2:offset + 4])[0]
            offset += 4
            if offset + length > len(raw):
                accepted = False
                break
            if any(existing[0] == ext_type for existing in parsed):
                accepted = False
                break
            parsed.append((ext_type, raw[offset:offset + length]))
            offset += length
        fields = dict(kind="extensions", input=raw.hex(), expect_ok=1 if accepted else 0)
        if accepted:
            fields["count"] = len(parsed)
            for position, (ext_type, value) in enumerate(parsed):
                fields["e%d" % position] = "%04x:%s" % (ext_type, value.hex())
        else:
            fields["reason"] = "random"
        writer.case("random_%03d" % index, **fields)
    writer.close()
    return writer.path


def gen_session():
    writer = VectorWriter(os.path.join(TLS_DIR, "session.txt"), "tls_session serialize/deserialize differential vectors")

    def body_bytes(fmt, version, suite, created, lifetime, sid, secret, ticket, ems, age_add, fingerprint):
        body = struct.pack(">BHHQI", fmt, version, suite, created, lifetime)
        body += bytes([len(sid)]) + sid
        body += struct.pack(">H", len(secret)) + secret
        body += struct.pack(">H", len(ticket)) + ticket
        if fmt >= 2:
            body += bytes([1 if ems else 0])
        if fmt >= 3:
            body += struct.pack(">I", age_add) + bytes([len(fingerprint)]) + fingerprint
        return body

    def sealed(body):
        return body + hashlib.sha256(body).digest()[:16]

    created = 1_700_000_000
    combinations = []
    for version, suite in ((0x0303, 0xC02F), (0x0304, 0x1301), (0x0304, 0x1303), (0x0303, 0xCCA8), (0x0304, 0x1302)):
        for sid_length in (0, 1, 32):
            for secret_length in (1, 16, 32, 48, 64):
                combinations.append((version, suite, sid_length, secret_length))
    index = 0
    for version, suite, sid_length, secret_length in combinations:
        if index % 3:
            index += 1
            continue
        index += 1
        sid = pattern(sid_length, 0x1212 + sid_length)
        secret = pattern(secret_length, 0x3434 + secret_length)
        ticket = pattern(24, 0x5656)
        ems = version == 0x0303
        age_add = 0xDEADBEEF if version == 0x0304 else 0
        fingerprint = pattern(32, 0x7878) if sid_length == 32 and version == 0x0304 else b""
        blob = sealed(body_bytes(3, version, suite, created + index, 3600, sid, secret, ticket, ems, age_add,
                                 fingerprint))
        writer.case("serialize_%03d" % index, kind="serialize", version=version, suite=suite, id=sid.hex(),
                    secret=secret.hex(), ticket=ticket.hex(), created=created + index, lifetime=3600,
                    ems=1 if ems else 0, age_add=age_add, fingerprint=fingerprint.hex(), serialized=blob.hex())
        writer.case("roundtrip_%03d" % index, kind="deserialize_accept", data=blob.hex(), version=version,
                    suite=suite, id=sid.hex(), secret=secret.hex(), ticket=ticket.hex(), created=created + index,
                    lifetime=3600, ems=1 if ems else 0, age_add=age_add, fingerprint=fingerprint.hex())
    # a large ticket stays out of the text fixture (a 64 KiB fixture is not worth the bytes);
    # the C++ test builds that case by itself.

    base = dict(version=0x0303, suite=0xC02F, created=created, lifetime=3600, sid=b"\x11" * 32,
                secret=b"\x22" * 48, ticket=b"\x33" * 16, ems=True, age_add=0, fingerprint=b"")
    for fmt in (1, 3):
        fields = dict(base)
        if fmt == 1:
            fields["ems"] = False
        if fmt == 3:
            fields["age_add"] = 0x11223344
            fields["fingerprint"] = b"\x44" * 32
        blob = sealed(body_bytes(fmt, fields["version"], fields["suite"], fields["created"], fields["lifetime"],
                                 fields["sid"], fields["secret"], fields["ticket"], fields["ems"],
                                 fields["age_add"], fields["fingerprint"]))
        writer.case("format_v%d" % fmt, kind="deserialize_accept", data=blob.hex(), fmt=fmt,
                    canonical=1 if fmt == 3 else 0, version=fields["version"],
                    suite=fields["suite"], id=fields["sid"].hex(), secret=fields["secret"].hex(),
                    ticket=fields["ticket"].hex(), created=fields["created"], lifetime=fields["lifetime"],
                    ems=1 if fields["ems"] else 0, age_add=fields["age_add"],
                    fingerprint=fields["fingerprint"].hex())
    # format 2 blobs are not accepted: tls_session::deserialize only understands formats 1 and 3
    writer.case("format_v2_rejected", kind="deserialize_reject",
                data=sealed(body_bytes(2, 0x0303, 0xC02F, created, 3600, b"\x11", b"\x22" * 48, b"", True, 0,
                                       b"")).hex(), reason="format 2")
    # ems byte 2 is surface-true
    blob = sealed(body_bytes(3, 0x0304, 0x1301, created, 60, b"\x01", b"\x02" * 32, b"", 2, 0, b""))
    writer.case("ems_byte_two", kind="deserialize_accept", data=blob.hex(), version=0x0304, suite=0x1301,
                id="01", secret=(b"\x02" * 32).hex(), ticket="", created=created, lifetime=60, ems=1, age_add=0,
                fingerprint="")

    good = body_bytes(3, 0x0303, 0xC02F, created, 3600, b"\x11" * 32, b"\x22" * 48, b"\x33" * 16, True, 0, b"")

    def reject(name, body, reason):
        writer.case(name, kind="deserialize_reject", data=sealed(body).hex(), reason=reason)

    reject("bad_format_zero", body_bytes(0, 0x0303, 0xC02F, created, 3600, b"", b"\x22" * 48, b"", False, 0, b""),
           "format 0")
    reject("bad_format_four", body_bytes(4, 0x0303, 0xC02F, created, 3600, b"", b"\x22" * 48, b"", False, 0, b""),
           "format 4")
    reject("bad_version", body_bytes(3, 0x0301, 0xC02F, created, 3600, b"", b"\x22" * 48, b"", False, 0, b""),
           "TLS 1.0 version")
    reject("bad_suite", body_bytes(3, 0x0303, 0x009C, created, 3600, b"", b"\x22" * 48, b"", False, 0, b""),
           "TLS_RSA_WITH_AES_128_GCM_SHA256 is not a native suite")
    reject("suite_version_mismatch",
           body_bytes(3, 0x0304, 0xC02F, created, 3600, b"", b"\x22" * 48, b"", False, 0, b""), "TLS 1.2 suite in 1.3")
    reject("lifetime_zero", body_bytes(3, 0x0303, 0xC02F, created, 0, b"", b"\x22" * 48, b"", False, 0, b""),
           "zero lifetime")
    reject("created_negative", body_bytes(3, 0x0303, 0xC02F, 0xFFFFFFFFFFFFFFFF, 3600, b"", b"\x22" * 48, b"",
                                          False, 0, b""), "created above int64")
    reject("id_too_long", body_bytes(3, 0x0303, 0xC02F, created, 3600, b"\x11" * 33, b"\x22" * 48, b"", False, 0,
                                     b""), "id length 33")
    reject("secret_empty", body_bytes(3, 0x0303, 0xC02F, created, 3600, b"", b"", b"", False, 0, b""), "empty secret")
    reject("secret_too_long", body_bytes(3, 0x0303, 0xC02F, created, 3600, b"", b"\x22" * 65, b"", False, 0, b""),
           "secret length 65")
    reject("fingerprint_short", body_bytes(3, 0x0303, 0xC02F, created, 3600, b"", b"\x22" * 48, b"", False, 0,
                                           b"\x55" * 31), "fingerprint length 31")
    reject("trailing_byte", good + b"\x00", "trailing byte")
    reject("trailing_bytes", good + b"\x00\x01\x02", "trailing bytes")

    # checksum failures: a single flipped byte anywhere must be rejected
    exact = sealed(good)
    for position in range(len(exact)):
        mutated = bytearray(exact)
        mutated[position] ^= 0x01
        writer.case("flip_%03d" % position, kind="deserialize_reject", data=bytes(mutated).hex(), reason="checksum")
    for length in range(0, len(exact)):
        writer.case("truncated_%03d" % length, kind="deserialize_reject", data=exact[:length].hex(),
                    reason="truncated")

    # create() bounds
    writer.case("create_ok", kind="create_accept", version=0x0304, suite=0x1301, id=(b"\x01" * 32).hex(),
                secret=(b"\x02" * 1).hex(), ticket="", created=created, lifetime=1, ems=0, age_add=0, fingerprint="")
    writer.case("create_ok_fingerprint", kind="create_accept", version=0x0304, suite=0x1302,
                id=(b"\x01" * 32).hex(), secret=(b"\x02" * 64).hex(), ticket=(b"\x03" * 16).hex(), created=created,
                lifetime=0xFFFFFFFF, ems=1, age_add=0xFFFFFFFF, fingerprint=(b"\x04" * 32).hex())
    for name, fields in (
            ("create_id_33", dict(id=(b"\x01" * 33).hex())),
            ("create_secret_empty", dict(secret="")),
            ("create_secret_65", dict(secret=(b"\x02" * 65).hex())),
            ("create_lifetime_zero", dict(lifetime=0)),
            ("create_lifetime_negative", dict(lifetime=-1)),
            ("create_lifetime_huge", dict(lifetime=0x100000000)),
            ("create_fingerprint_31", dict(fingerprint=(b"\x04" * 31).hex())),
            ("create_fingerprint_33", dict(fingerprint=(b"\x04" * 33).hex())),
            ("create_unknown_suite", dict(suite=0x0000)),
            ("create_version_mismatch", dict(version=0x0304, suite=0xC02F)),
            ("create_bad_version", dict(version=0x0303, suite=0x1301))):
        merged = dict(version=0x0304, suite=0x1301, id=(b"\x01" * 32).hex(), secret=(b"\x02" * 32).hex(),
                      ticket=(b"\x03" * 16).hex(), created=created, lifetime=3600, ems=0, age_add=0, fingerprint="")
        merged.update(fields)
        writer.case(name, kind="create_reject", **merged)
    writer.close()
    return writer.path


DTLS_AAD_VERSION = 0xFEFD


def dtls_key_material(suite, seed):
    version, family, key_length, iv_length = SUITES[suite]
    return pattern(key_length, seed + 1), pattern(iv_length, seed + 2)


def dtls_seal(suite, epoch, sequence, content_type, plaintext, key, iv):
    header = struct.pack(">BHH", content_type, DTLS_AAD_VERSION, epoch) + sequence.to_bytes(6, "big")
    if epoch == 0:
        header += struct.pack(">H", len(plaintext))
        return header + plaintext
    explicit = struct.pack(">H", epoch) + sequence.to_bytes(6, "big")
    nonce = bytes(iv) + explicit
    aad = struct.pack(">H", epoch) + sequence.to_bytes(6, "big") + bytes([content_type]) + struct.pack(">HH",
                                                                                                       DTLS_AAD_VERSION,
                                                                                                       len(plaintext))
    body = aead_seal(False, key, nonce, aad, plaintext)
    header += struct.pack(">H", len(explicit) + len(body))
    return header + explicit + body


def gen_dtls_record():
    writer = VectorWriter(os.path.join(DTLS_DIR, "record.txt"), "DTLS 1.2 record layer differential vectors")
    for name, raw in (
            ("header_zero", b""),
            ("header_short_12", b"\x16\xfe\xfd\x00\x00" + b"\x00" * 7),
            ("header_full_zero", b"\x00" * 13),
            ("header_handshake", struct.pack(">BHH", 22, 0xFEFD, 0) + (1).to_bytes(6, "big") + struct.pack(">H", 5)),
            ("header_max_seq", struct.pack(">BHH", 23, 0xFEFD, 0xFFFF) + (0xFFFFFFFFFFFF).to_bytes(6, "big") +
             struct.pack(">H", 0xFFFF)),
            ("header_bad_version", struct.pack(">BHH", 22, 0x0303, 1) + (7).to_bytes(6, "big") + struct.pack(">H", 0)),
            ("header_unknown_type", struct.pack(">BHH", 0xFE, 0xFEFD, 2) + (9).to_bytes(6, "big") +
             struct.pack(">H", 1) + b"\xaa")):
        if len(raw) < 13:
            writer.case(name, kind="header", record=raw.hex(), expect_ok=0)
            continue
        writer.case(name, kind="header", record=raw.hex(), expect_ok=1, type=raw[0],
                    version=struct.unpack(">H", raw[1:3])[0], epoch=struct.unpack(">H", raw[3:5])[0],
                    seq=int.from_bytes(raw[5:11], "big"), length=struct.unpack(">H", raw[11:13])[0])
    for index in range(32):
        sequence = [0, 1, 0xFFFFFFFF, 0xFFFFFFFFFF, 0xFFFFFFFFFFFF][index % 5]
        epoch = [0, 1, 0xFFFF][index % 3]
        fields = dict(kind="build_header", type=[20, 21, 22, 23][index % 4], version=DTLS_AAD_VERSION, epoch=epoch,
                      seq=sequence, length=[0, 1, 0xFFFF][index % 3])
        expected = struct.pack(">BHH", fields["type"], DTLS_AAD_VERSION, epoch) + sequence.to_bytes(6, "big") + \
                   struct.pack(">H", fields["length"])
        fields["expect"] = expected.hex()
        writer.case("build_%02d" % index, **fields)

    for suite in (0xC02B, 0xC02C, 0xC02F, 0xC030):
        for index, length in enumerate((0, 1, 15, 16, 63, 127, 128, 1024)):
            key, iv = dtls_key_material(suite, 0x100 * (suite & 0xFF) + index)
            plaintext = pattern(length, 0x9000 + length)
            for epoch, sequence in ((0, 0), (1, 0), (1, 1), (2, 0xFFFFFFFFFF)):
                record = dtls_seal(suite, epoch, sequence, 23 if index % 2 else 22, plaintext, key, iv)
                name = "seal_%04x_e%d_s%d_l%d" % (suite, epoch, sequence & 0xFF, length)
                if sequence <= 1:
                    fields = dict(kind="seal", suite=suite, epoch=epoch, seq=sequence,
                                  type=23 if index % 2 else 22, key=key.hex(), iv=iv.hex(),
                                  plaintext=plaintext.hex())
                    if len(record) <= 512:
                        fields["record"] = record.hex()
                    else:
                        fields["record_sha256"] = hashlib.sha256(record).hexdigest()
                        fields["record_length"] = len(record)
                    writer.case(name, **fields)
                header = record[:13]
                body = record[13:]
                writer.case("open_" + name, kind="open", suite=suite, epoch=epoch, key=key.hex(), iv=iv.hex(),
                            header=header.hex(), record=body.hex(), expect_ok=1, expect_type=23 if index % 2 else 22,
                            expect_plaintext=plaintext.hex())
                if epoch != 0 and len(record) > 32:
                    tampered = bytearray(record)
                    tampered[-1] ^= 0x01
                    writer.case("open_tampered_" + name, kind="open", suite=suite, epoch=epoch, key=key.hex(),
                                iv=iv.hex(), header=header.hex(), record=bytes(tampered[13:]).hex(), expect_ok=0,
                                reason="tag")
                    writer.case("open_wrong_epoch_" + name, kind="open", suite=suite, epoch=epoch ^ 1, key=key.hex(),
                                iv=iv.hex(), header=header.hex(), record=body.hex(), expect_ok=0, reason="epoch")
                    wrong_length = bytearray(record)
                    wrong_length[11:13] = struct.pack(">H", len(body) - 1)
                    writer.case("open_short_length_" + name, kind="open", suite=suite, epoch=epoch, key=key.hex(),
                                iv=iv.hex(), header=bytes(wrong_length[:13]).hex(), record=body.hex(),
                                expect_ok=0, reason="length")
                if len(body) > 0:
                    writer.case("open_truncated_" + name, kind="open", suite=suite, epoch=epoch, key=key.hex(),
                                iv=iv.hex(), header=header.hex(), record=body[:len(body) - 1].hex(),
                                expect_ok=0, reason="truncated")
    # malformed sealed records: key length / iv length mismatches are rejected instead of crashing
    key16, iv4 = dtls_key_material(0xC02B, 0x2000)
    plaintext = b"dtls hardening"
    record = dtls_seal(0xC02B, 1, 5, 23, plaintext, key16, iv4)
    for name, key_hex, iv_hex, reason in (
            ("wrong_key_length", (key16 + b"\x00").hex(), iv4.hex(), "key length"),
            ("short_key_length", key16[:-1].hex(), iv4.hex(), "key length"),
            ("wrong_iv_length", key16.hex(), (iv4 + b"\x00").hex(), "iv length"),
            ("empty_iv", key16.hex(), "", "iv length")):
        writer.case("open_" + name, kind="open", suite=0xC02B, epoch=1, key=key_hex, iv=iv_hex,
                    header=record[:13].hex(), record=record[13:].hex(), expect_ok=0, reason=reason)
    writer.close()
    return writer.path


class ReplayWindow:
    """Reference model of the RFC 6347 4.1.2.6 sliding window (256 entries)."""

    WINDOW = 256
    MASK = (1 << 64) - 1

    def __init__(self):
        self.initialized = False
        self.highest = 0
        self.bitmap = 0

    def _is_ahead(self, sequence):
        if not self.initialized:
            return True
        difference = (sequence - self.highest) & self.MASK
        return difference != 0 and difference < (1 << 63)

    def is_fresh(self, sequence):
        if not self.initialized or self._is_ahead(sequence):
            return True
        distance = (self.highest - sequence) & self.MASK
        if distance >= self.WINDOW:
            return False
        return (self.bitmap & (1 << distance)) == 0

    def mark(self, sequence):
        if not self.initialized:
            self.initialized = True
            self.highest = sequence
            self.bitmap = 1
            return
        if self._is_ahead(sequence):
            shift = (sequence - self.highest) & self.MASK
            self.bitmap = 1 if shift >= self.WINDOW else (((self.bitmap << shift) | 1) & ((1 << self.WINDOW) - 1))
            self.highest = sequence
            return
        distance = (self.highest - sequence) & self.MASK
        if distance < self.WINDOW:
            self.bitmap |= 1 << distance

    def accepts(self, sequence):
        if not self.is_fresh(sequence):
            return False
        self.mark(sequence)
        return True


class Reassembler:
    """Reference model of dtls_handshake_reassembler."""

    def __init__(self):
        self.entries = {}
        self.next_sequence = 0

    def feed(self, message):
        if len(message) < 12:
            return "invalid"
        message_type = message[0]
        length = int.from_bytes(message[1:4], "big")
        sequence = int.from_bytes(message[4:6], "big")
        offset = int.from_bytes(message[6:9], "big")
        fragment_length = int.from_bytes(message[9:12], "big")
        if message_type == 0 or message_type > 24 or length > 65535:
            return "invalid"
        if offset + fragment_length > length or len(message) != 12 + fragment_length:
            return "invalid"
        if sequence < self.next_sequence:
            return "duplicate"
        entry = self.entries.get(sequence)
        if entry is None:
            entry = {"type": message_type, "length": length, "body": bytearray(length), "coverage": bytearray(length),
                     "received": 0}
            self.entries[sequence] = entry
        elif entry["type"] != message_type or entry["length"] != length:
            return "invalid"
        for index in range(fragment_length):
            position = offset + index
            if entry["coverage"][position]:
                continue
            entry["coverage"][position] = 1
            entry["body"][position] = message[12 + index]
            entry["received"] += 1
        return "accepted"

    def next(self):
        for sequence in sorted(self.entries):
            entry = self.entries[sequence]
            if sequence != self.next_sequence or entry["received"] != entry["length"]:
                continue
            del self.entries[sequence]
            self.next_sequence += 1
            return "%d:%d:%s" % (entry["type"], sequence, bytes(entry["body"]).hex())
        return "none"


def handshake_fragment(message_type, sequence, body, offset=None, length=None, declared_length=None):
    if offset is None:
        offset = 0
    if length is None:
        length = len(body) - offset
    total = len(body) if declared_length is None else declared_length
    return (bytes([message_type]) + total.to_bytes(3, "big") + sequence.to_bytes(2, "big") +
            offset.to_bytes(3, "big") + length.to_bytes(3, "big") + body[offset:offset + length])


def gen_dtls_extra():
    """Replay-window and reassembly traces appended to dtls/record.txt."""
    writer = VectorWriter(os.path.join(DTLS_DIR, "traces.txt"), "DTLS replay window and reassembly traces")
    scenarios = [
        [("m", 0), ("f", 0), ("a", 0), ("a", 0), ("f", 1), ("a", 1), ("a", 2), ("f", 2), ("a", 2)],
        [("a", 5), ("a", 3), ("a", 4), ("a", 7), ("a", 6), ("a", 1), ("f", 2), ("a", 2)],
        [("a", 0), ("a", 100), ("a", 37), ("a", 99), ("a", 36), ("f", 35), ("a", 35)],
        [("a", 63), ("a", 0), ("f", 0), ("a", 62), ("a", 64), ("a", 65), ("a", 1), ("a", 128), ("a", 64)]
        + [],
        [("a", 1), ("r",), ("f", 0), ("a", 0), ("a", 1), ("a", 1)],
        [("a", 0xFFFFFFFFFFFF), ("f", 0), ("a", 0xFFFFFFFFFFFF), ("a", 0xFFFFFFFFFFFF - 63),
         ("a", 0xFFFFFFFFFFFF - 64), ("a", 5)],
        [("a", 0), ("a", 1), ("a", 2), ("a", 3), ("a", 4), ("a", 5), ("a", 6), ("a", 7), ("a", 8), ("a", 9),
         ("a", 0), ("a", 9), ("a", 5)],
        [("m", 10), ("f", 9), ("f", 10), ("f", 11), ("a", 11), ("f", 9), ("a", 9), ("a", 10)],
        [("a", 0), ("a", 64), ("a", 63), ("a", 62), ("a", 1), ("a", 32), ("a", 33)],
        [("a", 3), ("a", 2), ("a", 1), ("a", 0), ("a", 0), ("a", 4), ("a", 5)],
    ]
    for index, ops in enumerate(scenarios):
        window = ReplayWindow()
        results = []
        for op in ops:
            if op[0] == "a":
                results.append("1" if window.accepts(op[1]) else "0")
            elif op[0] == "f":
                results.append("1" if window.is_fresh(op[1]) else "0")
            elif op[0] == "m":
                window.mark(op[1])
                results.append("-")
            else:
                window = ReplayWindow()
                results.append("-")
        fields = dict(kind="replay_trace", steps=len(ops))
        for position, op in enumerate(ops):
            fields["op%d" % position] = op[0] if op[0] == "r" else "%s:%x" % (op[0], op[1])
            fields["exp%d" % position] = results[position]
        writer.case("replay_%02d" % index, **fields)

    def trace(name, fragments):
        model = Reassembler()
        fields = dict(kind="reassemble_trace", steps=len(fragments))
        for position, fragment in enumerate(fragments):
            fields["frag%d" % position] = bytes(fragment).hex()
            fields["feed%d" % position] = model.feed(bytes(fragment))
            fields["out%d" % position] = model.next()
        writer.case(name, **fields)

    client_hello = bytes.fromhex("0100000c") + b"clienthello!"
    trace("single_message", [handshake_fragment(1, 0, client_hello)])
    trace("two_fragments", [handshake_fragment(1, 0, client_hello, 0, 8),
                            handshake_fragment(1, 0, client_hello, 8, len(client_hello) - 8)])
    trace("three_fragments_out_of_order", [handshake_fragment(1, 0, client_hello, 8, 8),
                                           handshake_fragment(1, 0, client_hello, 0, 8),
                                           handshake_fragment(1, 0, client_hello, 16, len(client_hello) - 16)])
    trace("overlapping_fragments", [handshake_fragment(1, 0, client_hello, 0, 10),
                                    handshake_fragment(1, 0, client_hello, 6, 10),
                                    handshake_fragment(1, 0, client_hello, 15, len(client_hello) - 15)])
    trace("duplicate_fragment", [handshake_fragment(1, 0, client_hello, 0, 8),
                                 handshake_fragment(1, 0, client_hello, 0, 8),
                                 handshake_fragment(1, 0, client_hello, 8, len(client_hello) - 8)])
    trace("zero_length_message", [handshake_fragment(1, 0, b"")])
    trace("interleaved_sequences", [handshake_fragment(2, 1, b"serverhello"),
                                    handshake_fragment(1, 0, b"clienthello"),
                                    handshake_fragment(3, 2, b"finished!")])
    trace("sequence_gap", [handshake_fragment(2, 1, b"second"), handshake_fragment(1, 0, b"first"),
                           handshake_fragment(3, 2, b"third")])
    trace("malformed", [handshake_fragment(1, 0, b"abcdefgh", 0, 4, declared_length=3),
                        handshake_fragment(1, 0, b"abcdefgh", 0, 4)[:-1],
                        handshake_fragment(0, 0, b"abcdefgh"),
                        handshake_fragment(25, 0, b"abcdefgh"),
                        handshake_fragment(1, 0, b"abcdefgh", 6, 6, declared_length=8)])
    writer.close()
    return writer.path


QUIC_INITIAL_SALT = bytes.fromhex("38762cf7f55934b34d179ae6a4c80cadccbb7f0a")


def quic_initial_keys(dcid):
    initial_secret = hkdf_extract("sha256", QUIC_INITIAL_SALT, dcid)
    client_secret = expand_label("sha256", initial_secret, b"client in", b"", 32)
    server_secret = expand_label("sha256", initial_secret, b"server in", b"", 32)

    def keys(secret):
        return (expand_label("sha256", secret, b"quic key", b"", 16),
                expand_label("sha256", secret, b"quic iv", b"", 12),
                expand_label("sha256", secret, b"quic hp", b"", 16))

    return initial_secret, client_secret, server_secret, keys(client_secret), keys(server_secret)


def gen_quic():
    writer = VectorWriter(os.path.join(QUIC_DIR, "tls13.txt"), "QUIC-TLS (RFC 9001) and TLS 1.3 key schedule vectors")
    # RFC 9001 A.1
    initial_secret, client_secret, server_secret, client_keys, server_keys = quic_initial_keys(h(RFC["dcid"]))
    assert initial_secret.hex() == RFC["initial_secret"], "initial_secret mismatch"
    assert client_secret.hex() == RFC["client_initial_secret"], "client_initial_secret mismatch"
    assert server_secret.hex() == RFC["server_initial_secret"], "server_initial_secret mismatch"
    assert client_keys[0].hex() == RFC["client_initial_key"], "client key mismatch"
    assert client_keys[1].hex() == RFC["client_initial_iv"], "client iv mismatch"
    assert client_keys[2].hex() == RFC["client_initial_hp"], "client hp mismatch"
    assert server_keys[0].hex() == RFC["server_initial_key"], "server key mismatch"
    assert server_keys[1].hex() == RFC["server_initial_iv"], "server iv mismatch"
    assert server_keys[2].hex() == RFC["server_initial_hp"], "server hp mismatch"

    writer.case("rfc9001_initial_keys", kind="initial_keys", dcid=RFC["dcid"], initial_secret=initial_secret.hex(),
                client_secret=client_secret.hex(), server_secret=server_secret.hex(),
                client_key=RFC["client_initial_key"], client_iv=RFC["client_initial_iv"],
                client_hp=RFC["client_initial_hp"], server_key=RFC["server_initial_key"],
                server_iv=RFC["server_initial_iv"], server_hp=RFC["server_initial_hp"])
    for index, dcid_length in enumerate((0, 1, 8, 20)):
        dcid = pattern(dcid_length, 0x6000 + index)
        secret, csecret, ssecret, ckeys, skeys = quic_initial_keys(dcid)
        writer.case("initial_keys_%d" % dcid_length, kind="initial_keys", dcid=dcid.hex(),
                    initial_secret=secret.hex(), client_secret=csecret.hex(), server_secret=ssecret.hex(),
                    client_key=ckeys[0].hex(), client_iv=ckeys[1].hex(), client_hp=ckeys[2].hex(),
                    server_key=skeys[0].hex(), server_iv=skeys[1].hex(), server_hp=skeys[2].hex())
    # RFC 9001 A.5 label handling (ChaCha20 keys are 32 bytes)
    for name, label, expected in (("key", b"quic key", RFC["chacha_key"]), ("iv", b"quic iv", RFC["chacha_iv"]),
                                  ("hp", b"quic hp", RFC["chacha_hp"])):
        length = len(h(expected))
        assert expand_label("sha256", h(RFC["chacha_secret"]), label, b"", length).hex() == expected, \
            "A.5 " + name + " mismatch"
        writer.case("a5_" + name, kind="expand_label", secret=RFC["chacha_secret"], label=label.hex(), context="",
                    length=length, expect=expected)
    # HKDF-Expand-Label differential corpus
    for index, (label, context_length, out_length) in enumerate([
            (b"quic key", 0, 16), (b"quic iv", 0, 12), (b"quic hp", 0, 16), (b"client in", 0, 32),
            (b"server in", 0, 32), (b"quic key", 32, 16), (b"quic iv", 1, 12), (b"quic hp", 32, 16),
            (b"client in", 1, 32), (b"quic key", 0, 1), (b"quic key", 0, 48), (b"derived", 32, 32),
            (b"c hs traffic", 32, 32), (b"finished", 0, 32)]):
        secret = pattern(32, 0x7000 + index)
        context = pattern(context_length, 0x7100 + index)
        writer.case("expand_label_%02d" % index, kind="expand_label", secret=secret.hex(), label=label.hex(),
                    context=context.hex(), length=out_length,
                    expect=expand_label("sha256", secret, label, context, out_length).hex())
    for index in range(16):
        secret = pattern(32, 0x7200 + index)
        key = expand_label("sha256", secret, b"quic key", b"", 16)
        iv = expand_label("sha256", secret, b"quic iv", b"", 12)
        hp = expand_label("sha256", secret, b"quic hp", b"", 16)
        writer.case("packet_keys_%02d" % index, kind="packet_keys", secret=secret.hex(), key=key.hex(), iv=iv.hex(),
                    hp=hp.hex())
    # RFC 9001 A.2 header protection
    writer.case("rfc9001_hp_mask", kind="hp_mask", hp_key=RFC["client_initial_hp"], sample=RFC["hp_sample"],
                mask=RFC["hp_mask"])
    for index in range(16):
        hp_key = pattern(16, 0x7300 + index)
        sample = pattern(16, 0x7400 + index)
        from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
        encryptor = Cipher(algorithms.AES(hp_key), modes.ECB()).encryptor()
        mask = encryptor.update(sample) + encryptor.finalize()
        writer.case("hp_mask_%02d" % index, kind="hp_mask", hp_key=hp_key.hex(), sample=sample.hex(),
                    mask=mask[:5].hex())
    for index in range(16):
        iv = pattern(12, 0x7500 + index)
        packet_number = [0, 1, 2, 0xFF, 0x100, 0xFFFFFFFF, 0x123456789A][index % 7]
        nonce = xor_nonce12(iv, packet_number)
        writer.case("nonce_%02d" % index, kind="nonce", iv=iv.hex(), pn=packet_number, nonce=nonce.hex())
    # RFC 8448 key schedule through the QUIC helper
    writer.case("rfc8448_key_schedule", kind="key_schedule", shared_secret=RFC["ecdhe"],
                hello_hash=RFC["hello_hash"], server_finished_hash=RFC["server_finished_hash"],
                early_secret=RFC["early_secret"], handshake_secret=RFC["handshake_secret"],
                master_secret=RFC["master_secret"], client_hs_secret=RFC["client_hs_secret"],
                server_hs_secret=RFC["server_hs_secret"], client_ap_secret=RFC["client_ap_secret"],
                server_ap_secret=RFC["server_ap_secret"], exporter_secret=RFC["exporter_secret"])
    for index in range(2):
        shared = pattern(32, 0x7600 + index)
        hello_hash = sha("sha256", pattern(64, 0x7700 + index))
        finished_hash = sha("sha256", pattern(96, 0x7800 + index))
        early = hkdf_extract("sha256", b"", b"\x00" * 32)
        derived = expand_label("sha256", early, b"derived", sha("sha256", b""), 32)
        handshake = hkdf_extract("sha256", derived, shared)
        derived_master = expand_label("sha256", handshake, b"derived", sha("sha256", b""), 32)
        master = hkdf_extract("sha256", derived_master, b"\x00" * 32)
        writer.case("key_schedule_%02d" % index, kind="key_schedule", shared_secret=shared.hex(),
                    hello_hash=hello_hash.hex(), server_finished_hash=finished_hash.hex(),
                    early_secret=early.hex(), handshake_secret=handshake.hex(), master_secret=master.hex(),
                    client_hs_secret=expand_label("sha256", handshake, b"c hs traffic", hello_hash, 32).hex(),
                    server_hs_secret=expand_label("sha256", handshake, b"s hs traffic", hello_hash, 32).hex(),
                    client_ap_secret=expand_label("sha256", master, b"c ap traffic", finished_hash, 32).hex(),
                    server_ap_secret=expand_label("sha256", master, b"s ap traffic", finished_hash, 32).hex(),
                    exporter_secret=expand_label("sha256", master, b"exp master", finished_hash, 32).hex())
    pre_finished = sha("sha256", h(RFC["client_hello"]) + h(RFC["server_hello"]) + h(RFC["encrypted_extensions"]) +
                       h(RFC["certificate"]) + h(RFC["certificate_verify"]))
    assert hmac_digest("sha256", h(RFC["server_finished_key"]), pre_finished).hex() == RFC["server_verify_data"]
    writer.case("rfc8448_finished", kind="finished", base_secret=RFC["server_hs_secret"],
                transcript_hash=pre_finished.hex(), expect=RFC["server_verify_data"])
    for index in range(8):
        base = pattern(32, 0x7900 + index)
        transcript = sha("sha256", pattern(48, 0x7A00 + index))
        finished_key = expand_label("sha256", base, b"finished", b"", 32)
        writer.case("finished_%02d" % index, kind="finished", base_secret=base.hex(), transcript_hash=transcript.hex(),
                    expect=hmac_digest("sha256", finished_key, transcript).hex())
    writer.close()
    return writer.path


def gen_certs():
    from cryptography import x509
    from cryptography.x509.oid import NameOID, ExtendedKeyUsageOID
    from cryptography.hazmat.primitives import hashes, serialization
    from cryptography.hazmat.primitives.asymmetric import ec
    import datetime

    os.makedirs(CERT_DIR, exist_ok=True)
    now = datetime.datetime(2024, 1, 1, tzinfo=datetime.timezone.utc)

    def write(name, key, cert):
        with open(os.path.join(CERT_DIR, name + ".key.pem"), "wb") as handle:
            handle.write(key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                                           serialization.NoEncryption()))
        with open(os.path.join(CERT_DIR, name + ".crt.pem"), "wb") as handle:
            handle.write(cert.public_bytes(serialization.Encoding.PEM))

    def make_key():
        return ec.generate_private_key(ec.SECP256R1())

    def build(subject, issuer_name, issuer_key, key, san=None, cn=None, not_before=now,
              not_after=now + datetime.timedelta(days=3650), ca=False, server_auth=True, client_auth=False):
        builder = x509.CertificateBuilder()
        attributes = []
        if cn is not None:
            attributes.append(x509.NameAttribute(NameOID.COMMON_NAME, cn))
        if not attributes:
            attributes.append(x509.NameAttribute(NameOID.COMMON_NAME, "neforce-test"))
        builder = builder.subject_name(x509.Name(attributes))
        builder = builder.issuer_name(issuer_name)
        builder = builder.public_key(key.public_key())
        builder = builder.serial_number(x509.random_serial_number())
        builder = builder.not_valid_before(not_before)
        builder = builder.not_valid_after(not_after)
        if ca:
            builder = builder.add_extension(x509.BasicConstraints(ca=True, path_length=1), critical=True)
        else:
            builder = builder.add_extension(x509.BasicConstraints(ca=False, path_length=None), critical=True)
        if san:
            builder = builder.add_extension(x509.SubjectAlternativeName([x509.DNSName(name) for name in san]),
                                            critical=False)
        usages = []
        if server_auth:
            usages.append(ExtendedKeyUsageOID.SERVER_AUTH)
        if client_auth:
            usages.append(ExtendedKeyUsageOID.CLIENT_AUTH)
        if usages:
            builder = builder.add_extension(x509.ExtendedKeyUsage(usages), critical=False)
        return builder.sign(issuer_key, hashes.SHA256())

    ca_key = make_key()
    ca_name = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "NeForce Test CA")])
    ca_cert = build(ca_name, ca_name, ca_key, ca_key, cn="NeForce Test CA", ca=True, server_auth=False,
                    client_auth=False)
    write("ca", ca_key, ca_cert)

    leaf_key = make_key()
    write("good", leaf_key, build(x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "good.example.com")]), ca_name,
                                  ca_key, leaf_key, san=["good.example.com"], cn="good.example.com"))
    write("wrong_name", make_key(),
          build(x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "other.example.com")]), ca_name, ca_key, leaf_key,
                san=["other.example.com"], cn="other.example.com"))
    write("expired", make_key(),
          build(x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "good.example.com")]), ca_name, ca_key, leaf_key,
                san=["good.example.com"], cn="good.example.com",
                not_before=datetime.datetime(2020, 1, 1, tzinfo=datetime.timezone.utc),
                not_after=datetime.datetime(2021, 1, 1, tzinfo=datetime.timezone.utc)))
    write("wildcard", make_key(),
          build(x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "*.wild.example.com")]), ca_name, ca_key, leaf_key,
                san=["*.wild.example.com"], cn="*.wild.example.com"))
    write("cn_only", make_key(),
          build(x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "cnonly.example.com")]), ca_name, ca_key, leaf_key,
                cn="cnonly.example.com"))
    write("client_eku", make_key(),
          build(x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "good.example.com")]), ca_name, ca_key, leaf_key,
                san=["good.example.com"], cn="good.example.com", server_auth=False, client_auth=True))
    untrusted_key = make_key()
    untrusted_name = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "good.example.com")])
    write("untrusted", untrusted_key,
          build(untrusted_name, untrusted_name, untrusted_key, untrusted_key, san=["good.example.com"],
                cn="good.example.com"))

    writer = VectorWriter(os.path.join(QUIC_DIR, "certs.txt"), "QUIC certificate chain and hostname vectors")
    cases = [
        ("good_chain_match", "good.crt.pem,ca.crt.pem", "ca.crt.pem", "good.example.com", 1),
        ("good_chain_without_root", "good.crt.pem", "ca.crt.pem", "good.example.com", 1),
        ("good_chain_empty_hostname", "good.crt.pem,ca.crt.pem", "ca.crt.pem", "", 1),
        ("good_chain_wrong_hostname", "good.crt.pem,ca.crt.pem", "ca.crt.pem", "attacker.example.com", 0),
        ("good_chain_uppercase_hostname", "good.crt.pem,ca.crt.pem", "ca.crt.pem", "GOOD.EXAMPLE.COM", 1),
        ("expired_leaf", "expired.crt.pem,ca.crt.pem", "ca.crt.pem", "good.example.com", 0),
        ("wildcard_match", "wildcard.crt.pem,ca.crt.pem", "ca.crt.pem", "a.wild.example.com", 1),
        ("wildcard_deep_match", "wildcard.crt.pem,ca.crt.pem", "ca.crt.pem", "a.b.wild.example.com", 0),
        ("wildcard_bare_domain", "wildcard.crt.pem,ca.crt.pem", "ca.crt.pem", "wild.example.com", 0),
        ("cn_only_name", "cn_only.crt.pem,ca.crt.pem", "ca.crt.pem", "cnonly.example.com", 0),
        ("client_eku_rejected", "client_eku.crt.pem,ca.crt.pem", "ca.crt.pem", "good.example.com", 0),
        ("untrusted_root", "untrusted.crt.pem", "ca.crt.pem", "good.example.com", 0),
        ("untrusted_as_root", "untrusted.crt.pem", "untrusted.crt.pem", "good.example.com", 1),
    ]
    for name, chain, root, hostname, expect in cases:
        writer.case(name, kind="certificate", chain=chain, root=root, hostname=hostname.encode().hex(),
                    expect=expect)
    writer.close()
    return writer.path


def main():
    produced = []
    for generator in (gen_kdf, gen_rfc8448, gen_record, gen_extensions, gen_session, gen_dtls_record,
                      gen_dtls_extra, gen_quic, gen_certs):
        path = generator()
        if path:
            produced.append(path)
    for path in produced:
        size = os.path.getsize(path)
        print("%8d  %s" % (size, os.path.relpath(path, HERE)))
    total = sum(os.path.getsize(path) for path in produced)
    print("%8d  total" % total)


if __name__ == "__main__":
    main()
