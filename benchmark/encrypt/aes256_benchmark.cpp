#include <benchmark/benchmark.h>
#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/encrypt/aes256.hpp>
#include <NeForce/core/memory/memory_view.hpp>

#ifdef NEFORCE_COMPILER_GCC
#    pragma GCC diagnostic ignored "-Wstringop-overread"
#endif

using namespace neforce;

namespace {
    enum class cipher_mode {
        ecb,
        cbc,
        gcm,
    };

    constexpr size_t block_size = 16;
    constexpr size_t gcm_tag_size = 16;
    constexpr size_t gcm_iv_size = 12;

    constexpr byte_t key[32] = {0x60, 0x3d, 0xeb, 0x10, 0x15, 0xca, 0x71, 0xbe, 0x2b, 0x73, 0xae,
                                0xf0, 0x85, 0x7d, 0x77, 0x81, 0x1f, 0x35, 0x2c, 0x07, 0x3b, 0x61,
                                0x08, 0xd7, 0x2d, 0x98, 0x10, 0xa3, 0x09, 0x14, 0xdf, 0xf4};
    constexpr byte_t iv[block_size] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
                                       0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f};
    constexpr byte_t aad[16] = {0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
                                0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f};

    void fill_plain(vector<byte_t>& data) {
        for (size_t i = 0; i < data.size(); ++i) {
            data[i] = static_cast<byte_t>((i * 131U + 17U) & 0xffU);
        }
    }

    const_byte_view view_of(const vector<byte_t>& data) { return data.view(); }
    const_byte_view view_of(const byte_t* data, const size_t size) { return const_byte_view(data, size); }

    byte_vector neforce_encrypt(const cipher_mode mode, const vector<byte_t>& plain, byte_t* tag) {
        const const_byte_view key_view = view_of(key, sizeof(key));
        switch (mode) {
            case cipher_mode::ecb: {
                return AES256::encrypt_ecb(view_of(plain), key_view);
            }
            case cipher_mode::cbc: {
                return AES256::encrypt_cbc(view_of(plain), key_view, view_of(iv, sizeof(iv)));
            }
            case cipher_mode::gcm: {
                return AES256::encrypt_gcm(view_of(plain), key_view, view_of(iv, gcm_iv_size),
                                           view_of(aad, sizeof(aad)), tag, gcm_tag_size);
            }
        }
        return {};
    }

    byte_vector neforce_decrypt(const cipher_mode mode, const vector<byte_t>& cipher, const byte_t* tag) {
        const const_byte_view key_view = view_of(key, sizeof(key));
        switch (mode) {
            case cipher_mode::ecb: {
                return AES256::decrypt_ecb(view_of(cipher), key_view);
            }
            case cipher_mode::cbc: {
                return AES256::decrypt_cbc(view_of(cipher), key_view, view_of(iv, sizeof(iv)));
            }
            case cipher_mode::gcm: {
                return AES256::decrypt_gcm(view_of(cipher), key_view, view_of(iv, gcm_iv_size),
                                           view_of(aad, sizeof(aad)), view_of(tag, gcm_tag_size), gcm_tag_size);
            }
        }
        return {};
    }

    void run_neforce(benchmark::State& state, const cipher_mode mode, const bool encrypt) {
        const size_t size = static_cast<size_t>(state.range(0));
        vector<byte_t> plain(size);
        fill_plain(plain);
        vector<byte_t> cipher;
        byte_t tag[gcm_tag_size] = {};
        if (!encrypt) {
            const byte_vector encrypted = neforce_encrypt(mode, plain, tag);
            cipher.resize(encrypted.size());
            for (size_t i = 0; i < encrypted.size(); ++i) {
                cipher[i] = encrypted[i];
            }
        }
        for (auto _: state) {
            if (encrypt) {
                byte_vector output = neforce_encrypt(mode, plain, tag);
                benchmark::DoNotOptimize(output.data());
                benchmark::DoNotOptimize(output.size());
            } else {
                byte_vector output = neforce_decrypt(mode, cipher, tag);
                benchmark::DoNotOptimize(output.data());
                benchmark::DoNotOptimize(output.size());
            }
        }
        state.SetBytesProcessed(static_cast<int64_t>(state.iterations()) * static_cast<int64_t>(size));
    }

    void apply_sizes(benchmark::Benchmark* benchmark) {
        for (const int size: {16, 64, 256, 1024, 8192, 65536}) {
            benchmark->Arg(size);
        }
    }

    void BM_NeForceEcbEncrypt(benchmark::State& state) { run_neforce(state, cipher_mode::ecb, true); }
    void BM_NeForceEcbDecrypt(benchmark::State& state) { run_neforce(state, cipher_mode::ecb, false); }
    void BM_NeForceCbcEncrypt(benchmark::State& state) { run_neforce(state, cipher_mode::cbc, true); }
    void BM_NeForceCbcDecrypt(benchmark::State& state) { run_neforce(state, cipher_mode::cbc, false); }
    void BM_NeForceGcmEncrypt(benchmark::State& state) { run_neforce(state, cipher_mode::gcm, true); }
    void BM_NeForceGcmDecrypt(benchmark::State& state) { run_neforce(state, cipher_mode::gcm, false); }
} // namespace

BENCHMARK(BM_NeForceEcbEncrypt)->Apply(apply_sizes)->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_NeForceEcbDecrypt)->Apply(apply_sizes)->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_NeForceCbcEncrypt)->Apply(apply_sizes)->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_NeForceCbcDecrypt)->Apply(apply_sizes)->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_NeForceGcmEncrypt)->Apply(apply_sizes)->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_NeForceGcmDecrypt)->Apply(apply_sizes)->Unit(benchmark::kMicrosecond);

BENCHMARK_MAIN();
