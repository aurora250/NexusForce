#include <NeForce/core/encrypt/aes128.hpp>
#include <NeForce/core/exception/exception.hpp>
#include <NeForce/core/memory/memory.hpp>
#if defined(NEFORCE_ARCH_X86) && defined(NEFORCE_SIMD_AES_NI) && defined(NEFORCE_SIMD_SSE2)
#    include <wmmintrin.h>
#    define NEFORCE_AES128_AESNI 1
#endif
#if defined(NEFORCE_AES128_AESNI)
#    define NEFORCE_AES128_TARGET NEFORCE_TARGET("aes,sse2") NEFORCE_OPTIMIZE("O3")
#else
#    define NEFORCE_AES128_TARGET NEFORCE_OPTIMIZE("O3")
#endif
NEFORCE_BEGIN_NAMESPACE__

namespace {
    constexpr size_t aes128_key_size = 16;
    constexpr size_t aes128_block_size = 16;
    constexpr size_t aes128_rounds = 10;
    constexpr size_t aes128_round_key_size = aes128_block_size * (aes128_rounds + 1);

    constexpr byte_t aes128_rcon[aes128_rounds] = {0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x1b, 0x36};

    NEFORCE_OPTIMIZE("O3") byte_t aes128_gf_mult(byte_t a, byte_t b) noexcept {
        byte_t result = 0;
        for (int i = 0; i != 8; ++i) {
            result ^= static_cast<byte_t>(a & static_cast<byte_t>(-static_cast<int>(b & 1)));
            const auto high_bit = static_cast<byte_t>(a & 0x80);
            a = static_cast<byte_t>(a << 1);
            a ^= static_cast<byte_t>(0x1b & -static_cast<int>(high_bit >> 7));
            b = static_cast<byte_t>(b >> 1);
        }
        return result;
    }

    byte_t aes128_gf_square(const byte_t x) noexcept { return aes128_gf_mult(x, x); }

    NEFORCE_OPTIMIZE("O3") byte_t aes128_gf_inv(const byte_t x) noexcept {
        // x^254 = x^(2+4+8+16+32+64+128), Itoh-Tsujii chain (12 GF ops)
        const byte_t t2 = aes128_gf_square(x);
        const byte_t t3 = aes128_gf_mult(t2, x);
        const byte_t t6 = aes128_gf_square(t3);
        const byte_t t7 = aes128_gf_mult(t6, x);
        const byte_t t12 = aes128_gf_square(t6);
        const byte_t t14 = aes128_gf_square(t7);
        const byte_t t15 = aes128_gf_mult(t12, t3);
        const byte_t t30 = aes128_gf_square(t15);
        const byte_t t60 = aes128_gf_square(t30);
        const byte_t t120 = aes128_gf_square(t60);
        const byte_t t240 = aes128_gf_square(t120);
        return aes128_gf_mult(t240, t14);
    }

    NEFORCE_OPTIMIZE("O3") byte_t aes128_sbox(const byte_t x) noexcept {
        // S(x) = affine(gf_inv(x)): y = v ^ rotl1(v) ^ rotl2(v) ^ rotl3(v) ^ rotl4(v) ^ 0x63
        const byte_t inv = aes128_gf_inv(x);
        byte_t y = inv;
        for (int i = 1; i <= 4; ++i) {
            y ^= static_cast<byte_t>((inv << i) | (inv >> (8 - i)));
        }
        return static_cast<byte_t>(y ^ 0x63);
    }

#if !defined(NEFORCE_AES128_AESNI)
    NEFORCE_OPTIMIZE("O3") byte_t aes128_inv_sbox(const byte_t x) noexcept {
        // invS(x) = gf_inv(rotl1(x) ^ rotl3(x) ^ rotl6(x) ^ 0x05)
        const auto r1 = static_cast<byte_t>((x << 1) | (x >> 7));
        const auto r3 = static_cast<byte_t>((x << 3) | (x >> 5));
        const auto r6 = static_cast<byte_t>((x << 6) | (x >> 2));
        return aes128_gf_inv(static_cast<byte_t>(r1 ^ r3 ^ r6 ^ 0x05));
    }

    void aes128_add_round_key(byte_t state[16], const byte_t* round_key) noexcept {
        for (int i = 0; i < 16; ++i) {
            state[i] ^= round_key[i];
        }
    }

    void aes128_sub_bytes(byte_t state[16]) noexcept {
        for (int i = 0; i < 16; ++i) {
            state[i] = aes128_sbox(state[i]);
        }
    }

    void aes128_inv_sub_bytes(byte_t state[16]) noexcept {
        for (int i = 0; i < 16; ++i) {
            state[i] = aes128_inv_sbox(state[i]);
        }
    }

    void aes128_shift_rows(byte_t state[16]) noexcept {
        byte_t temp = state[1];
        state[1] = state[5];
        state[5] = state[9];
        state[9] = state[13];
        state[13] = temp;

        temp = state[2];
        state[2] = state[10];
        state[10] = temp;
        temp = state[6];
        state[6] = state[14];
        state[14] = temp;

        temp = state[3];
        state[3] = state[15];
        state[15] = state[11];
        state[11] = state[7];
        state[7] = temp;
    }

    void aes128_inv_shift_rows(byte_t state[16]) noexcept {
        byte_t temp = state[13];
        state[13] = state[9];
        state[9] = state[5];
        state[5] = state[1];
        state[1] = temp;

        temp = state[2];
        state[2] = state[10];
        state[10] = temp;
        temp = state[6];
        state[6] = state[14];
        state[14] = temp;

        temp = state[7];
        state[7] = state[11];
        state[11] = state[15];
        state[15] = state[3];
        state[3] = temp;
    }

    void aes128_mix_columns(byte_t state[16]) noexcept {
        for (ptrdiff_t c = 0; c < 4; ++c) {
            const byte_t s0 = state[c * 4];
            const byte_t s1 = state[c * 4 + 1];
            const byte_t s2 = state[c * 4 + 2];
            const byte_t s3 = state[c * 4 + 3];

            state[c * 4] = static_cast<byte_t>(aes128_gf_mult(0x02, s0) ^ aes128_gf_mult(0x03, s1) ^ s2 ^ s3);
            state[c * 4 + 1] = static_cast<byte_t>(s0 ^ aes128_gf_mult(0x02, s1) ^ aes128_gf_mult(0x03, s2) ^ s3);
            state[c * 4 + 2] = static_cast<byte_t>(s0 ^ s1 ^ aes128_gf_mult(0x02, s2) ^ aes128_gf_mult(0x03, s3));
            state[c * 4 + 3] = static_cast<byte_t>(aes128_gf_mult(0x03, s0) ^ s1 ^ s2 ^ aes128_gf_mult(0x02, s3));
        }
    }

    void aes128_inv_mix_columns(byte_t state[16]) noexcept {
        for (ptrdiff_t c = 0; c < 4; ++c) {
            const byte_t s0 = state[c * 4];
            const byte_t s1 = state[c * 4 + 1];
            const byte_t s2 = state[c * 4 + 2];
            const byte_t s3 = state[c * 4 + 3];

            state[c * 4] = static_cast<byte_t>(aes128_gf_mult(0x0e, s0) ^ aes128_gf_mult(0x0b, s1) ^
                                               aes128_gf_mult(0x0d, s2) ^ aes128_gf_mult(0x09, s3));
            state[c * 4 + 1] = static_cast<byte_t>(aes128_gf_mult(0x09, s0) ^ aes128_gf_mult(0x0e, s1) ^
                                                   aes128_gf_mult(0x0b, s2) ^ aes128_gf_mult(0x0d, s3));
            state[c * 4 + 2] = static_cast<byte_t>(aes128_gf_mult(0x0d, s0) ^ aes128_gf_mult(0x09, s1) ^
                                                   aes128_gf_mult(0x0e, s2) ^ aes128_gf_mult(0x0b, s3));
            state[c * 4 + 3] = static_cast<byte_t>(aes128_gf_mult(0x0b, s0) ^ aes128_gf_mult(0x0d, s1) ^
                                                   aes128_gf_mult(0x09, s2) ^ aes128_gf_mult(0x0e, s3));
        }
    }

#endif

    void aes128_key_expansion(const byte_t* key, byte_t* round_keys) noexcept {
        constexpr int total_words = 4 * (static_cast<int>(aes128_rounds) + 1);
        for (size_t index = 0; index != aes128_key_size; ++index) {
            round_keys[index] = key[index];
        }

        for (int i = 4; i != total_words; ++i) {
            const byte_t* previous = round_keys + static_cast<ptrdiff_t>((i - 1) * 4);
            byte_t temp[4];
            temp[0] = previous[0];
            temp[1] = previous[1];
            temp[2] = previous[2];
            temp[3] = previous[3];

            if (i % 4 == 0) {
                const byte_t first = temp[0];
                temp[0] = temp[1];
                temp[1] = temp[2];
                temp[2] = temp[3];
                temp[3] = first;
                for (byte_t& value: temp) {
                    value = aes128_sbox(value);
                }
                temp[0] ^= aes128_rcon[(i / 4) - 1];
            }

            for (int j = 0; j != 4; ++j) {
                round_keys[(i * 4) + j] = round_keys[((i - 4) * 4) + j] ^ temp[j];
            }
        }
    }

#if defined(NEFORCE_AES128_AESNI)
    NEFORCE_AES128_TARGET void aes128_build_decrypt_keys(const byte_t* round_keys, byte_t* inv_round_keys) noexcept {
        // Decryption schedule: reverse order with InvMixColumns applied to the middle round keys.
        const byte_t* tail = round_keys + static_cast<ptrdiff_t>(aes128_rounds * 16);
        for (size_t index = 0; index != 16; ++index) {
            inv_round_keys[index] = tail[index];
        }
        for (size_t round = 1; round != aes128_rounds; ++round) {
            const ::__m128i key = ::_mm_loadu_si128(reinterpret_cast<const ::__m128i*>(
                    round_keys + static_cast<ptrdiff_t>((aes128_rounds - round) * 16)));
            ::_mm_storeu_si128(reinterpret_cast<::__m128i*>(inv_round_keys + static_cast<ptrdiff_t>(round * 16)),
                               ::_mm_aesimc_si128(key));
        }
        byte_t* head = inv_round_keys + static_cast<ptrdiff_t>(aes128_rounds * 16);
        for (size_t index = 0; index != 16; ++index) {
            head[index] = round_keys[index];
        }
    }
#endif

    NEFORCE_AES128_TARGET void aes128_encrypt_block(byte_t out[16], const byte_t in[16],
                                                    const byte_t* round_keys) noexcept {
#if defined(NEFORCE_AES128_AESNI)
        ::__m128i state = ::_mm_loadu_si128(reinterpret_cast<const ::__m128i*>(in));
        state = ::_mm_xor_si128(state, ::_mm_loadu_si128(reinterpret_cast<const ::__m128i*>(round_keys)));
        for (size_t round = 1; round < aes128_rounds; ++round) {
            state = ::_mm_aesenc_si128(state, ::_mm_loadu_si128(reinterpret_cast<const ::__m128i*>(
                                                      round_keys + static_cast<ptrdiff_t>(round * 16))));
        }
        state = ::_mm_aesenclast_si128(state, ::_mm_loadu_si128(reinterpret_cast<const ::__m128i*>(
                                                      round_keys + static_cast<ptrdiff_t>(aes128_rounds * 16))));
        ::_mm_storeu_si128(reinterpret_cast<::__m128i*>(out), state);
#else
        byte_t block[16];
        memory_copy(block, in, 16);
        aes128_add_round_key(block, round_keys);

        for (size_t round = 1; round < aes128_rounds; ++round) {
            aes128_sub_bytes(block);
            aes128_shift_rows(block);
            aes128_mix_columns(block);
            aes128_add_round_key(block, round_keys + static_cast<ptrdiff_t>(round * 16));
        }

        aes128_sub_bytes(block);
        aes128_shift_rows(block);
        aes128_add_round_key(block, round_keys + static_cast<ptrdiff_t>(aes128_rounds * 16));
        memory_copy(out, block, 16);
#endif
    }

    NEFORCE_AES128_TARGET void aes128_decrypt_block(byte_t out[16], const byte_t in[16],
                                                    const byte_t* round_keys) noexcept {
#if defined(NEFORCE_AES128_AESNI)
        byte_t inv_round_keys[aes128_round_key_size];
        aes128_build_decrypt_keys(round_keys, inv_round_keys);

        ::__m128i state = ::_mm_loadu_si128(reinterpret_cast<const ::__m128i*>(in));
        state = ::_mm_xor_si128(state, ::_mm_loadu_si128(reinterpret_cast<const ::__m128i*>(inv_round_keys)));
        for (size_t round = 1; round < aes128_rounds; ++round) {
            state = ::_mm_aesdec_si128(state, ::_mm_loadu_si128(reinterpret_cast<const ::__m128i*>(
                                                      inv_round_keys + static_cast<ptrdiff_t>(round * 16))));
        }
        state = ::_mm_aesdeclast_si128(state, ::_mm_loadu_si128(reinterpret_cast<const ::__m128i*>(
                                                      inv_round_keys + static_cast<ptrdiff_t>(aes128_rounds * 16))));
        ::_mm_storeu_si128(reinterpret_cast<::__m128i*>(out), state);
#else
        byte_t block[16];
        memory_copy(block, in, 16);
        aes128_add_round_key(block, round_keys + static_cast<ptrdiff_t>(aes128_rounds * 16));

        for (size_t round = aes128_rounds - 1; round >= 1; --round) {
            aes128_inv_shift_rows(block);
            aes128_inv_sub_bytes(block);
            aes128_add_round_key(block, round_keys + static_cast<ptrdiff_t>(round * 16));
            aes128_inv_mix_columns(block);
        }

        aes128_inv_shift_rows(block);
        aes128_inv_sub_bytes(block);
        aes128_add_round_key(block, round_keys);
        memory_copy(out, block, 16);
#endif
    }

    void aes128_check_input(const const_byte_view data, const const_byte_view key) {
        if (key.size() != aes128_key_size) {
            NEFORCE_THROW_EXCEPTION(value_exception("AES-128 requires 16-byte key"));
        }
        if (data.size() % aes128_block_size != 0) {
            NEFORCE_THROW_EXCEPTION(value_exception("Data size must be multiple of 16 bytes"));
        }
    }
} // namespace


byte_vector AES128::encrypt_ecb(const const_byte_view data, const const_byte_view key) {
    aes128_check_input(data, key);

    byte_t round_keys[aes128_round_key_size];
    aes128_key_expansion(key.data(), round_keys);

    byte_vector result(data.size());
    for (size_t i = 0; i < data.size(); i += aes128_block_size) {
        aes128_encrypt_block(result.data() + i, data.data() + i, round_keys);
    }
    return result;
}

byte_vector AES128::decrypt_ecb(const const_byte_view data, const const_byte_view key) {
    aes128_check_input(data, key);

    byte_t round_keys[aes128_round_key_size];
    aes128_key_expansion(key.data(), round_keys);

    byte_vector result(data.size());
    for (size_t i = 0; i < data.size(); i += aes128_block_size) {
        aes128_decrypt_block(result.data() + i, data.data() + i, round_keys);
    }
    return result;
}

NEFORCE_END_NAMESPACE__
