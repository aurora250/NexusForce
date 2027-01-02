#include "../../../../src/network/ssl/tls_crypto.hpp"
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <helper/vector_fixture.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    vector<vector<string>> load_rows(const string& name) {
        static const string root = test::fixture_root() + "/thirdparty/acvp/";
        const string text = test::read_text(root + name);
        vector<vector<string>> rows;
        for (const string& line: text.split_line(false)) {
            if (line.empty() || line[0] == '#') {
                continue;
            }
            rows.push_back(line.split('|', false));
        }
        return rows;
    }

    byte_vector bytes(const string& text) { return text.empty() ? byte_vector{} : test::hex_bytes(text); }

    tls_hash hash_of(const string& name) { return name == "SHA2-384" ? tls_hash::sha384 : tls_hash::sha256; }

    byte_vector concat(const byte_vector& first, const byte_vector& second) {
        byte_vector result = first;
        result.insert(result.end(), second.begin(), second.end());
        return result;
    }

    const vector<string>& require_row(const vector<string>& row, const size_t count, const string& id) {
        if (row.size() < count) {
            ADD_FAILURE() << "acvp row " << id.data() << " has " << row.size() << " columns, expected " << count;
        }
        return row;
    }

    void expect_bytes(const byte_vector& actual, const byte_vector& expected, const char* what) {
        ASSERT_EQ(actual.size(), expected.size()) << what;
        EXPECT_EQ(actual, expected) << what;
    }
} // namespace


TEST(AcvpTlsKdf, Tls12ExtendedMasterSecretAndKeyBlock) {
    const vector<vector<string>> rows = load_rows("tls12_kdf.tsv");
    ASSERT_GT(rows.size(), 70U);
    for (const vector<string>& raw: rows) {
        const vector<string>& row = require_row(raw, 9, raw.empty() ? string() : raw[0]);
        if (row.size() < 9) {
            continue;
        }
        SCOPED_TRACE(row[0].data());
        const tls_hash hash = hash_of(row[1]);
        const byte_vector pre_master = bytes(row[3]);
        const byte_vector session_hash = bytes(row[4]);
        const byte_vector client_random = bytes(row[5]);
        const byte_vector server_random = bytes(row[6]);
        const byte_vector expected_master = bytes(row[7]);
        const byte_vector expected_block = bytes(row[8]);
        const byte_vector master =
                tls12_prf(hash, pre_master.view(), "extended master secret", session_hash.view(), 48);
        expect_bytes(master, expected_master, "tls12 master secret");
        const byte_vector seed = concat(server_random, client_random);
        const size_t block_length = static_cast<size_t>(to_uint64(row[2].view())) / 8;
        expect_bytes(tls12_prf(hash, master.view(), "key expansion", seed.view(), block_length), expected_block,
                     "tls12 key block");
    }
}

TEST(AcvpTlsKdf, Tls13Rfc8446KeySchedule) {
    const vector<vector<string>> rows = load_rows("tls13_kdf.tsv");
    ASSERT_GT(rows.size(), 240U);
    for (const vector<string>& raw: rows) {
        const vector<string>& row = require_row(raw, 17, raw.empty() ? string() : raw[0]);
        if (row.size() < 17) {
            continue;
        }
        SCOPED_TRACE(row[0].data());
        const tls_hash hash = hash_of(row[1]);
        const byte_vector zero(tls_hash_size(hash), 0);
        byte_vector psk = bytes(row[3]);
        byte_vector dhe = bytes(row[4]);
        if (psk.empty()) {
            psk = zero;
        }
        if (dhe.empty()) {
            dhe = zero;
        }
        const byte_vector hello_client = bytes(row[5]);
        const byte_vector hello_server = bytes(row[6]);
        const byte_vector finished_client = bytes(row[7]);
        const byte_vector finished_server = bytes(row[8]);
        const byte_vector early_secret = tls_hkdf_extract(hash, zero.view(), psk.view());
        expect_bytes(tls13_derive_secret(hash, early_secret.view(), "c e traffic", hello_client.view()), bytes(row[9]),
                     "client early traffic secret");
        expect_bytes(tls13_derive_secret(hash, early_secret.view(), "e exp master", hello_client.view()),
                     bytes(row[10]), "early exporter master secret");
        const byte_vector derived_early = tls13_derive_secret(hash, early_secret.view(), "derived", const_byte_view{});
        const byte_vector handshake_secret = tls_hkdf_extract(hash, derived_early.view(), dhe.view());
        const byte_vector transcript_hello = concat(hello_client, hello_server);
        expect_bytes(tls13_derive_secret(hash, handshake_secret.view(), "c hs traffic", transcript_hello.view()),
                     bytes(row[11]), "client handshake traffic secret");
        expect_bytes(tls13_derive_secret(hash, handshake_secret.view(), "s hs traffic", transcript_hello.view()),
                     bytes(row[12]), "server handshake traffic secret");
        const byte_vector derived_handshake =
                tls13_derive_secret(hash, handshake_secret.view(), "derived", const_byte_view{});
        const byte_vector master_secret = tls_hkdf_extract(hash, derived_handshake.view(), zero.view());
        const byte_vector transcript_server_finished = concat(transcript_hello, finished_server);
        expect_bytes(tls13_derive_secret(hash, master_secret.view(), "c ap traffic", transcript_server_finished.view()),
                     bytes(row[13]), "client application traffic secret");
        expect_bytes(tls13_derive_secret(hash, master_secret.view(), "s ap traffic", transcript_server_finished.view()),
                     bytes(row[14]), "server application traffic secret");
        expect_bytes(tls13_derive_secret(hash, master_secret.view(), "exp master", transcript_server_finished.view()),
                     bytes(row[15]), "exporter master secret");
        const byte_vector transcript_client_finished = concat(transcript_server_finished, finished_client);
        expect_bytes(tls13_derive_secret(hash, master_secret.view(), "res master", transcript_client_finished.view()),
                     bytes(row[16]), "resumption master secret");
    }
}
