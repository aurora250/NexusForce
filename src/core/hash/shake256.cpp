#include <NeForce/core/hash/shake256.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
NEFORCE_BEGIN_NAMESPACE__

namespace {
    constexpr size_t SHAKE256_RATE = 136;
    constexpr size_t KECCAK_ROUNDS = 24;

    constexpr uint64_t KECCAK_ROUND_CONSTANT[KECCAK_ROUNDS] = {
            0x0000000000000001ULL, 0x0000000000008082ULL, 0x800000000000808aULL, 0x8000000080008000ULL,
            0x000000000000808bULL, 0x0000000080000001ULL, 0x8000000080008081ULL, 0x8000000000008009ULL,
            0x000000000000008aULL, 0x0000000000000088ULL, 0x0000000080008009ULL, 0x000000008000000aULL,
            0x000000008000808bULL, 0x800000000000008bULL, 0x8000000000008089ULL, 0x8000000000008003ULL,
            0x8000000000008002ULL, 0x8000000000000080ULL, 0x000000000000800aULL, 0x800000008000000aULL,
            0x8000000080008081ULL, 0x8000000000008080ULL, 0x0000000080000001ULL, 0x8000000080008008ULL};

    constexpr uint32_t KECCAK_ROTATION[25] = {0,  1,  62, 28, 27, 36, 44, 6,  55, 20, 3,  10, 43,
                                              25, 39, 41, 45, 15, 21, 8,  18, 2,  61, 56, 14};

    constexpr uint64_t keccak_rotate_left(const uint64_t value, const uint32_t count) noexcept {
        return (value << count) | (value >> ((64U - count) & 63U));
    }

    struct stack_scrubber {
        void* data;
        size_t size;

        ~stack_scrubber() noexcept { memory_zero(data, size); }
    };

    void keccak_f1600(uint64_t state[25]) noexcept {
        uint64_t columns[5];
        uint64_t permuted[25];
        const stack_scrubber columns_scrubber{columns, sizeof(columns)};
        const stack_scrubber permuted_scrubber{permuted, sizeof(permuted)};
        for (size_t round = 0; round < KECCAK_ROUNDS; ++round) {
            for (size_t x = 0; x < 5; ++x) {
                columns[x] = state[x] ^ state[x + 5] ^ state[x + 10] ^ state[x + 15] ^ state[x + 20];
            }
            for (size_t x = 0; x < 5; ++x) {
                const uint64_t delta = columns[(x + 4) % 5] ^ keccak_rotate_left(columns[(x + 1) % 5], 1);
                for (size_t y = 0; y < 5; ++y) {
                    state[x + 5 * y] ^= delta;
                }
            }

            for (size_t y = 0; y < 5; ++y) {
                for (size_t x = 0; x < 5; ++x) {
                    const size_t lane = x + 5 * y;
                    permuted[y + 5 * ((2 * x + 3 * y) % 5)] = keccak_rotate_left(state[lane], KECCAK_ROTATION[lane]);
                }
            }

            for (size_t y = 0; y < 5; ++y) {
                for (size_t x = 0; x < 5; ++x) {
                    state[x + 5 * y] =
                            permuted[x + 5 * y] ^ ((~permuted[(x + 1) % 5 + 5 * y]) & permuted[(x + 2) % 5 + 5 * y]);
                }
            }
            state[0] ^= KECCAK_ROUND_CONSTANT[round];
        }
    }

    void xor_block(uint64_t state[25], const byte_t* block) noexcept {
        for (size_t i = 0; i < SHAKE256_RATE; ++i) {
            state[i / 8] ^= static_cast<uint64_t>(block[i]) << (8 * (i % 8));
        }
    }
} // namespace


byte_vector SHAKE256::hash(const const_byte_view data, const size_t output_length) {
    uint64_t state[25] = {};
    const stack_scrubber state_scrubber{state, sizeof(state)};
    size_t offset = 0;
    while (data.size() - offset >= SHAKE256_RATE) {
        xor_block(state, data.data() + offset);
        keccak_f1600(state);
        offset += SHAKE256_RATE;
    }

    byte_t block[SHAKE256_RATE] = {};
    const stack_scrubber block_scrubber{block, sizeof(block)};
    const size_t remaining = data.size() - offset;
    for (size_t i = 0; i < remaining; ++i) {
        block[i] = data[offset + i];
    }
    block[remaining] ^= 0x1F;
    block[SHAKE256_RATE - 1] ^= 0x80;
    xor_block(state, block);
    keccak_f1600(state);

    byte_vector result(output_length);
    size_t written = 0;
    while (written < output_length) {
        const size_t chunk = output_length - written < SHAKE256_RATE ? output_length - written : SHAKE256_RATE;
        for (size_t i = 0; i < chunk; ++i) {
            result[written + i] = static_cast<byte_t>((state[i / 8] >> (8 * (i % 8))) & 0xFF);
        }
        written += chunk;
        if (written < output_length) {
            keccak_f1600(state);
        }
    }
    return result;
}

string SHAKE256::hash_hex(const const_byte_view data, const size_t output_length) {
    return to_hex(hash(data, output_length));
}

NEFORCE_END_NAMESPACE__
