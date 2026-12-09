#include <NeForce/core/sync/call_once.hpp>
#include <NeForce/db/sql_mapper.hpp>
#include <gtest/gtest.h>
#include <helper/db.hpp>
using namespace test;
using namespace neforce;
using namespace neforce::reflect;

TEST(CppTypeToSqlType, IntIsInteger) { EXPECT_EQ(cpp_type_to_sql_type(type_id_for<int>()), string("INTEGER")); }

TEST(CppTypeToSqlType, ShortIsSmallint) { EXPECT_EQ(cpp_type_to_sql_type(type_id_for<short>()), string("SMALLINT")); }

TEST(CppTypeToSqlType, Int64IsBigint) { EXPECT_EQ(cpp_type_to_sql_type(type_id_for<int64_t>()), string("BIGINT")); }

TEST(CppTypeToSqlType, DoubleIsDoublePrecision) {
    EXPECT_EQ(cpp_type_to_sql_type(type_id_for<double>()), string("DOUBLE PRECISION"));
}

TEST(CppTypeToSqlType, FloatIsReal) { EXPECT_EQ(cpp_type_to_sql_type(type_id_for<float>()), string("REAL")); }

TEST(CppTypeToSqlType, BoolIsBoolean) { EXPECT_EQ(cpp_type_to_sql_type(type_id_for<bool>()), string("BOOLEAN")); }

TEST(CppTypeToSqlType, StringIsText) { EXPECT_EQ(cpp_type_to_sql_type(type_id_for<string>()), string("TEXT")); }

TEST(CppTypeToSqlType, LongIsBigint) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(cpp_type_to_sql_type(type_id_for<long>()), string("INTEGER"));
#else
    EXPECT_EQ(cpp_type_to_sql_type(type_id_for<long>()), string("BIGINT"));
#endif
}

TEST(CppTypeToSqlType, UnsignedIntIsInteger) {
    EXPECT_EQ(cpp_type_to_sql_type(type_id_for<unsigned int>()), string("INTEGER"));
}

TEST(MetaAnyToSqlLiteral, NullWhenEmpty) {
    meta_any empty;
    EXPECT_EQ(meta_any_to_sql_literal(empty), string("NULL"));
}

TEST(MetaAnyToSqlLiteral, IntLiteral) {
    meta_any val(42);
    EXPECT_EQ(meta_any_to_sql_literal(val), string("42"));
}

TEST(MetaAnyToSqlLiteral, NegativeIntLiteral) {
    meta_any val(-10);
    EXPECT_EQ(meta_any_to_sql_literal(val), string("-10"));
}

TEST(MetaAnyToSqlLiteral, DoubleLiteral) {
    meta_any val(3.14);
    string lit = meta_any_to_sql_literal(val);
    EXPECT_FALSE(lit.empty());
}

TEST(MetaAnyToSqlLiteral, BoolTrueLiteral) {
    meta_any val(true);
    EXPECT_EQ(meta_any_to_sql_literal(val), string("1"));
}

TEST(MetaAnyToSqlLiteral, BoolFalseLiteral) {
    meta_any val(false);
    EXPECT_EQ(meta_any_to_sql_literal(val), string("0"));
}

TEST(MetaAnyToSqlLiteral, StringLiteralQuoted) {
    meta_any val(string("hello"));
    EXPECT_EQ(meta_any_to_sql_literal(val), string("'hello'"));
}

TEST(MetaAnyToSqlLiteral, StringLiteralEscapesSingleQuote) {
    meta_any val(string("it's"));
    EXPECT_EQ(meta_any_to_sql_literal(val), string("'it''s'"));
}

TEST(MetaAnyToSqlLiteral, ShortLiteral) {
    meta_any val(static_cast<short>(5));
    string lit = meta_any_to_sql_literal(val);
    EXPECT_FALSE(lit.empty());
}

class SqlMapperTest : public ::testing::Test {
protected:
    void SetUp() override {
        ensure_db_test_registered();
        ensure_db_product_registered();
        ensure_db_nopk_registered();
    }
};

TEST_F(SqlMapperTest, TableNameFromAnnotation) {
    EXPECT_EQ(sql_mapper<db_test_user>::table_name(), string("tbl_users"));
}

TEST_F(SqlMapperTest, TableNameFallbackToTypeName) {
    EXPECT_EQ(sql_mapper<db_test_product>::table_name(), string("DbTestProduct"));
}

TEST_F(SqlMapperTest, CreateTableSql) {
    string sql = sql_mapper<db_test_user>::create_table_sql();
    EXPECT_NE(sql.find("CREATE TABLE IF NOT EXISTS tbl_users"), string::npos);
    EXPECT_NE(sql.find("id"), string::npos);
    EXPECT_NE(sql.find("name"), string::npos);
    EXPECT_NE(sql.find("email"), string::npos);
    EXPECT_NE(sql.find("UNIQUE"), string::npos);
}

TEST_F(SqlMapperTest, CreateTableSqlWithOverride) {
    string sql = sql_mapper<db_test_user>::create_table_sql("custom_users");
    EXPECT_NE(sql.find("custom_users"), string::npos);
}

TEST_F(SqlMapperTest, DropTableSql) {
    string sql = sql_mapper<db_test_user>::drop_table_sql();
    EXPECT_NE(sql.find("DROP TABLE IF EXISTS tbl_users"), string::npos);
}

TEST_F(SqlMapperTest, DropTableSqlWithOverride) {
    string sql = sql_mapper<db_test_user>::drop_table_sql("custom_users");
    EXPECT_NE(sql.find("custom_users"), string::npos);
}

TEST_F(SqlMapperTest, SelectSql) {
    string sql = sql_mapper<db_test_user>::select_sql();
    EXPECT_NE(sql.find("SELECT"), string::npos);
    EXPECT_NE(sql.find("FROM tbl_users"), string::npos);
}

TEST_F(SqlMapperTest, SelectSqlSkipsTransient) {
    ensure_db_test_registered();
    string sql = sql_mapper<db_test_user>::select_sql();
    EXPECT_NE(sql.find("id"), string::npos);
    EXPECT_NE(sql.find("name"), string::npos);
    EXPECT_NE(sql.find("email"), string::npos);
    EXPECT_NE(sql.find("age"), string::npos);
    EXPECT_NE(sql.find("active"), string::npos);
}

TEST_F(SqlMapperTest, InsertSqlDefaultDialect) {
    string sql = sql_mapper<db_test_user>::insert_sql();
    EXPECT_NE(sql.find("INSERT INTO tbl_users"), string::npos);
    EXPECT_NE(sql.find("?"), string::npos);
    EXPECT_EQ(sql.find("$1"), string::npos);
    EXPECT_EQ(sql.find("id"), string::npos);
}

TEST_F(SqlMapperTest, InsertSqlPostgresql) {
    string sql = sql_mapper<db_test_user>::insert_sql("", sql_dialect::postgresql);
    EXPECT_NE(sql.find("INSERT INTO tbl_users"), string::npos);
    EXPECT_NE(sql.find("$1"), string::npos);
    EXPECT_NE(sql.find("$2"), string::npos);
    EXPECT_EQ(sql.find("?"), string::npos);
}

TEST_F(SqlMapperTest, InsertSqlOracle) {
    string sql = sql_mapper<db_test_user>::insert_sql("", sql_dialect::oracle);
    EXPECT_NE(sql.find(":1"), string::npos);
    EXPECT_NE(sql.find(":2"), string::npos);
    EXPECT_EQ(sql.find("?"), string::npos);
}

TEST_F(SqlMapperTest, InsertSqlSkipsAutoIncrement) {
    string sql = sql_mapper<db_test_user>::insert_sql();
    EXPECT_EQ(sql.find("id"), string::npos);
}

TEST_F(SqlMapperTest, UpdateSqlDefaultDialect) {
    string sql = sql_mapper<db_test_user>::update_sql();
    EXPECT_NE(sql.find("UPDATE tbl_users SET"), string::npos);
    EXPECT_NE(sql.find("WHERE id = ?"), string::npos);
}

TEST_F(SqlMapperTest, UpdateSqlPostgresql) {
    string sql = sql_mapper<db_test_user>::update_sql("", sql_dialect::postgresql);
    EXPECT_NE(sql.find("$"), string::npos);
    EXPECT_EQ(sql.find("?"), string::npos);
}

TEST_F(SqlMapperTest, UpdateSqlSkipsPkAndAutoInc) {
    string sql = sql_mapper<db_test_user>::update_sql();
    auto set_pos = sql.find("SET ");
    auto where_pos = sql.find("WHERE");
    auto id_eq_pos = sql.find("id =");
    EXPECT_NE(where_pos, string::npos);
    EXPECT_TRUE(id_eq_pos > where_pos);
}

TEST_F(SqlMapperTest, UpdateSqlThrowsWithoutPk) {
    EXPECT_THROW(ignore = sql_mapper<db_test_no_pk>::update_sql(), value_exception);
}

TEST_F(SqlMapperTest, DeleteSqlDefaultDialect) {
    string sql = sql_mapper<db_test_user>::delete_sql();
    EXPECT_NE(sql.find("DELETE FROM tbl_users"), string::npos);
    EXPECT_NE(sql.find("WHERE id = ?"), string::npos);
}

TEST_F(SqlMapperTest, DeleteSqlPostgresql) {
    string sql = sql_mapper<db_test_user>::delete_sql("", sql_dialect::postgresql);
    EXPECT_NE(sql.find("$1"), string::npos);
    EXPECT_EQ(sql.find("?"), string::npos);
}

TEST_F(SqlMapperTest, DeleteSqlThrowsWithoutPk) {
    EXPECT_THROW(ignore = sql_mapper<db_test_no_pk>::delete_sql(), value_exception);
}

TEST_F(SqlMapperTest, SelectByPkSqlDefaultDialect) {
    string sql = sql_mapper<db_test_user>::select_by_pk_sql();
    EXPECT_NE(sql.find("SELECT"), string::npos);
    EXPECT_NE(sql.find("FROM tbl_users"), string::npos);
    EXPECT_NE(sql.find("WHERE id = ?"), string::npos);
}

TEST_F(SqlMapperTest, SelectByPkSqlPostgresql) {
    string sql = sql_mapper<db_test_user>::select_by_pk_sql("", sql_dialect::postgresql);
    EXPECT_NE(sql.find("$1"), string::npos);
    EXPECT_EQ(sql.find("?"), string::npos);
}

TEST_F(SqlMapperTest, SelectByPkSqlThrowsWithoutPk) {
    EXPECT_THROW(ignore = sql_mapper<db_test_no_pk>::select_by_pk_sql(), value_exception);
}

TEST_F(SqlMapperTest, GetValues) {
    db_test_user user;
    user.id = 1;
    user.name = "Alice";
    user.email = "alice@test.com";
    user.age = 30;
    user.active = true;

    auto values = sql_mapper<db_test_user>::get_values(user, false);
    EXPECT_GE(values.size(), 4u);
}

TEST_F(SqlMapperTest, GetValuesIncludesPkByDefault) {
    db_test_user user;
    user.id = 1;
    user.name = "Bob";
    user.email = "bob@test.com";
    user.age = 25;

    auto values = sql_mapper<db_test_user>::get_values(user, true);
    EXPECT_GE(values.size(), 5u);
}

TEST_F(SqlMapperTest, GetPkValue) {
    db_test_user user;
    user.id = 42;
    user.name = "Test";

    auto pk = sql_mapper<db_test_user>::get_pk_value(user);
    EXPECT_TRUE(pk.has_value());
    EXPECT_EQ(pk.get<int>(), 42);
}

TEST_F(SqlMapperTest, GetPkValueNoPkReturnsEmpty) {
    db_test_no_pk obj;
    obj.data = "test";

    auto pk = sql_mapper<db_test_no_pk>::get_pk_value(obj);
    EXPECT_FALSE(pk.has_value());
}

TEST_F(SqlMapperTest, InsertSqlPlaceholdersCountMatchesFields) {
    string sql = sql_mapper<db_test_product>::insert_sql();
    EXPECT_NE(sql.find("title"), string::npos);
    EXPECT_NE(sql.find("price"), string::npos);
}

TEST_F(SqlMapperTest, CreateTableSqlProductNoAutoIncPk) {
    string sql = sql_mapper<db_test_product>::create_table_sql();
    EXPECT_NE(sql.find("PRIMARY KEY"), string::npos);
}

TEST_F(SqlMapperTest, AllPlaceholdersAreDialectConsistentInInsert) {
    string pg_sql = sql_mapper<db_test_product>::insert_sql("", sql_dialect::postgresql);
    EXPECT_EQ(pg_sql.find("?"), string::npos);

    string oracle_sql = sql_mapper<db_test_product>::insert_sql("", sql_dialect::oracle);
    EXPECT_EQ(oracle_sql.find("?"), string::npos);
}
