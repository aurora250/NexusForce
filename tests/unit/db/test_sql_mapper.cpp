#include <NeForce/core/sync/call_once.hpp>
#include <NeForce/db/sql_mapper.hpp>
#include <gtest/gtest.h>
#include <helper/db.hpp>
using namespace test;
using namespace neforce;
using namespace neforce::reflect;

namespace {
    struct unknown_sql_type {};

    struct unregistered_mapper_type {
        int value = 0;
    };

    struct mapper_test_entity {
        int id = 0;
        string name;
        string scratch;
        string note;
    };

    void ensure_mapper_test_registered() {
        static once_flag init;
        call_once(init, [] {
            reflect::reflect<mapper_test_entity>("MapperTestEntity")
                    .property("id", &mapper_test_entity::id, PROP_PRIMARY_KEY)
                    .property("name", &mapper_test_entity::name)
                    .property("scratch", &mapper_test_entity::scratch, PROP_TRANSIENT)
                    .property("note", &mapper_test_entity::note, PROP_READ_ONLY)
                    .constructor();
            NEFORCE_REFLECT_RESOLVE_BASES();
        });
    }

    struct fake_row_result : idb_tb_result {
        vector<string_view> names_;
        vector<string> values_;
        vector<int32_t> ints_;
        vector<int64_t> int64s_;
        vector<bool> bools_;
        float32_t f32_ = 2.5f;
        float64_t f64_ = 3.5;
        bool empty_ = false;
        size_t remaining_rows_ = 0;

        bool empty() const override { return empty_; }
        bool next() override {
            if (remaining_rows_ == 0) {
                return false;
            }
            --remaining_rows_;
            return true;
        }
        size_type row_count() const override { return names_.empty() ? 0u : 1u; }
        size_type column_count() const override { return names_.size(); }
        const vector<string_view>& column_names() const override { return names_; }
        column_meta column_metadata(size_type) const override { return {}; }
        string_view get(size_type n) const override { return values_[n].view(); }
        bool get_bool(size_type n) const override { return bools_[n]; }
        int16_t get_int16(size_type n) const override { return static_cast<int16_t>(ints_[n]); }
        int32_t get_int32(size_type n) const override { return ints_[n]; }
        int64_t get_int64(size_type n) const override { return int64s_[n]; }
        float32_t get_float32(size_type) const override { return f32_; }
        float64_t get_float64(size_type) const override { return f64_; }
        decimal_t get_decimal(size_type) const override { return static_cast<decimal_t>(f64_); }
        vector<char> get_blob(size_type) const override { return {}; }
        uint64_t get_bit(size_type) const override { return 0; }
        dates get_date(size_type) const override { return {}; }
        neforce::times get_time(size_type) const override { return {}; }
        datetime get_datetime(size_type) const override { return {}; }
        timestamp get_timestamp(size_type) const override { return {}; }
    };
} // namespace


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

TEST(CppTypeToSqlType, UnsignedShortIsSmallint) {
    EXPECT_EQ(cpp_type_to_sql_type(type_id_for<unsigned short>()), string("SMALLINT"));
}

TEST(CppTypeToSqlType, LongLongIsBigint) {
    EXPECT_EQ(cpp_type_to_sql_type(type_id_for<long long>()), string("BIGINT"));
}

TEST(CppTypeToSqlType, UnsignedLongLongIsBigint) {
    EXPECT_EQ(cpp_type_to_sql_type(type_id_for<unsigned long long>()), string("BIGINT"));
}

TEST(CppTypeToSqlType, UnsignedLongMatchesPlatform) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(cpp_type_to_sql_type(type_id_for<unsigned long>()), string("INTEGER"));
#else
    EXPECT_EQ(cpp_type_to_sql_type(type_id_for<unsigned long>()), string("BIGINT"));
#endif
}

TEST(CppTypeToSqlType, UnknownTypeDefaultsToText) {
    EXPECT_EQ(cpp_type_to_sql_type(type_id_for<unknown_sql_type>()), string("TEXT"));
}

TEST(MetaAnyToSqlLiteral, FloatLiteralUsesFloat64) {
    meta_any val(static_cast<float>(2.5f));
    EXPECT_EQ(meta_any_to_sql_literal(val), float64(2.5).to_string());
}

TEST(MetaAnyToSqlLiteral, UnknownTypeReturnsNull) {
    meta_any val(static_cast<unsigned int>(7));
    EXPECT_EQ(meta_any_to_sql_literal(val), string("NULL"));
}

TEST(ReadColumnByType, ConvertsEverySupportedType) {
    fake_row_result row;
    row.values_.push_back("hello");
    row.ints_.push_back(77);
    row.int64s_.push_back(1234567890123LL);
    row.bools_.push_back(true);
    auto int_val = read_column_by_type(row, 0, type_id_for<int>());
    ASSERT_TRUE(int_val.has_value());
    EXPECT_EQ(int_val.get<int>(), 77);
    auto int64_val = read_column_by_type(row, 0, type_id_for<int64_t>());
    ASSERT_TRUE(int64_val.has_value());
    EXPECT_EQ(int64_val.get<int64_t>(), 1234567890123LL);
    auto short_val = read_column_by_type(row, 0, type_id_for<short>());
    ASSERT_TRUE(short_val.has_value());
    EXPECT_EQ(short_val.get<short>(), static_cast<short>(77));
    auto double_val = read_column_by_type(row, 0, type_id_for<double>());
    ASSERT_TRUE(double_val.has_value());
    EXPECT_DOUBLE_EQ(double_val.get<double>(), 3.5);
    auto float_val = read_column_by_type(row, 0, type_id_for<float>());
    ASSERT_TRUE(float_val.has_value());
    EXPECT_FLOAT_EQ(float_val.get<float>(), 2.5f);
    auto bool_val = read_column_by_type(row, 0, type_id_for<bool>());
    ASSERT_TRUE(bool_val.has_value());
    EXPECT_TRUE(bool_val.get<bool>());
    auto string_val = read_column_by_type(row, 0, type_id_for<string>());
    ASSERT_TRUE(string_val.has_value());
    EXPECT_EQ(string_val.get<string>(), string("hello"));
    auto unknown_val = read_column_by_type(row, 0, type_id_for<unknown_sql_type>());
    ASSERT_TRUE(unknown_val.has_value());
    EXPECT_EQ(unknown_val.get<string>(), string("hello"));
}

TEST_F(SqlMapperTest, UnregisteredTypeThrows) {
    EXPECT_THROW(ignore = sql_mapper<unregistered_mapper_type>::table_name(), value_exception);
}

TEST_F(SqlMapperTest, TransientAndReadOnlyPropertiesAreHandled) {
    ensure_mapper_test_registered();
    string create_sql = sql_mapper<mapper_test_entity>::create_table_sql();
    EXPECT_NE(create_sql.find("name"), string::npos);
    EXPECT_EQ(create_sql.find("scratch"), string::npos);
    EXPECT_NE(create_sql.find("note"), string::npos);
    string select_sql = sql_mapper<mapper_test_entity>::select_sql();
    EXPECT_EQ(select_sql.find("scratch"), string::npos);
    EXPECT_NE(select_sql.find("note"), string::npos);
    string by_pk = sql_mapper<mapper_test_entity>::select_by_pk_sql();
    EXPECT_EQ(by_pk.find("scratch"), string::npos);
    EXPECT_NE(by_pk.find("note"), string::npos);
    string update_sql = sql_mapper<mapper_test_entity>::update_sql();
    EXPECT_EQ(update_sql.find("scratch"), string::npos);
    EXPECT_NE(update_sql.find("note"), string::npos);
}

TEST_F(SqlMapperTest, FromRowMapsAutoColumnsAndSkipsTransientReadonly) {
    ensure_mapper_test_registered();
    fake_row_result row;
    row.names_ = {"id", "name", "scratch", "note"};
    row.values_ = {"", "Mapped", "ignored", "readonly"};
    row.ints_ = {9, 0, 0, 0};
    row.int64s_ = {0, 0, 0, 0};
    row.bools_ = {false, false, false, false};
    mapper_test_entity entity = sql_mapper<mapper_test_entity>::from_row(row);
    EXPECT_EQ(entity.id, 9);
    EXPECT_EQ(entity.name, string("Mapped"));
    EXPECT_TRUE(entity.scratch.empty());
    EXPECT_TRUE(entity.note.empty());
}

TEST_F(SqlMapperTest, FromRowUsesExplicitColumnMap) {
    fake_row_result row;
    row.names_ = {"ignored"};
    row.values_ = {"Mapped"};
    row.ints_ = {0};
    row.int64s_ = {0};
    row.bools_ = {false};
    flat_unordered_map<string, size_t> col_map;
    col_map["name"] = 0;
    db_test_user user = sql_mapper<db_test_user>::from_row(row, col_map);
    EXPECT_EQ(user.name, string("Mapped"));
    EXPECT_EQ(user.id, 0);
    EXPECT_TRUE(user.email.empty());
    EXPECT_EQ(user.age, 0);
    EXPECT_TRUE(user.active);
}

TEST_F(SqlMapperTest, FromRowMapsAllUserColumns) {
    fake_row_result row;
    row.names_ = {"id", "name", "email", "age", "active"};
    row.values_ = {"", "Alice", "alice@test.com", "", ""};
    row.ints_ = {5, 0, 0, 30, 0};
    row.int64s_ = {0, 0, 0, 0, 0};
    row.bools_ = {false, false, false, false, true};
    db_test_user user = sql_mapper<db_test_user>::from_row(row);
    EXPECT_EQ(user.id, 5);
    EXPECT_EQ(user.name, string("Alice"));
    EXPECT_EQ(user.email, string("alice@test.com"));
    EXPECT_EQ(user.age, 30);
    EXPECT_TRUE(user.active);
}

TEST_F(SqlMapperTest, FromResultHandlesNullEmptyAndRows) {
    auto null_result = sql_mapper<db_test_user>::from_result(nullptr);
    EXPECT_TRUE(null_result.empty());
    auto empty_storage = make_unique<fake_row_result>();
    empty_storage->empty_ = true;
    auto empty_result = sql_mapper<db_test_user>::from_result(move(empty_storage));
    EXPECT_TRUE(empty_result.empty());
    auto storage = make_unique<fake_row_result>();
    storage->names_ = {"id", "name", "email", "age", "active"};
    storage->values_ = {"", "Alice", "alice@test.com", "", ""};
    storage->ints_ = {5, 0, 0, 30, 0};
    storage->int64s_ = {0, 0, 0, 0, 0};
    storage->bools_ = {false, false, false, false, true};
    storage->remaining_rows_ = 1;
    auto entities = sql_mapper<db_test_user>::from_result(move(storage));
    ASSERT_EQ(entities.size(), 1u);
    EXPECT_EQ(entities[0].id, 5);
    EXPECT_EQ(entities[0].name, string("Alice"));
    EXPECT_EQ(entities[0].email, string("alice@test.com"));
    EXPECT_EQ(entities[0].age, 30);
    EXPECT_TRUE(entities[0].active);
}
