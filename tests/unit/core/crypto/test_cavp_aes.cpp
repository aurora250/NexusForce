#include <NeForce/core/encrypt/aes128.hpp>
#include <NeForce/core/encrypt/aes256.hpp>
#include <helper/vector_fixture.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    byte_vector parse_hex(const string& text) { return text.empty() ? byte_vector{} : test::hex_bytes(text); }

    bool split_field(const string& line, string& key, string& value) {
        const size_t separator = line.find('=');
        if (separator == string::npos) {
            return false;
        }
        key = line.substr(0, separator).trim();
        value = line.substr(separator + 1).trim();
        return true;
    }

    struct aes_case {
        string count;
        string key;
        string iv;
        string plaintext;
        string ciphertext;
        bool encrypt{true};
    };

    vector<aes_case> load_aes_cases(const string& path) {
        const string text = test::read_text(path);
        vector<aes_case> records;
        aes_case current;
        bool have_record = false;
        bool encrypt = true;
        auto flush = [&] {
            if (have_record) {
                records.push_back(current);
                current = aes_case{};
                have_record = false;
            }
        };
        for (const string& raw_line: text.split_line(false)) {
            const string line = raw_line.trim();
            if (line.empty() || line[0] == '#') {
                continue;
            }
            if (line == "[ENCRYPT]") {
                flush();
                encrypt = true;
                continue;
            }
            if (line == "[DECRYPT]") {
                flush();
                encrypt = false;
                continue;
            }
            if (line[0] == '[') {
                continue;
            }
            string key;
            string value;
            if (!split_field(line, key, value)) {
                continue;
            }
            if (key == "COUNT") {
                flush();
                have_record = true;
                current.encrypt = encrypt;
                current.count = value;
            } else if (key == "KEY") {
                current.key = value;
            } else if (key == "IV") {
                current.iv = value;
            } else if (key == "PLAINTEXT") {
                current.plaintext = value;
            } else if (key == "CIPHERTEXT") {
                current.ciphertext = value;
            }
        }
        flush();
        return records;
    }

    enum class aes_mode {
        ecb,
        cbc
    };

    struct aes_file {
        const char* name;
        aes_mode mode;
        size_t key_bits;
        size_t count;
    };

    void run_aes_group(const char* group, const vector<aes_file>& files, size_t expected_total) {
        static const string root = test::fixture_root() + "/thirdparty/cavp/aes/";
        size_t checked = 0;
        for (const aes_file& file: files) {
            const string path = root + group + "/" + file.name;
            SCOPED_TRACE(path.data());
            const vector<aes_case> cases = load_aes_cases(path);
            ASSERT_EQ(cases.size(), file.count);
            for (const aes_case& test_case: cases) {
                const string trace = string(file.name) + "#" + test_case.count;
                SCOPED_TRACE(trace.data());
                const byte_vector key = parse_hex(test_case.key);
                const byte_vector iv = parse_hex(test_case.iv);
                const byte_vector input = parse_hex(test_case.encrypt ? test_case.plaintext : test_case.ciphertext);
                const byte_vector expected = parse_hex(test_case.encrypt ? test_case.ciphertext : test_case.plaintext);
                byte_vector actual;
                if (file.mode == aes_mode::cbc) {
                    actual = test_case.encrypt ? AES256::encrypt_cbc(input.view(), key.view(), iv.view())
                                               : AES256::decrypt_cbc(input.view(), key.view(), iv.view());
                } else if (file.key_bits == 128) {
                    actual = test_case.encrypt ? AES128::encrypt_ecb(input.view(), key.view())
                                               : AES128::decrypt_ecb(input.view(), key.view());
                } else {
                    actual = test_case.encrypt ? AES256::encrypt_ecb(input.view(), key.view())
                                               : AES256::decrypt_ecb(input.view(), key.view());
                }
                test::expect_bytes(actual, expected, "CAVP AES");
                ++checked;
            }
        }
        EXPECT_EQ(checked, expected_total);
    }

    byte_vector encrypt_block(const aes_file& file, const byte_vector& block, const byte_vector& key,
                              const byte_vector& iv) {
        if (file.mode == aes_mode::cbc) {
            return AES256::encrypt_cbc(block.view(), key.view(), iv.view());
        }
        return file.key_bits == 128 ? AES128::encrypt_ecb(block.view(), key.view())
                                    : AES256::encrypt_ecb(block.view(), key.view());
    }

    byte_vector decrypt_block(const aes_file& file, const byte_vector& block, const byte_vector& key,
                              const byte_vector& iv) {
        if (file.mode == aes_mode::cbc) {
            return AES256::decrypt_cbc(block.view(), key.view(), iv.view());
        }
        return file.key_bits == 128 ? AES128::decrypt_ecb(block.view(), key.view())
                                    : AES256::decrypt_ecb(block.view(), key.view());
    }

    void run_mct_section(const aes_file& file, const vector<aes_case>& records, const bool encrypt, size_t& checked) {
        ASSERT_FALSE(records.empty());
        byte_vector key = parse_hex(records[0].key);
        byte_vector current = parse_hex(encrypt ? records[0].plaintext : records[0].ciphertext);
        byte_vector iv = file.mode == aes_mode::cbc ? parse_hex(records[0].iv) : byte_vector{};
        for (const aes_case& record: records) {
            const string trace = string(file.name) + (encrypt ? " encrypt#" : " decrypt#") + record.count;
            SCOPED_TRACE(trace.data());
            test::expect_bytes(key, parse_hex(record.key), "CAVP AES MCT key");
            if (file.mode == aes_mode::cbc) {
                test::expect_bytes(iv, parse_hex(record.iv), "CAVP AES MCT IV");
            }
            test::expect_bytes(current, parse_hex(encrypt ? record.plaintext : record.ciphertext),
                               "CAVP AES MCT input");
            byte_vector last;
            byte_vector second_last;
            if (file.mode == aes_mode::cbc) {
                byte_vector block = current;
                byte_vector chain_iv = iv;
                for (size_t iteration = 0; iteration < 1000; ++iteration) {
                    const byte_vector out = encrypt ? encrypt_block(file, block, key, chain_iv)
                                                    : decrypt_block(file, block, key, chain_iv);
                    const byte_vector next = iteration == 0 ? iv : last;
                    const byte_vector previous_ciphertext = block;
                    second_last = last;
                    last = out;
                    block = next;
                    chain_iv = encrypt ? out : previous_ciphertext;
                }
            } else {
                byte_vector block = current;
                for (size_t iteration = 0; iteration < 1000; ++iteration) {
                    const byte_vector out =
                            encrypt ? encrypt_block(file, block, key, iv) : decrypt_block(file, block, key, iv);
                    second_last = last;
                    last = out;
                    block = out;
                }
            }
            test::expect_bytes(last, parse_hex(encrypt ? record.ciphertext : record.plaintext), "CAVP AES MCT output");
            byte_vector key_update = last;
            if (file.key_bits == 256) {
                key_update = second_last;
                key_update.insert(key_update.end(), last.begin(), last.end());
            }
            for (size_t index = 0; index < key.size(); ++index) {
                key[index] = static_cast<byte_t>(key[index] ^ key_update[index]);
            }
            if (file.mode == aes_mode::cbc) {
                current = second_last;
                iv = last;
            } else {
                current = last;
            }
            ++checked;
        }
    }

    void run_mct_file(const aes_file& file, size_t& checked) {
        const string path = test::fixture_root() + "/thirdparty/cavp/aes/MCT/" + file.name;
        SCOPED_TRACE(path.data());
        const vector<aes_case> records = load_aes_cases(path);
        ASSERT_EQ(records.size(), file.count);
        vector<aes_case> encrypt_records;
        vector<aes_case> decrypt_records;
        for (const aes_case& record: records) {
            (record.encrypt ? encrypt_records : decrypt_records).push_back(record);
        }
        ASSERT_EQ(encrypt_records.size(), 100U);
        ASSERT_EQ(decrypt_records.size(), 100U);
        run_mct_section(file, encrypt_records, true, checked);
        run_mct_section(file, decrypt_records, false, checked);
    }
} // namespace


TEST(CavpAes, Kat) {
    run_aes_group("KAT",
                  {{"ECBGFSbox128.rsp", aes_mode::ecb, 128, 14},
                   {"ECBGFSbox256.rsp", aes_mode::ecb, 256, 10},
                   {"ECBKeySbox128.rsp", aes_mode::ecb, 128, 42},
                   {"ECBKeySbox256.rsp", aes_mode::ecb, 256, 32},
                   {"ECBVarKey128.rsp", aes_mode::ecb, 128, 256},
                   {"ECBVarKey256.rsp", aes_mode::ecb, 256, 512},
                   {"ECBVarTxt128.rsp", aes_mode::ecb, 128, 256},
                   {"ECBVarTxt256.rsp", aes_mode::ecb, 256, 256},
                   {"CBCGFSbox256.rsp", aes_mode::cbc, 256, 10},
                   {"CBCKeySbox256.rsp", aes_mode::cbc, 256, 32},
                   {"CBCVarKey256.rsp", aes_mode::cbc, 256, 512},
                   {"CBCVarTxt256.rsp", aes_mode::cbc, 256, 256}},
                  2188U);
}

TEST(CavpAes, Mmt) {
    run_aes_group("MMT",
                  {{"ECBMMT128.rsp", aes_mode::ecb, 128, 20},
                   {"ECBMMT256.rsp", aes_mode::ecb, 256, 20},
                   {"CBCMMT256.rsp", aes_mode::cbc, 256, 20}},
                  60U);
}

TEST(CavpAes, Mct) {
    size_t checked = 0;
    run_mct_file({"ECBMCT128.rsp", aes_mode::ecb, 128, 200}, checked);
    run_mct_file({"ECBMCT256.rsp", aes_mode::ecb, 256, 200}, checked);
    run_mct_file({"CBCMCT256.rsp", aes_mode::cbc, 256, 200}, checked);
    EXPECT_EQ(checked, 600U);
}
