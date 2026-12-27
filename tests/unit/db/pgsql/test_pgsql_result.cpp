#include <NeForce/db/pgsql/pgsql_connect.hpp>
#include <NeForce/db/pgsql/pgsql_result.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_SUPPORT_POSTGRESQL
#    include <libpq-fe.h>
using namespace neforce;

namespace {
    ::PGresult* make_pg_result() {
        static char n0[] = "id";
        static char n1[] = "flag";
        static char n2[] = "small";
        static char n3[] = "huge";
        static char n4[] = "ratio";
        static char n5[] = "name";
        static char n6[] = "flags";
        static char n7[] = "hexblob";
        static char n8[] = "rawblob";
        static char n9[] = "day";
        static char n10[] = "clock";
        static char n11[] = "stamp";
        static char n12[] = "epoch";
        static char n13[] = "nullval";
        char* names[14] = {n0, n1, n2, n3, n4, n5, n6, n7, n8, n9, n10, n11, n12, n13};
        const Oid types[14] = {23, 16, 21, 20, 701, 25, 1560, 17, 17, 1082, 1083, 1114, 1114, 25};
        const int sizes[14] = {4, 1, 2, 8, 8, -1, -1, -1, -1, 4, 8, 8, 8, -1};
        ::PGresAttDesc attrs[14]{};
        for (int i = 0; i < 14; ++i) {
            attrs[i].name = names[i];
            attrs[i].tableid = 0;
            attrs[i].columnid = 0;
            attrs[i].format = 0;
            attrs[i].typid = types[i];
            attrs[i].typlen = sizes[i];
            attrs[i].atttypmod = -1;
        }
        ::PGresult* res = ::PQmakeEmptyPGresult(nullptr, ::PGRES_TUPLES_OK);
        if (res == nullptr) {
            return nullptr;
        }
        if (::PQsetResultAttrs(res, 14, attrs) != 1) {
            ::PQclear(res);
            return nullptr;
        }
        static char r00[] = "42";
        static char r01[] = "true";
        static char r02[] = "7";
        static char r03[] = "9000000000";
        static char r04[] = "2.5";
        static char r05[] = "Alice";
        static char r06[] = "1010";
        static char r07[] = "\\x4142";
        static char r08[] = "raw";
        static char r09[] = "2024-01-02";
        static char r010[] = "03:04:05";
        static char r011[] = "2024-01-02 03:04:05";
        static char r012[] = "2024-01-02 03:04:05";
        static char r10[] = "7";
        static char r11[] = "false";
        static char r12[] = "-2";
        static char r13[] = "-100";
        static char r14[] = "0.5";
        static char r15[] = "Bob";
        static char r16[] = "111";
        static char r17[] = "";
        static char r18[] = "x";
        static char r19[] = "2025-12-31";
        static char r110[] = "23:59:58";
        static char r111[] = "2025-12-31 23:59:58";
        static char r112[] = "2025-12-31 23:59:58";
        static char r113[] = "notnull";
        char* row0[14] = {r00, r01, r02, r03, r04, r05, r06, r07, r08, r09, r010, r011, r012, nullptr};
        char* row1[14] = {r10, r11, r12, r13, r14, r15, r16, r17, r18, r19, r110, r111, r112, r113};
        for (int r = 0; r < 2; ++r) {
            for (int c = 0; c < 14; ++c) {
                char* value = r == 0 ? row0[c] : row1[c];
                const int len = value == nullptr ? 0 : static_cast<int>(string_view(value).size());
                if (::PQsetvalue(res, r, c, value, len) != 1) {
                    ::PQclear(res);
                    return nullptr;
                }
            }
        }
        return res;
    }
} // namespace


class PgsqlResultTest : public ::testing::Test {};

TEST_F(PgsqlResultTest, NullResultIsEmpty) {
    pgsql_tb_result result{nullptr, true};
    EXPECT_TRUE(result.empty());
}

TEST_F(PgsqlResultTest, NullResultHasZeroRows) {
    pgsql_tb_result result{nullptr, true};
    EXPECT_EQ(result.row_count(), 0);
    EXPECT_EQ(result.column_count(), 0);
}

TEST_F(PgsqlResultTest, EmptyResultRetainsOwnershipModes) {
    ::PGresult* pg = ::PQmakeEmptyPGresult(nullptr, ::PGRES_TUPLES_OK);
    ASSERT_NE(pg, nullptr);
    {
        pgsql_tb_result result{pg, true};
        EXPECT_TRUE(result.empty());
        EXPECT_EQ(result.row_count(), 0u);
        EXPECT_EQ(result.column_count(), 0u);
        EXPECT_FALSE(result.next());
        EXPECT_TRUE(result.column_names().empty());
        auto meta = result.column_metadata(0);
        EXPECT_TRUE(meta.name.empty());
        EXPECT_EQ(meta.type, 0);
        EXPECT_EQ(meta.max_length, 0u);
        EXPECT_TRUE(meta.nullable);
    }
    ::PGresult* pg2 = ::PQmakeEmptyPGresult(nullptr, ::PGRES_TUPLES_OK);
    ASSERT_NE(pg2, nullptr);
    {
        pgsql_tb_result result{pg2, false};
        EXPECT_TRUE(result.empty());
        EXPECT_FALSE(result.next());
    }
    ::PQclear(pg2);
}

TEST_F(PgsqlResultTest, FactoryCreateResultWrapsNonOwnedHandle) {
    ::PGresult* pg = ::PQmakeEmptyPGresult(nullptr, ::PGRES_TUPLES_OK);
    ASSERT_NE(pg, nullptr);
    pgsql_factory factory{db_config::for_postgresql("test")};
    auto* res = factory.create_result(pg);
    ASSERT_NE(res, nullptr);
    EXPECT_TRUE(res->empty());
    delete res;
    ::PQclear(pg);
}

TEST_F(PgsqlResultTest, ReadsAllColumnTypesAndRows) {
    ::PGresult* pg = make_pg_result();
    ASSERT_NE(pg, nullptr);
    {
        pgsql_tb_result result{pg, true};
        EXPECT_FALSE(result.empty());
        EXPECT_EQ(result.row_count(), 2u);
        EXPECT_EQ(result.column_count(), 14u);
        ASSERT_EQ(result.column_names().size(), 14u);
        EXPECT_EQ(result.column_names()[0], string_view{"id"});
        EXPECT_EQ(result.column_names()[5], string_view{"name"});
        EXPECT_EQ(result.column_names()[13], string_view{"nullval"});
        EXPECT_EQ(result.column_names().size(), 14u);
        auto meta = result.column_metadata(0);
        EXPECT_EQ(meta.name, string_view{"id"});
        EXPECT_EQ(meta.type, 23);
        EXPECT_EQ(meta.max_length, 4u);
        EXPECT_TRUE(meta.nullable);
        auto invalid_meta = result.column_metadata(99);
        EXPECT_TRUE(invalid_meta.name.empty());
        EXPECT_EQ(invalid_meta.type, 0);
        EXPECT_EQ(invalid_meta.max_length, 0u);
        EXPECT_TRUE(invalid_meta.nullable);
        ASSERT_TRUE(result.next());
        EXPECT_EQ(result.get(0), string_view{"42"});
        EXPECT_FALSE(result.is_null(0));
        EXPECT_TRUE(result.get_bool(1));
        EXPECT_EQ(result.get_int16(2), 7);
        EXPECT_EQ(result.get_int32(0), 42);
        EXPECT_EQ(result.get_int64(3), 9000000000LL);
        EXPECT_FLOAT_EQ(result.get_float32(4), 2.5f);
        EXPECT_DOUBLE_EQ(result.get_float64(4), 2.5);
        EXPECT_DOUBLE_EQ(static_cast<double>(result.get_decimal(4)), 2.5);
        EXPECT_EQ(result.get(5), string_view{"Alice"});
        EXPECT_EQ(result.get_bit(6), 10u);
        auto hex_blob = result.get_blob(7);
        ASSERT_EQ(hex_blob.size(), 2u);
        EXPECT_EQ(hex_blob[0], 'A');
        EXPECT_EQ(hex_blob[1], 'B');
        auto raw_blob = result.get_blob(8);
        ASSERT_EQ(raw_blob.size(), 3u);
        EXPECT_EQ(raw_blob[0], 'r');
        EXPECT_EQ(raw_blob[1], 'a');
        EXPECT_EQ(raw_blob[2], 'w');
        EXPECT_EQ(result.get_date(9).to_string(), string("2024-01-02"));
        EXPECT_EQ(result.get_time(10).to_string(), string("03:04:05"));
        EXPECT_EQ(result.get_datetime(11).to_string(), string("2024-01-02 03:04:05"));
        EXPECT_EQ(result.get_timestamp(12).value(), timestamp(datetime::parse("2024-01-02 03:04:05")).value());
        EXPECT_TRUE(result.is_null(13));
        EXPECT_TRUE(result.get(13).empty());
        EXPECT_TRUE(result.get_blob(13).empty());
        EXPECT_THROW(static_cast<void>(result.is_null(14)), database_exception);
        EXPECT_THROW(static_cast<void>(result.get(14)), database_exception);
        ASSERT_TRUE(result.next());
        EXPECT_EQ(result.get(0), string_view{"7"});
        EXPECT_FALSE(result.get_bool(1));
        EXPECT_EQ(result.get_int16(2), -2);
        EXPECT_EQ(result.get_int32(0), 7);
        EXPECT_EQ(result.get_int64(3), -100);
        EXPECT_FLOAT_EQ(result.get_float32(4), 0.5f);
        EXPECT_DOUBLE_EQ(result.get_float64(4), 0.5);
        EXPECT_EQ(result.get(5), string_view{"Bob"});
        EXPECT_EQ(result.get_bit(6), 7u);
        EXPECT_TRUE(result.get_blob(7).empty());
        auto raw2 = result.get_blob(8);
        ASSERT_EQ(raw2.size(), 1u);
        EXPECT_EQ(raw2[0], 'x');
        EXPECT_EQ(result.get_date(9).to_string(), string("2025-12-31"));
        EXPECT_EQ(result.get_time(10).to_string(), string("23:59:58"));
        EXPECT_EQ(result.get_datetime(11).to_string(), string("2025-12-31 23:59:58"));
        EXPECT_FALSE(result.is_null(13));
        EXPECT_EQ(result.get(13), string_view{"notnull"});
        EXPECT_FALSE(result.next());
    }
}

#endif
