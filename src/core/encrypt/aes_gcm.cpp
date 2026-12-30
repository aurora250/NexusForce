#include <NeForce/core/encrypt/aes_gcm.hpp>
#include <NeForce/core/exception/exception.hpp>
#include <NeForce/core/memory/endian.hpp>
#include <NeForce/core/memory/memory.hpp>
#include <NeForce/core/simd/types.hpp>
#if defined(NEFORCE_ARCH_X86) && (defined(NEFORCE_SIMD_AES_NI) || defined(NEFORCE_SIMD_PCLMUL))
#    include <wmmintrin.h>
#endif
#if defined(NEFORCE_SIMD_AES_ARM) && defined(NEFORCE_ARCH_AARCH64)
#    include <arm_neon.h>
#endif
#if defined(NEFORCE_ARCH_X86) && defined(NEFORCE_SIMD_SSE2)
#    if defined(NEFORCE_SIMD_AES_NI)
#        define NEFORCE_AES_GCM_AESNI 1
#    endif
#    if defined(NEFORCE_SIMD_PCLMUL)
#        define NEFORCE_AES_GCM_PCLMUL 1
#    endif
#endif
#if defined(NEFORCE_SIMD_AES_ARM) && defined(NEFORCE_ARCH_AARCH64)
#    define NEFORCE_AES_GCM_AES_ARM 1
#    if defined(__ARM_FEATURE_PMULL)
#        define NEFORCE_AES_GCM_PMULL 1
#    endif
#endif
#if defined(NEFORCE_AES_GCM_AESNI) && defined(NEFORCE_AES_GCM_PCLMUL)
#    define NEFORCE_AES_GCM_X86_TARGET NEFORCE_TARGET("aes,pclmul,sse2")
#elif defined(NEFORCE_AES_GCM_AESNI)
#    define NEFORCE_AES_GCM_X86_TARGET NEFORCE_TARGET("aes,sse2")
#elif defined(NEFORCE_AES_GCM_PCLMUL)
#    define NEFORCE_AES_GCM_X86_TARGET NEFORCE_TARGET("pclmul,sse2")
#else
#    define NEFORCE_AES_GCM_X86_TARGET
#endif
NEFORCE_BEGIN_NAMESPACE__

namespace {
    constexpr uint64_t gcm_max_plaintext_bytes = (static_cast<uint64_t>(1) << 36) - 32;
    constexpr uint64_t gcm_max_blocks = (static_cast<uint64_t>(1) << 32) - 2;
    constexpr uint64_t gcm_max_invocations = static_cast<uint64_t>(1) << 32;

    void aes_gcm_copy_bytes(void* dest, const void* src, const size_t count) noexcept {
        auto* dest_bytes = static_cast<byte_t*>(dest);
        const auto* src_bytes = static_cast<const byte_t*>(src);
        for (size_t index = 0; index < count; ++index) {
            dest_bytes[index] = src_bytes[index];
        }
    }

    constexpr byte_t aes_gcm_rcon[10] = {0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x1b, 0x36};

    NEFORCE_OPTIMIZE("O3") byte_t aes_gcm_gf_mult(byte_t a, byte_t b) noexcept {
        byte_t result = 0;
        for (int i = 0; i < 8; ++i) {
            result ^= static_cast<byte_t>(a & static_cast<byte_t>(-static_cast<int>(b & 1)));
            const auto high_bit = static_cast<byte_t>(a & 0x80);
            a = static_cast<byte_t>(a << 1);
            a ^= static_cast<byte_t>(0x1b & -static_cast<int>(high_bit >> 7));
            b = static_cast<byte_t>(b >> 1);
        }
        return result;
    }

    byte_t aes_gcm_gf_square(const byte_t x) noexcept { return aes_gcm_gf_mult(x, x); }

    NEFORCE_OPTIMIZE("O3") byte_t aes_gcm_gf_inv(const byte_t x) noexcept {
        // x^254 = x^(2+4+8+16+32+64+128), Itoh-Tsujii chain (12 GF ops)
        const byte_t t2 = aes_gcm_gf_square(x);
        const byte_t t3 = aes_gcm_gf_mult(t2, x);
        const byte_t t6 = aes_gcm_gf_square(t3);
        const byte_t t7 = aes_gcm_gf_mult(t6, x);
        const byte_t t12 = aes_gcm_gf_square(t6);
        const byte_t t14 = aes_gcm_gf_square(t7);
        const byte_t t15 = aes_gcm_gf_mult(t12, t3);
        const byte_t t30 = aes_gcm_gf_square(t15);
        const byte_t t60 = aes_gcm_gf_square(t30);
        const byte_t t120 = aes_gcm_gf_square(t60);
        const byte_t t240 = aes_gcm_gf_square(t120);
        return aes_gcm_gf_mult(t240, t14);
    }

    NEFORCE_OPTIMIZE("O3") byte_t aes_gcm_sbox(const byte_t x) noexcept {
        // S(x) = affine(gf_inv(x)): y = v ^ rotl1(v) ^ rotl2(v) ^ rotl3(v) ^ rotl4(v) ^ 0x63
        const byte_t inv = aes_gcm_gf_inv(x);
        byte_t y = inv;
        for (int i = 1; i <= 4; ++i) {
            y ^= static_cast<byte_t>((inv << i) | (inv >> (8 - i)));
        }
        return static_cast<byte_t>(y ^ 0x63);
    }

    void aes_gcm_key_expansion(const byte_t* key, const size_t key_bytes, byte_t* round_keys,
                               const uint32_t rounds) noexcept {
        const size_t nk = key_bytes / 4;
        const size_t total_words = 4 * (static_cast<size_t>(rounds) + 1);
        aes_gcm_copy_bytes(round_keys, key, key_bytes);

        for (size_t i = nk; i != total_words; ++i) {
            byte_t temp[4];
            aes_gcm_copy_bytes(temp, round_keys + static_cast<ptrdiff_t>((i - 1) * 4), 4);

            if (i % nk == 0) {
                const byte_t first = temp[0];
                temp[0] = temp[1];
                temp[1] = temp[2];
                temp[2] = temp[3];
                temp[3] = first;
                for (byte_t& value: temp) {
                    value = aes_gcm_sbox(value);
                }
                temp[0] ^= aes_gcm_rcon[(i / nk) - 1];
            } else if (nk > 6 && i % nk == 4) {
                for (byte_t& value: temp) {
                    value = aes_gcm_sbox(value);
                }
            }

            for (size_t j = 0; j != 4; ++j) {
                round_keys[(i * 4) + j] = round_keys[((i - nk) * 4) + j] ^ temp[j];
            }
        }
    }

#if !defined(NEFORCE_AES_GCM_AESNI) && !defined(NEFORCE_AES_GCM_AES_ARM)
    void aes_gcm_add_round_key(byte_t state[16], const byte_t* round_key) noexcept {
        for (int i = 0; i < 16; ++i) {
            state[i] ^= round_key[i];
        }
    }

    void aes_gcm_sub_bytes(byte_t state[16]) noexcept {
        for (int i = 0; i < 16; ++i) {
            state[i] = aes_gcm_sbox(state[i]);
        }
    }

    void aes_gcm_shift_rows(byte_t state[16]) noexcept {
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

    void aes_gcm_mix_columns(byte_t state[16]) noexcept {
        for (ptrdiff_t c = 0; c < 4; ++c) {
            const byte_t s0 = state[c * 4];
            const byte_t s1 = state[c * 4 + 1];
            const byte_t s2 = state[c * 4 + 2];
            const byte_t s3 = state[c * 4 + 3];

            state[c * 4] = static_cast<byte_t>(aes_gcm_gf_mult(0x02, s0) ^ aes_gcm_gf_mult(0x03, s1) ^ s2 ^ s3);
            state[c * 4 + 1] = static_cast<byte_t>(s0 ^ aes_gcm_gf_mult(0x02, s1) ^ aes_gcm_gf_mult(0x03, s2) ^ s3);
            state[c * 4 + 2] = static_cast<byte_t>(s0 ^ s1 ^ aes_gcm_gf_mult(0x02, s2) ^ aes_gcm_gf_mult(0x03, s3));
            state[c * 4 + 3] = static_cast<byte_t>(aes_gcm_gf_mult(0x03, s0) ^ s1 ^ s2 ^ aes_gcm_gf_mult(0x02, s3));
        }
    }
#endif

    NEFORCE_AES_GCM_X86_TARGET void aes_gcm_encrypt_block(byte_t out[16], const byte_t in[16], const byte_t* round_keys,
                                                          const uint32_t rounds) noexcept {
#if defined(NEFORCE_AES_GCM_AESNI)
        ::__m128i state = ::_mm_loadu_si128(reinterpret_cast<const ::__m128i*>(in));
        state = ::_mm_xor_si128(state, ::_mm_loadu_si128(reinterpret_cast<const ::__m128i*>(round_keys)));
        for (uint32_t round = 1; round < rounds; ++round) {
            state = ::_mm_aesenc_si128(state, ::_mm_loadu_si128(reinterpret_cast<const ::__m128i*>(
                                                      round_keys + static_cast<ptrdiff_t>(round * 16))));
        }
        state = ::_mm_aesenclast_si128(state, ::_mm_loadu_si128(reinterpret_cast<const ::__m128i*>(
                                                      round_keys + static_cast<ptrdiff_t>(rounds * 16))));
        ::_mm_storeu_si128(reinterpret_cast<::__m128i*>(out), state);
#elif defined(NEFORCE_AES_GCM_AES_ARM)
        // AESE adds the round key before SubBytes, so the standard key schedule is used
        // shifted by one position and the last round key is XORed separately.
        uint8x16_t state = vld1q_u8(in);
        for (uint32_t round = 0; round < rounds; ++round) {
            state = vaeseq_u8(state, vld1q_u8(round_keys + static_cast<ptrdiff_t>(round * 16)));
            if (round + 1 < rounds) {
                state = vaesmcq_u8(state);
            }
        }
        state = veorq_u8(state, vld1q_u8(round_keys + static_cast<ptrdiff_t>(rounds * 16)));
        vst1q_u8(out, state);
#else
        byte_t block[16];
        aes_gcm_copy_bytes(block, in, 16);
        aes_gcm_add_round_key(block, round_keys);

        for (uint32_t round = 1; round < rounds; ++round) {
            aes_gcm_sub_bytes(block);
            aes_gcm_shift_rows(block);
            aes_gcm_mix_columns(block);
            aes_gcm_add_round_key(block, round_keys + static_cast<ptrdiff_t>(round * 16));
        }

        aes_gcm_sub_bytes(block);
        aes_gcm_shift_rows(block);
        aes_gcm_add_round_key(block, round_keys + static_cast<ptrdiff_t>(rounds * 16));
        aes_gcm_copy_bytes(out, block, 16);
#endif
    }

    void aes_gcm_inc32(byte_t counter[16]) noexcept {
        uint32_t n = (static_cast<uint32_t>(counter[12]) << 24) | (static_cast<uint32_t>(counter[13]) << 16) |
                     (static_cast<uint32_t>(counter[14]) << 8) | static_cast<uint32_t>(counter[15]);
        ++n;
        counter[12] = static_cast<byte_t>(n >> 24);
        counter[13] = static_cast<byte_t>(n >> 16);
        counter[14] = static_cast<byte_t>(n >> 8);
        counter[15] = static_cast<byte_t>(n);
    }

    void aes_gcm_ctr_xor(byte_t* out, const byte_t* in, const size_t length, byte_t counter[16],
                         const byte_t* round_keys, const uint32_t rounds) {
        size_t offset = 0;
        while (offset < length) {
            byte_t keystream[16];
            aes_gcm_encrypt_block(keystream, counter, round_keys, rounds);
            const size_t block_length = (length - offset < 16) ? (length - offset) : 16;
            for (size_t i = 0; i < block_length; ++i) {
                out[offset + i] = static_cast<byte_t>(in[offset + i] ^ keystream[i]);
            }
            aes_gcm_inc32(counter);
            offset += block_length;
        }
    }

#if defined(NEFORCE_AES_GCM_PCLMUL) || defined(NEFORCE_AES_GCM_PMULL)
    // GHASH state kept as a polynomial in little-endian bit order: bit i is the coefficient of x^i.
    // Data blocks are bit-reversed into this representation.
    struct ghash_context {
        uint64_t h0;
        uint64_t h1;
        uint64_t y0;
        uint64_t y1;
    };

    void aes_gcm_gf128_reduce(const uint64_t low0, const uint64_t low1, const uint64_t high0, const uint64_t high1,
                              uint64_t& out0, uint64_t& out1) noexcept {
        // T = H ^ (H << 1) ^ (H << 2) ^ (H << 7), then fold the top 7 bits with x^128 = x^7+x^2+x+1.
        const uint64_t t0 = high0 ^ (high0 << 1) ^ (high0 << 2) ^ (high0 << 7);
        const uint64_t t1 =
                high1 ^ (high1 << 1) ^ (high1 << 2) ^ (high1 << 7) ^ (high0 >> 63) ^ (high0 >> 62) ^ (high0 >> 57);
        const uint64_t overflow = (high1 >> 63) ^ (high1 >> 62) ^ (high1 >> 57);
        out0 = low0 ^ t0 ^ (overflow ^ (overflow << 1) ^ (overflow << 2) ^ (overflow << 7));
        out1 = low1 ^ t1;
    }

#    if defined(NEFORCE_AES_GCM_PCLMUL)
    NEFORCE_AES_GCM_X86_TARGET ::__m128i aes_gcm_bitrev_bytes(::__m128i value) noexcept {
        const ::__m128i mask_0f = ::_mm_set1_epi8(0x0f);
        value = ::_mm_or_si128(::_mm_slli_epi16(::_mm_and_si128(value, mask_0f), 4),
                               ::_mm_and_si128(::_mm_srli_epi16(value, 4), mask_0f));
        const ::__m128i mask_33 = ::_mm_set1_epi8(0x33);
        value = ::_mm_or_si128(::_mm_slli_epi16(::_mm_and_si128(value, mask_33), 2),
                               ::_mm_and_si128(::_mm_srli_epi16(value, 2), mask_33));
        const ::__m128i mask_55 = ::_mm_set1_epi8(0x55);
        value = ::_mm_or_si128(::_mm_slli_epi16(::_mm_and_si128(value, mask_55), 1),
                               ::_mm_and_si128(::_mm_srli_epi16(value, 1), mask_55));
        return value;
    }

    NEFORCE_AES_GCM_X86_TARGET void aes_gcm_block_to_words(const byte_t* block, uint64_t words[2]) noexcept {
        const ::__m128i value = aes_gcm_bitrev_bytes(::_mm_loadu_si128(reinterpret_cast<const ::__m128i*>(block)));
        ::_mm_storeu_si128(reinterpret_cast<::__m128i*>(words), value);
    }

    NEFORCE_AES_GCM_X86_TARGET void aes_gcm_words_to_block(const uint64_t words[2], byte_t block[16]) noexcept {
        const ::__m128i value = aes_gcm_bitrev_bytes(::_mm_loadu_si128(reinterpret_cast<const ::__m128i*>(words)));
        ::_mm_storeu_si128(reinterpret_cast<::__m128i*>(block), value);
    }

    NEFORCE_AES_GCM_X86_TARGET void aes_gcm_ghash_multiply(uint64_t& y0, uint64_t& y1, const uint64_t h0,
                                                           const uint64_t h1) noexcept {
        const uint64_t y_words[2] = {y0, y1};
        const uint64_t h_words[2] = {h0, h1};
        const ::__m128i a = ::_mm_loadu_si128(reinterpret_cast<const ::__m128i*>(y_words));
        const ::__m128i b = ::_mm_loadu_si128(reinterpret_cast<const ::__m128i*>(h_words));

        const ::__m128i p00 = _mm_clmulepi64_si128(a, b, 0x00);
        const ::__m128i p11 = _mm_clmulepi64_si128(a, b, 0x11);
        const ::__m128i p01 = _mm_clmulepi64_si128(a, b, 0x01);
        const ::__m128i p10 = _mm_clmulepi64_si128(a, b, 0x10);
        const ::__m128i middle = ::_mm_xor_si128(p01, p10);
        const ::__m128i low = ::_mm_xor_si128(p00, _mm_slli_si128(middle, 8));
        const ::__m128i high = ::_mm_xor_si128(p11, _mm_srli_si128(middle, 8));

        uint64_t low_words[2];
        uint64_t high_words[2];
        ::_mm_storeu_si128(reinterpret_cast<::__m128i*>(low_words), low);
        ::_mm_storeu_si128(reinterpret_cast<::__m128i*>(high_words), high);
        aes_gcm_gf128_reduce(low_words[0], low_words[1], high_words[0], high_words[1], y0, y1);
    }
#    else
    uint8x16_t aes_gcm_bitrev_bytes(const uint8x16_t value) noexcept {
        uint8x16_t result = vorrq_u8(vshlq_n_u8(vandq_u8(value, vdupq_n_u8(0x0f)), 4),
                                     vshrq_n_u8(vandq_u8(value, vdupq_n_u8(0xf0)), 4));
        result = vorrq_u8(vshlq_n_u8(vandq_u8(result, vdupq_n_u8(0x33)), 2),
                          vshrq_n_u8(vandq_u8(result, vdupq_n_u8(0xcc)), 2));
        result = vorrq_u8(vshlq_n_u8(vandq_u8(result, vdupq_n_u8(0x55)), 1),
                          vshrq_n_u8(vandq_u8(result, vdupq_n_u8(0xaa)), 1));
        return result;
    }

    void aes_gcm_block_to_words(const byte_t* block, uint64_t words[2]) noexcept {
        const uint8x16_t value = aes_gcm_bitrev_bytes(vld1q_u8(block));
        vst1q_u8(reinterpret_cast<uint8_t*>(words), value);
    }

    void aes_gcm_words_to_block(const uint64_t words[2], byte_t block[16]) noexcept {
        const uint8x16_t value = aes_gcm_bitrev_bytes(vld1q_u8(reinterpret_cast<const uint8_t*>(words)));
        vst1q_u8(block, value);
    }

    void aes_gcm_ghash_multiply(uint64_t& y0, uint64_t& y1, const uint64_t h0, const uint64_t h1) noexcept {
        const poly128_t p00 = vmull_p64(static_cast<poly64_t>(y0), static_cast<poly64_t>(h0));
        const poly128_t p11 = vmull_p64(static_cast<poly64_t>(y1), static_cast<poly64_t>(h1));
        const poly128_t p01 = vmull_p64(static_cast<poly64_t>(y0), static_cast<poly64_t>(h1));
        const poly128_t p10 = vmull_p64(static_cast<poly64_t>(y1), static_cast<poly64_t>(h0));
        const poly128_t middle = p01 ^ p10;

        const uint64_t low0 = static_cast<uint64_t>(p00);
        const uint64_t low1 = static_cast<uint64_t>(p00 >> 64) ^ static_cast<uint64_t>(middle);
        const uint64_t high0 = static_cast<uint64_t>(p11) ^ static_cast<uint64_t>(middle >> 64);
        const uint64_t high1 = static_cast<uint64_t>(p11 >> 64);
        aes_gcm_gf128_reduce(low0, low1, high0, high1, y0, y1);
    }
#    endif

    void ghash_init(ghash_context& ctx, const byte_t h[16]) noexcept {
        uint64_t words[2];
        aes_gcm_block_to_words(h, words);
        ctx.h0 = words[0];
        ctx.h1 = words[1];
        ctx.y0 = 0;
        ctx.y1 = 0;
    }

    void ghash_update(ghash_context& ctx, const byte_t* data, size_t length) noexcept {
        while (length >= 16) {
            uint64_t words[2];
            aes_gcm_block_to_words(data, words);
            ctx.y0 ^= words[0];
            ctx.y1 ^= words[1];
            aes_gcm_ghash_multiply(ctx.y0, ctx.y1, ctx.h0, ctx.h1);
            data += 16;
            length -= 16;
        }
        if (length > 0) {
            byte_t padded[16] = {};
            aes_gcm_copy_bytes(padded, data, length);
            uint64_t words[2];
            aes_gcm_block_to_words(padded, words);
            ctx.y0 ^= words[0];
            ctx.y1 ^= words[1];
            aes_gcm_ghash_multiply(ctx.y0, ctx.y1, ctx.h0, ctx.h1);
        }
    }

    void ghash_final(ghash_context& ctx, const size_t aad_length, const size_t ciphertext_length,
                     byte_t out[16]) noexcept {
        byte_t length_block[16] = {};
        endian::write_be64(length_block, static_cast<uint64_t>(aad_length) * 8U);
        endian::write_be64(length_block + 8, static_cast<uint64_t>(ciphertext_length) * 8U);
        ghash_update(ctx, length_block, 16);
        const uint64_t words[2] = {ctx.y0, ctx.y1};
        aes_gcm_words_to_block(words, out);
    }
#else
    // Constant-time scalar GHASH: the state is kept as two big-endian 64-bit words
    // matching the bit order of SP 800-38D Algorithm 1.
    struct ghash_context {
        uint64_t h_hi;
        uint64_t h_lo;
        uint64_t y_hi;
        uint64_t y_lo;
    };

    NEFORCE_OPTIMIZE("O3")
    void aes_gcm_gf128_multiply(uint64_t& y_hi, uint64_t& y_lo, const uint64_t h_hi, const uint64_t h_lo) noexcept {
        uint64_t z_hi = 0;
        uint64_t z_lo = 0;
        uint64_t v_hi = h_hi;
        uint64_t v_lo = h_lo;
        const uint64_t x_hi = y_hi;
        const uint64_t x_lo = y_lo;

        for (int i = 0; i < 64; ++i) {
            const uint64_t mask = static_cast<uint64_t>(0) - ((x_hi >> (63 - i)) & 1U);
            z_hi ^= v_hi & mask;
            z_lo ^= v_lo & mask;
            const uint64_t carry = static_cast<uint64_t>(0) - (v_lo & 1U);
            v_lo = (v_lo >> 1) | (v_hi << 63);
            v_hi = (v_hi >> 1) ^ (0xE100000000000000ULL & carry);
        }
        for (int i = 0; i < 64; ++i) {
            const uint64_t mask = static_cast<uint64_t>(0) - ((x_lo >> (63 - i)) & 1U);
            z_hi ^= v_hi & mask;
            z_lo ^= v_lo & mask;
            const uint64_t carry = static_cast<uint64_t>(0) - (v_lo & 1U);
            v_lo = (v_lo >> 1) | (v_hi << 63);
            v_hi = (v_hi >> 1) ^ (0xE100000000000000ULL & carry);
        }
        y_hi = z_hi;
        y_lo = z_lo;
    }

    void ghash_init(ghash_context& ctx, const byte_t h[16]) noexcept {
        ctx.h_hi = endian::read_be64(h);
        ctx.h_lo = endian::read_be64(h + 8);
        ctx.y_hi = 0;
        ctx.y_lo = 0;
    }

    void ghash_update(ghash_context& ctx, const byte_t* data, size_t length) noexcept {
        while (length >= 16) {
            ctx.y_hi ^= endian::read_be64(data);
            ctx.y_lo ^= endian::read_be64(data + 8);
            aes_gcm_gf128_multiply(ctx.y_hi, ctx.y_lo, ctx.h_hi, ctx.h_lo);
            data += 16;
            length -= 16;
        }
        if (length > 0) {
            byte_t padded[16] = {};
            aes_gcm_copy_bytes(padded, data, length);
            ctx.y_hi ^= endian::read_be64(padded);
            ctx.y_lo ^= endian::read_be64(padded + 8);
            aes_gcm_gf128_multiply(ctx.y_hi, ctx.y_lo, ctx.h_hi, ctx.h_lo);
        }
    }

    void ghash_final(ghash_context& ctx, const size_t aad_length, const size_t ciphertext_length,
                     byte_t out[16]) noexcept {
        byte_t length_block[16] = {};
        endian::write_be64(length_block, static_cast<uint64_t>(aad_length) * 8U);
        endian::write_be64(length_block + 8, static_cast<uint64_t>(ciphertext_length) * 8U);
        ghash_update(ctx, length_block, 16);
        endian::write_be64(out, ctx.y_hi);
        endian::write_be64(out + 8, ctx.y_lo);
    }
#endif

    void aes_gcm_derive_j0(byte_t j0[16], const byte_t h[16], const_byte_view nonce) noexcept {
        if (nonce.size() == 12) {
            aes_gcm_copy_bytes(j0, nonce.data(), 12);
            j0[12] = 0x00;
            j0[13] = 0x00;
            j0[14] = 0x00;
            j0[15] = 0x01;
            return;
        }

        ghash_context ctx;
        ghash_init(ctx, h);
        ghash_update(ctx, nonce.data(), nonce.size());
        ghash_final(ctx, 0, nonce.size(), j0);
    }

    void aes_gcm_compute_tag(byte_t tag[16], const byte_t h[16], const_byte_view aad, const_byte_view ciphertext,
                             const byte_t j0[16], const byte_t* round_keys, const uint32_t rounds) noexcept {
        ghash_context ctx;
        ghash_init(ctx, h);
        ghash_update(ctx, aad.data(), aad.size());
        ghash_update(ctx, ciphertext.data(), ciphertext.size());
        ghash_final(ctx, aad.size(), ciphertext.size(), tag);

        byte_t encrypted_j0[16];
        aes_gcm_copy_bytes(encrypted_j0, j0, 16);
        aes_gcm_encrypt_block(encrypted_j0, encrypted_j0, round_keys, rounds);
        for (int i = 0; i != 16; ++i) {
            tag[i] = static_cast<byte_t>(tag[i] ^ encrypted_j0[i]);
        }
    }

    bool aes_gcm_tag_equal(const byte_t* left, const byte_t* right, const size_t length) noexcept {
        volatile byte_t diff = 0;
        for (size_t i = 0; i < length; ++i) {
            diff = static_cast<byte_t>(diff | (left[i] ^ right[i]));
        }
        return diff == 0;
    }
} // namespace


aes_gcm::aes_gcm() noexcept :
round_keys_{},
rounds_(0),
key_bytes_(0),
valid_(false),
invocations_(0) {}

aes_gcm::aes_gcm(const aes_key_size size, const_byte_view key) :
round_keys_{},
rounds_(0),
key_bytes_(0),
valid_(false),
invocations_(0) {
    size_t expected_bytes = 0;
    uint32_t rounds = 0;
    switch (size) {
        case aes_key_size::bits_128:
            expected_bytes = 16;
            rounds = 10;
            break;
        case aes_key_size::bits_192:
            expected_bytes = 24;
            rounds = 12;
            break;
        case aes_key_size::bits_256:
            expected_bytes = 32;
            rounds = 14;
            break;
        default:
            NEFORCE_THROW_EXCEPTION(value_exception("AES-GCM invalid key size"));
    }

    if (key.size() != expected_bytes) {
        NEFORCE_THROW_EXCEPTION(value_exception("AES-GCM key length does not match the selected key size"));
    }

    aes_gcm_key_expansion(key.data(), expected_bytes, round_keys_, rounds);
    rounds_ = rounds;
    key_bytes_ = static_cast<uint32_t>(expected_bytes);
    valid_ = true;
}

aes_gcm::aes_gcm(aes_gcm&& other) noexcept :
round_keys_{},
rounds_(0),
key_bytes_(0),
valid_(false),
invocations_(0) {
    if (other.valid_) {
        aes_gcm_copy_bytes(round_keys_, other.round_keys_, sizeof(round_keys_));
        rounds_ = other.rounds_;
        key_bytes_ = other.key_bytes_;
        valid_ = true;
        invocations_ = other.invocations_;
    }
    memory_zero(other.round_keys_, sizeof(other.round_keys_));
    other.rounds_ = 0;
    other.key_bytes_ = 0;
    other.valid_ = false;
}

aes_gcm& aes_gcm::operator=(aes_gcm&& other) noexcept {
    if (this != &other) {
        memory_zero(round_keys_, sizeof(round_keys_));
        rounds_ = 0;
        key_bytes_ = 0;
        valid_ = false;
        invocations_ = 0;
        if (other.valid_) {
            aes_gcm_copy_bytes(round_keys_, other.round_keys_, sizeof(round_keys_));
            rounds_ = other.rounds_;
            key_bytes_ = other.key_bytes_;
            valid_ = true;
            invocations_ = other.invocations_;
        }
        memory_zero(other.round_keys_, sizeof(other.round_keys_));
        other.rounds_ = 0;
        other.key_bytes_ = 0;
        other.valid_ = false;
        other.invocations_ = 0;
    }
    return *this;
}

aes_gcm::~aes_gcm() { memory_zero(round_keys_, sizeof(round_keys_)); }

bool aes_gcm::is_valid() const noexcept { return valid_; }

size_t aes_gcm::key_size() const noexcept { return valid_ ? static_cast<size_t>(key_bytes_) : 0; }

byte_vector aes_gcm::encrypt(const_byte_view plaintext, const_byte_view nonce, const_byte_view aad, byte_t* tag,
                             const size_t tag_length) const {
    if (!valid_) {
        NEFORCE_THROW_EXCEPTION(value_exception("AES-GCM cipher is not initialized"));
    }
    if (nonce.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("AES-GCM nonce cannot be empty"));
    }
    if (tag == nullptr) {
        NEFORCE_THROW_EXCEPTION(value_exception("AES-GCM tag output pointer cannot be null"));
    }
    if (tag_length < 4 || tag_length > 16) {
        NEFORCE_THROW_EXCEPTION(value_exception("AES-GCM tag length must be between 4 and 16 bytes"));
    }
    if (static_cast<uint64_t>(plaintext.size()) > gcm_max_plaintext_bytes) {
        NEFORCE_THROW_EXCEPTION(value_exception("AES-GCM plaintext exceeds the 2^36-32 byte limit"));
    }
    if (invocations_ == gcm_max_invocations) {
        NEFORCE_THROW_EXCEPTION(value_exception("AES-GCM key invocation limit reached"));
    }

    byte_t h[16] = {};
    aes_gcm_encrypt_block(h, h, round_keys_, rounds_);

    byte_t j0[16];
    aes_gcm_derive_j0(j0, h, nonce);

    byte_vector ciphertext(plaintext.size());
    byte_t counter[16];
    aes_gcm_copy_bytes(counter, j0, 16);
    aes_gcm_inc32(counter);
    aes_gcm_ctr_xor(ciphertext.data(), plaintext.data(), plaintext.size(), counter, round_keys_, rounds_);

    byte_t full_tag[16];
    aes_gcm_compute_tag(full_tag, h, aad, const_byte_view{ciphertext.data(), ciphertext.size()}, j0, round_keys_,
                        rounds_);
    aes_gcm_copy_bytes(tag, full_tag, tag_length);
    ++invocations_;
    return ciphertext;
}

byte_vector aes_gcm::decrypt(const_byte_view ciphertext, const_byte_view nonce, const_byte_view aad,
                             const_byte_view tag) const {
    if (!valid_) {
        NEFORCE_THROW_EXCEPTION(value_exception("AES-GCM cipher is not initialized"));
    }
    if (nonce.empty()) {
        NEFORCE_THROW_EXCEPTION(value_exception("AES-GCM nonce cannot be empty"));
    }
    if (tag.size() < 4 || tag.size() > 16) {
        NEFORCE_THROW_EXCEPTION(value_exception("AES-GCM tag length must be between 4 and 16 bytes"));
    }
    if (static_cast<uint64_t>(ciphertext.size()) > gcm_max_plaintext_bytes) {
        NEFORCE_THROW_EXCEPTION(value_exception("AES-GCM ciphertext exceeds the 2^36-32 byte limit"));
    }

    byte_t h[16] = {};
    aes_gcm_encrypt_block(h, h, round_keys_, rounds_);

    byte_t j0[16];
    aes_gcm_derive_j0(j0, h, nonce);

    byte_vector plaintext(ciphertext.size());
    byte_t counter[16];
    aes_gcm_copy_bytes(counter, j0, 16);
    aes_gcm_inc32(counter);
    aes_gcm_ctr_xor(plaintext.data(), ciphertext.data(), ciphertext.size(), counter, round_keys_, rounds_);

    byte_t expected_tag[16];
    aes_gcm_compute_tag(expected_tag, h, aad, ciphertext, j0, round_keys_, rounds_);

    if (!aes_gcm_tag_equal(expected_tag, tag.data(), tag.size())) {
        if (!plaintext.empty()) {
            memory_zero(plaintext.data(), plaintext.size());
        }
        NEFORCE_THROW_EXCEPTION(value_exception("AES-GCM authentication failed"));
    }
    return plaintext;
}

NEFORCE_END_NAMESPACE__
