#include "vec_crypto_util.hpp"
#include <NeForce/core/crypto/asn1.hpp>
#include <NeForce/core/crypto/pem.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    string text_of(const byte_vector& data) { return string(reinterpret_cast<const char*>(data.data()), data.size()); }

    bool walk(der_reader& reader, vector<string>& leaves, size_t& max_depth, const size_t depth) {
        while (!reader.empty()) {
            asn1_element element;
            if (!reader.next(element)) {
                return false;
            }
            if (!element.constructed) {
                leaves.push_back(veccrypto::to_hex(element.value));
                max_depth = max_depth < depth ? depth : max_depth;
                continue;
            }
            if (!reader.enter(element)) {
                return false;
            }
            if (!walk(reader, leaves, max_depth, depth + 1)) {
                return false;
            }
            if (!reader.leave()) {
                return false;
            }
        }
        return true;
    }
} // namespace


TEST(DerReaderDifferentialTest, PythonGeneratedTlvCases) {
    const vector<veccrypto::table_row> rows = veccrypto::load_table("tests/resource/vectors/asn1/asn1_tlv.tsv");
    ASSERT_FALSE(rows.empty());
    size_t accepted = 0;
    size_t rejected = 0;
    for (const veccrypto::table_row& row: rows) {
        SCOPED_TRACE(row.text.substr(0, 100).data());
        const byte_vector der = veccrypto::hex(row.at(0));
        const bool expect = row.at(1) == "1";
        der_reader reader(der.view());
        asn1_element element{};
        if (!expect) {
            EXPECT_FALSE(reader.next(element));
            ++rejected;
            continue;
        }
        ASSERT_TRUE(reader.next(element));
        EXPECT_TRUE(reader.empty());
        EXPECT_EQ(static_cast<size_t>(element.tag), static_cast<size_t>(to_uint64(row.at(2).view())));
        EXPECT_EQ(element.constructed, row.at(3) == "1");
        EXPECT_EQ(element.header_size, static_cast<size_t>(to_uint64(row.at(4).view())));
        EXPECT_EQ(veccrypto::to_hex(element.value), row.at(5));
        EXPECT_EQ(static_cast<size_t>(element.tag_class), static_cast<size_t>(to_uint64(row.at(6).view())));
        EXPECT_EQ(static_cast<size_t>(element.tag_number), static_cast<size_t>(to_uint64(row.at(7).view())));
        EXPECT_EQ(element.raw.size(), element.header_size + element.value.size());
        ++accepted;
    }
    EXPECT_GT(accepted, 30U);
    EXPECT_GT(rejected, 10U);
}

TEST(DerReaderDifferentialTest, NestedTraversalAndDepthLimit) {
    const vector<veccrypto::table_row> rows = veccrypto::load_table("tests/resource/vectors/asn1/asn1_nested.tsv");
    ASSERT_FALSE(rows.empty());
    for (const veccrypto::table_row& row: rows) {
        SCOPED_TRACE(row.text.substr(0, 80).data());
        const byte_vector der = veccrypto::hex(row.at(0));
        der_reader reader(der.view());
        asn1_element top{};
        ASSERT_TRUE(reader.next(top));
        ASSERT_TRUE(reader.enter(top));
        vector<string> leaves;
        size_t max_depth = 0;
        const bool complete = walk(reader, leaves, max_depth, 0);
        EXPECT_EQ(complete, row.at(1) == "1");
        if (row.at(1) == "1") {
            string joined;
            for (const string& leaf: leaves) {
                if (!joined.empty()) {
                    joined.push_back(',');
                }
                joined += leaf;
            }
            EXPECT_EQ(joined, row.at(2));
            EXPECT_EQ(max_depth, static_cast<size_t>(to_uint64(row.at(3).view())));
        } else {
            EXPECT_EQ(leaves.size(), 0U);
            EXPECT_EQ(max_depth, 0U);
        }
    }
}

TEST(DerWriterDifferentialTest, MatchesPythonDerEncoding) {
    const vector<veccrypto::table_row> rows = veccrypto::load_table("tests/resource/vectors/asn1/asn1_writer.tsv");
    ASSERT_FALSE(rows.empty());
    for (const veccrypto::table_row& row: rows) {
        SCOPED_TRACE(row.text.substr(0, 80).data());
        const string& kind = row.at(0);
        const byte_vector value = veccrypto::hex(row.at(1));
        der_writer writer;
        if (kind == "integer") {
            writer.write_integer(bigint::from_bytes(value.view()));
        } else if (kind == "octet") {
            writer.write_octet_string(value.view());
        } else if (kind == "bit") {
            const auto unused = static_cast<uint8_t>(to_uint64(row.at(2).view()));
            writer.write_bit_string(value.view(), unused);
        } else if (kind == "oid") {
            writer.write_oid(value.view());
        } else {
            ADD_FAILURE() << "unknown writer op";
            continue;
        }
        EXPECT_EQ(veccrypto::to_hex(writer.finish()), row.at(kind == "bit" ? 3 : 2));
    }
}

TEST(DerWriterDifferentialTest, SequenceRoundTripAndErrors) {
    der_writer writer;
    writer.begin_sequence();
    writer.write_integer(bigint(0));
    writer.write_integer(bigint(127));
    writer.write_integer(bigint(128));
    writer.write_octet_string(const_byte_view());
    writer.begin_sequence();
    writer.write_bit_string(const_byte_view(), 0);
    writer.end_sequence();
    writer.end_sequence();
    const byte_vector der = writer.finish();
    const string expected = "3011"
                            "020100"
                            "02017f"
                            "02020080"
                            "0400"
                            "3003"
                            "030100";
    EXPECT_EQ(veccrypto::to_hex(der), expected);
    der_reader reader(der.view());
    asn1_element element{};
    ASSERT_TRUE(reader.next(element));
    EXPECT_EQ(element.tag, asn1_tag::sequence);
    EXPECT_TRUE(reader.empty());
    der_writer unbalanced;
    unbalanced.begin_sequence();
    EXPECT_THROW(static_cast<void>(unbalanced.finish()), value_exception);
    der_writer extra;
    EXPECT_THROW(extra.end_sequence(), value_exception);
    der_writer bits;
    EXPECT_THROW(bits.write_bit_string(const_byte_view(), 8), value_exception);
    der_writer empty_bits;
    EXPECT_THROW(empty_bits.write_bit_string(const_byte_view(), 1), value_exception);
}

TEST(OidDifferentialTest, PythonGeneratedEncodings) {
    const vector<veccrypto::table_row> rows = veccrypto::load_table("tests/resource/vectors/asn1/asn1_oid.tsv");
    ASSERT_FALSE(rows.empty());
    size_t accepted = 0;
    size_t rejected = 0;
    for (const veccrypto::table_row& row: rows) {
        SCOPED_TRACE(row.text.substr(0, 80).data());
        const byte_vector encoded = veccrypto::hex(row.at(0));
        const optional<oid> parsed = oid::parse(encoded.view());
        if (row.at(1) == "0") {
            EXPECT_FALSE(parsed.has_value());
            ++rejected;
            continue;
        }
        ASSERT_TRUE(parsed.has_value());
        EXPECT_EQ(parsed->to_string(), row.at(2));
        EXPECT_EQ(veccrypto::to_hex(parsed->encoded()), row.at(0));
        ++accepted;
    }
    EXPECT_GT(accepted, 10U);
    EXPECT_GT(rejected, 4U);
    const optional<oid> first = oid::parse(veccrypto::hex("550403").view());
    const optional<oid> second = oid::parse(veccrypto::hex("550403").view());
    const optional<oid> other = oid::parse(veccrypto::hex("550404").view());
    ASSERT_TRUE(first && second && other);
    EXPECT_TRUE(first->equals(*second));
    EXPECT_FALSE(first->equals(*other));
}

TEST(PemDifferentialTest, PythonGeneratedBlocks) {
    const vector<veccrypto::table_row> rows = veccrypto::load_table("tests/resource/vectors/pem/pem_cases.tsv");
    ASSERT_FALSE(rows.empty());
    size_t accepted = 0;
    size_t rejected = 0;
    for (const veccrypto::table_row& row: rows) {
        SCOPED_TRACE(row.at(0).data());
        const string text = text_of(veccrypto::hex(row.at(1)));
        const optional<pem_block> block = pem_decode(text.view());
        if (row.at(2) == "0") {
            EXPECT_FALSE(block.has_value());
            ++rejected;
            continue;
        }
        ASSERT_TRUE(block.has_value());
        EXPECT_EQ(block->label, row.at(3));
        EXPECT_EQ(veccrypto::to_hex(block->der), row.at(4));
        ++accepted;
    }
    EXPECT_GT(accepted, 8U);
    EXPECT_GT(rejected, 6U);
}

TEST(PemDifferentialTest, DecodeNextWalksMultipleBlocks) {
    const vector<veccrypto::table_row> rows = veccrypto::load_table("tests/resource/vectors/pem/pem_multi.tsv");
    ASSERT_FALSE(rows.empty());
    for (const veccrypto::table_row& row: rows) {
        SCOPED_TRACE(row.text.substr(0, 80).data());
        const string text = text_of(veccrypto::hex(row.at(0)));
        string_view cursor = text.view();
        const optional<pem_block> first = pem_decode_next(cursor);
        ASSERT_TRUE(first.has_value());
        EXPECT_EQ(first->label, row.at(1));
        EXPECT_EQ(veccrypto::to_hex(first->der), row.at(2));
        if (row.at(3).empty()) {
            EXPECT_FALSE(pem_decode_next(cursor).has_value());
        } else {
            const optional<pem_block> second = pem_decode_next(cursor);
            ASSERT_TRUE(second.has_value());
            EXPECT_EQ(second->label, row.at(3));
            EXPECT_EQ(veccrypto::to_hex(second->der), row.at(4));
        }
    }
}

TEST(PemDifferentialTest, EncodeMatchesReferenceAndValidatesLabels) {
    const vector<veccrypto::table_row> rows = veccrypto::load_table("tests/resource/vectors/pem/pem_encode.tsv");
    ASSERT_FALSE(rows.empty());
    for (const veccrypto::table_row& row: rows) {
        SCOPED_TRACE(row.text.substr(0, 60).data());
        const string label = text_of(veccrypto::hex(row.at(0)));
        if (row.at(2).empty()) {
            EXPECT_THROW(static_cast<void>(pem_encode(label.view(), const_byte_view())), value_exception);
            continue;
        }
        const byte_vector der = veccrypto::hex(row.at(1));
        const string encoded = pem_encode(label.view(), der.view());
        EXPECT_EQ(veccrypto::to_hex(byte_vector(reinterpret_cast<const byte_t*>(encoded.data()), encoded.size())),
                  row.at(2));
        const optional<pem_block> roundtrip = pem_decode(string_view(encoded.data(), encoded.size()));
        ASSERT_TRUE(roundtrip.has_value());
        EXPECT_EQ(roundtrip->label, label);
        EXPECT_EQ(veccrypto::to_hex(roundtrip->der), veccrypto::to_hex(der));
    }
}
