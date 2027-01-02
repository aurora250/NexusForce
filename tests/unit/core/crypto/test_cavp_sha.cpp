#include <NeForce/core/algorithm/shift.hpp>
#include <NeForce/core/crypto/digest.hpp>
#include <NeForce/core/hash/sha1.hpp>
#include <NeForce/core/hash/sha256.hpp>
#include <NeForce/core/hash/sha384.hpp>
#include <NeForce/core/hash/sha512.hpp>
#include <NeForce/core/string/to_numerics.hpp>
#include <NeForce/core/string/to_string.hpp>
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

    struct sha_message_case {
        uint64_t bit_length;
        string message_hex;
        string digest_hex;
    };

    vector<sha_message_case> load_sha_messages(const string& relative) {
        const string text = test::read_text(test::fixture_root() + "/thirdparty/cavp/sha/" + relative);
        vector<sha_message_case> cases;
        bool have_length = false;
        uint64_t bit_length = 0;
        string message_hex;
        for (const string& raw_line: text.split_line(false)) {
            const string line = raw_line.trim();
            if (line.empty() || line[0] == '#' || line[0] == '[') {
                continue;
            }
            string key;
            string value;
            if (!split_field(line, key, value)) {
                continue;
            }
            if (key == "Len") {
                bit_length = to_uint64(value.view());
                have_length = true;
            } else if (key == "Msg") {
                message_hex = value;
            } else if (key == "MD") {
                if (have_length) {
                    cases.push_back({bit_length, message_hex, value});
                }
                have_length = false;
                message_hex.clear();
            }
        }
        return cases;
    }

    struct sha_monte_file {
        byte_vector seed;
        vector<string> expected;
    };

    sha_monte_file load_sha_monte(const string& relative) {
        const string text = test::read_text(test::fixture_root() + "/thirdparty/cavp/sha/" + relative);
        sha_monte_file result;
        for (const string& raw_line: text.split_line(false)) {
            const string line = raw_line.trim();
            if (line.empty() || line[0] == '#' || line[0] == '[') {
                continue;
            }
            string key;
            string value;
            if (!split_field(line, key, value)) {
                continue;
            }
            if (key == "Seed") {
                result.seed = parse_hex(value);
            } else if (key == "MD") {
                result.expected.push_back(value);
            }
        }
        return result;
    }

    byte_vector hash_of(const digest_algorithm algorithm, const const_byte_view data) {
        switch (algorithm) {
            case digest_algorithm::sha1:
                return SHA1::hash(data);
            case digest_algorithm::sha256:
                return SHA256::hash(data);
            case digest_algorithm::sha384:
                return SHA384::hash(data);
            case digest_algorithm::sha512:
                return SHA512::hash(data);
            default:
                return {};
        }
    }

    struct sha_file {
        const char* name;
        digest_algorithm algorithm;
        size_t count;
    };
} // namespace


TEST(CavpSha, ShortMsgAndLongMsg) {
    const vector<sha_file> files{{"SHA1ShortMsg.rsp", digest_algorithm::sha1, 65},
                                 {"SHA1LongMsg.rsp", digest_algorithm::sha1, 64},
                                 {"SHA256ShortMsg.rsp", digest_algorithm::sha256, 65},
                                 {"SHA256LongMsg.rsp", digest_algorithm::sha256, 64},
                                 {"SHA384ShortMsg.rsp", digest_algorithm::sha384, 129},
                                 {"SHA384LongMsg.rsp", digest_algorithm::sha384, 128},
                                 {"SHA512ShortMsg.rsp", digest_algorithm::sha512, 129},
                                 {"SHA512LongMsg.rsp", digest_algorithm::sha512, 128}};
    size_t checked = 0;
    for (const sha_file& file: files) {
        const vector<sha_message_case> cases = load_sha_messages(file.name);
        ASSERT_EQ(cases.size(), file.count) << file.name;
        for (const sha_message_case& test_case: cases) {
            const string trace = string(file.name) + " Len=" + to_string(test_case.bit_length);
            SCOPED_TRACE(trace.data());
            ++checked;
            if (test_case.bit_length % 8 != 0) {
                ADD_FAILURE() << "non-byte-aligned CAVP SHA case";
                continue;
            }
            const size_t expected_bytes = static_cast<size_t>(test_case.bit_length / 8);
            const byte_vector raw = parse_hex(test_case.message_hex);
            if (raw.size() < expected_bytes) {
                ADD_FAILURE() << "message shorter than Len";
                continue;
            }
            const byte_vector message(raw.begin(), raw.begin() + static_cast<ptrdiff_t>(expected_bytes));
            const byte_vector expected = parse_hex(test_case.digest_hex);
            test::expect_bytes(hash_of(file.algorithm, message.view()), expected, "CAVP SHA");
        }
    }
    EXPECT_EQ(checked, 772U);
}

TEST(CavpSha, MonteCarlo) {
    const vector<sha_file> files{{"SHA1Monte.rsp", digest_algorithm::sha1, 100},
                                 {"SHA256Monte.rsp", digest_algorithm::sha256, 100},
                                 {"SHA384Monte.rsp", digest_algorithm::sha384, 100},
                                 {"SHA512Monte.rsp", digest_algorithm::sha512, 100}};
    size_t checked = 0;
    for (const sha_file& file: files) {
        const sha_monte_file data = load_sha_monte(file.name);
        ASSERT_EQ(data.expected.size(), file.count) << file.name;
        ASSERT_FALSE(data.seed.empty()) << file.name;
        const size_t digest_size = data.seed.size();
        byte_vector digest = data.seed;
        for (size_t count = 0; count < data.expected.size(); ++count) {
            const string trace = to_string(count);
            SCOPED_TRACE(trace.data());
            byte_vector previous = digest;
            byte_vector middle = digest;
            byte_vector current = digest;
            byte_vector input(3 * digest_size);
            for (size_t iteration = 0; iteration < 1000; ++iteration) {
                copy(previous.begin(), previous.end(), input.begin());
                copy(middle.begin(), middle.end(), input.begin() + static_cast<ptrdiff_t>(digest_size));
                copy(current.begin(), current.end(), input.begin() + static_cast<ptrdiff_t>(2 * digest_size));
                byte_vector next = hash_of(file.algorithm, input.view());
                previous = middle;
                middle = current;
                current = next;
            }
            digest = current;
            const byte_vector expected = parse_hex(data.expected[count]);
            test::expect_bytes(digest, expected, "CAVP SHA Monte");
            ++checked;
        }
    }
    EXPECT_EQ(checked, 400U);
}
