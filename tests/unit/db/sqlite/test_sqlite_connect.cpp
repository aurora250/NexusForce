#include <NeForce/db/sqlite/sqlite_connect.hpp>
#include <NeForce/db/sqlite/sqlite_prepared_statement.hpp>
#include <NeForce/db/sqlite/sqlite_result.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_SUPPORT_SQLITE3
using namespace neforce;

class SqliteFactoryTest : public ::testing::Test {
protected:
    db_config config{db_config::for_sqlite(":memory:")};
};

TEST_F(SqliteFactoryTest, FactoryConstruction) {
    sqlite_factory factory{config};
    SUCCEED();
}

TEST_F(SqliteFactoryTest, CreateResultWithNullCreatesValidResult) {
    sqlite_factory factory{config};
    auto* result = factory.create_result(nullptr);
    ASSERT_NE(result, nullptr);
    delete result;
}

TEST_F(SqliteFactoryTest, CreateConnectReturnsValidConnection) {
    sqlite_factory factory{config};
    auto* conn = factory.create_connect();
    ASSERT_NE(conn, nullptr);
    EXPECT_TRUE(conn->connected());
    delete conn;
}

TEST_F(SqliteFactoryTest, CreateConnectWithInvalidPathReturnsNull) {
    sqlite_factory factory{db_config::for_sqlite("nexusforce_missing_pool_dir/db.sqlite")};
    EXPECT_EQ(factory.create_connect(), nullptr);
}

TEST(SqliteConnectTest, ConnectInMemoryAndClose) {
    sqlite_connect conn;
    ASSERT_TRUE(conn.connect(db_config::for_sqlite(":memory:")));
    EXPECT_TRUE(conn.connected());
    EXPECT_TRUE(conn.is_valid());
    EXPECT_TRUE(conn.get_error().empty());
    EXPECT_EQ(conn.get_errno(), 0u);
    EXPECT_NE(conn.native_handle(), nullptr);
    conn.close();
    EXPECT_FALSE(conn.connected());
    EXPECT_FALSE(conn.is_valid());
    EXPECT_EQ(conn.native_handle(), nullptr);
    EXPECT_FALSE(conn.update("SELECT 1"));
    EXPECT_EQ(conn.query("SELECT 1"), nullptr);
    EXPECT_FALSE(conn.table_exists("users"));
    conn.close();
    EXPECT_FALSE(conn.connected());
}

TEST(SqliteConnectTest, ConnectTwiceReplacesConnection) {
    sqlite_connect conn;
    ASSERT_TRUE(conn.connect(db_config::for_sqlite(":memory:")));
    ASSERT_TRUE(conn.update("CREATE TABLE t (v INTEGER)"));
    EXPECT_TRUE(conn.connect(db_config::for_sqlite(":memory:")));
    EXPECT_TRUE(conn.connected());
    EXPECT_FALSE(conn.table_exists("t"));
}

TEST(SqliteConnectTest, ConnectInvalidPathFails) {
    sqlite_connect conn;
    EXPECT_FALSE(conn.connect(db_config::for_sqlite("nexusforce_missing_pool_dir/db.sqlite")));
    EXPECT_FALSE(conn.connected());
    EXPECT_FALSE(conn.get_error().empty());
    EXPECT_NE(conn.get_errno(), 0u);
    EXPECT_EQ(conn.native_handle(), nullptr);
}

TEST(SqliteConnectTest, ReconnectReplacesConnection) {
    sqlite_connect conn;
    ASSERT_TRUE(conn.connect(db_config::for_sqlite(":memory:")));
    ASSERT_TRUE(conn.update("CREATE TABLE t (v INTEGER)"));
    EXPECT_TRUE(conn.reconnect(db_config::for_sqlite(":memory:")));
    EXPECT_TRUE(conn.connected());
    EXPECT_FALSE(conn.table_exists("t"));
    EXPECT_FALSE(conn.reconnect(db_config::for_sqlite("nexusforce_missing_pool_dir/db.sqlite")));
    EXPECT_FALSE(conn.connected());
}

TEST(SqliteConnectTest, UpdateAndQueryErrorsReportDetails) {
    sqlite_connect conn;
    ASSERT_TRUE(conn.connect(db_config::for_sqlite(":memory:")));
    EXPECT_FALSE(conn.update("NOT VALID SQL"));
    EXPECT_FALSE(conn.get_error().empty());
    EXPECT_NE(conn.get_errno(), 0u);
    EXPECT_EQ(conn.query("NOT VALID SQL"), nullptr);
    ASSERT_TRUE(conn.update("CREATE TABLE t (v INTEGER)"));
    ASSERT_TRUE(conn.update("INSERT INTO t VALUES (1), (2)"));
    auto result = conn.query("SELECT v FROM t ORDER BY v");
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->next());
    EXPECT_EQ(result->get_int32(0), 1);
    ASSERT_TRUE(result->next());
    EXPECT_EQ(result->get_int32(0), 2);
    EXPECT_FALSE(result->next());
}

TEST(SqliteConnectTest, TableExistsDistinguishesTables) {
    sqlite_connect conn;
    ASSERT_TRUE(conn.connect(db_config::for_sqlite(":memory:")));
    EXPECT_FALSE(conn.table_exists("users"));
    ASSERT_TRUE(conn.update("CREATE TABLE users (id INTEGER)"));
    EXPECT_TRUE(conn.table_exists("users"));
    EXPECT_FALSE(conn.table_exists("orders"));
}

TEST(SqliteConnectTest, CharacterSetRoundTripAndClosedBehavior) {
    sqlite_connect conn;
    ASSERT_TRUE(conn.connect(db_config::for_sqlite(":memory:")));
    EXPECT_TRUE(conn.set_character_set("UTF-8"));
    EXPECT_FALSE(conn.get_character_set().empty());
    conn.close();
    EXPECT_FALSE(conn.set_character_set("UTF-8"));
    EXPECT_TRUE(conn.get_character_set().empty());
}

TEST(SqliteConnectTest, TransactionCommitAndRollback) {
    sqlite_connect conn;
    ASSERT_TRUE(conn.connect(db_config::for_sqlite(":memory:")));
    ASSERT_TRUE(conn.update("CREATE TABLE tx (v INTEGER)"));
    EXPECT_TRUE(conn.begin());
    EXPECT_TRUE(conn.update("INSERT INTO tx VALUES (1)"));
    EXPECT_TRUE(conn.rollback());
    {
        auto count = conn.query("SELECT COUNT(*) FROM tx");
        ASSERT_NE(count, nullptr);
        ASSERT_TRUE(count->next());
        EXPECT_EQ(count->get_int32(0), 0);
    }
    EXPECT_TRUE(conn.begin());
    EXPECT_FALSE(conn.begin());
    EXPECT_TRUE(conn.update("INSERT INTO tx VALUES (2)"));
    EXPECT_TRUE(conn.commit());
    {
        auto count = conn.query("SELECT COUNT(*) FROM tx");
        ASSERT_NE(count, nullptr);
        ASSERT_TRUE(count->next());
        EXPECT_EQ(count->get_int32(0), 1);
    }
}

TEST(SqliteConnectTest, BatchInsertHandlesRowsAndEmptyInputs) {
    sqlite_connect conn;
    ASSERT_TRUE(conn.connect(db_config::for_sqlite(":memory:")));
    ASSERT_TRUE(conn.update("CREATE TABLE batch (name TEXT, age INTEGER)"));
    vector<vector<string>> rows;
    rows.push_back({"Alice", "30"});
    rows.push_back({"Bob", "25"});
    EXPECT_EQ(conn.batch_insert("batch", {"name", "age"}, rows), 2u);
    auto count = conn.query("SELECT COUNT(*) FROM batch");
    ASSERT_NE(count, nullptr);
    ASSERT_TRUE(count->next());
    EXPECT_EQ(count->get_int32(0), 2);
    vector<vector<string>> empty_rows;
    EXPECT_EQ(conn.batch_insert("batch", {"name", "age"}, empty_rows), 0u);
    vector<string> no_columns;
    EXPECT_EQ(conn.batch_insert("batch", no_columns, rows), 0u);
    vector<vector<string>> bad_rows;
    bad_rows.push_back({"X"});
    EXPECT_EQ(conn.batch_insert("missing_table", {"name"}, bad_rows), 0u);
}

TEST(SqliteConnectTest, AliveTimeTracksRefresh) {
    sqlite_connect conn;
    const auto before = conn.get_alive();
    conn.refresh_alive();
    const auto after = conn.get_alive();
    EXPECT_LT(after, before);
    EXPECT_GE(after, milliseconds{0});
}

TEST(SqlitePreparedStatementTest, NullDatabaseReportsErrors) {
    sqlite_prepared_statement stmt{nullptr, "SELECT 1"};
    EXPECT_EQ(stmt.param_count(), 0u);
    EXPECT_FALSE(stmt.get_error().empty());
    EXPECT_EQ(stmt.get_errno(), 0u);
    EXPECT_FALSE(stmt.bind_param(1, int32_t{1}));
    EXPECT_FALSE(stmt.execute());
    EXPECT_EQ(stmt.execute_query(), nullptr);
}

TEST(SqlitePreparedStatementTest, InvalidSqlFailsPrepare) {
    sqlite_connect conn;
    ASSERT_TRUE(conn.connect(db_config::for_sqlite(":memory:")));
    sqlite_prepared_statement stmt{conn.native_handle(), "NOT VALID SQL"};
    EXPECT_EQ(stmt.param_count(), 0u);
    EXPECT_FALSE(stmt.get_error().empty());
    EXPECT_NE(stmt.get_errno(), 0u);
    EXPECT_FALSE(stmt.bind_param(1, string_view{"x"}));
    EXPECT_FALSE(stmt.execute());
    EXPECT_EQ(stmt.execute_query(), nullptr);
    EXPECT_FALSE(stmt.get_error().empty());
}

TEST(SqlitePreparedStatementTest, InvalidParameterIndexesAndEmptyBlob) {
    sqlite_connect conn;
    ASSERT_TRUE(conn.connect(db_config::for_sqlite(":memory:")));
    sqlite_prepared_statement stmt{conn.native_handle(), "SELECT ?"};
    ASSERT_EQ(stmt.param_count(), 1u);
    byte_vector bytes{0x41, 0x42};
    EXPECT_FALSE(stmt.bind_param(0, string_view{"x"}));
    EXPECT_FALSE(stmt.bind_param(2, string_view{"x"}));
    EXPECT_FALSE(stmt.bind_param(0, string("x")));
    EXPECT_FALSE(stmt.bind_param(0, "x"));
    EXPECT_FALSE(stmt.bind_param(0, int32_t{1}));
    EXPECT_FALSE(stmt.bind_param(2, int32_t{1}));
    EXPECT_FALSE(stmt.bind_param(0, int64_t{1}));
    EXPECT_FALSE(stmt.bind_param(2, int64_t{1}));
    EXPECT_FALSE(stmt.bind_param(0, float64_t{1.0}));
    EXPECT_FALSE(stmt.bind_param(2, float64_t{1.0}));
    EXPECT_FALSE(stmt.bind_param(0, const_byte_view(bytes.data(), bytes.size())));
    EXPECT_FALSE(stmt.bind_param(2, const_byte_view(bytes.data(), bytes.size())));
    EXPECT_FALSE(stmt.bind_param(1, const_byte_view{}));
    EXPECT_FALSE(stmt.get_error().empty());
}

TEST(SqlitePreparedStatementTest, BindTypesInsertAndQuery) {
    sqlite_connect conn;
    ASSERT_TRUE(conn.connect(db_config::for_sqlite(":memory:")));
    ASSERT_TRUE(conn.update("CREATE TABLE typed (s TEXT, i INTEGER, l INTEGER, d REAL, b BLOB)"));
    sqlite_prepared_statement insert{conn.native_handle(), "INSERT INTO typed (s, i, l, d, b) VALUES (?, ?, ?, ?, ?)"};
    ASSERT_EQ(insert.param_count(), 5u);
    const string text("hello");
    byte_vector bytes{'A', 'B', 'C'};
    ASSERT_TRUE(insert.bind_param(1, text));
    ASSERT_TRUE(insert.bind_param(2, int32_t{7}));
    ASSERT_TRUE(insert.bind_param(3, int64_t{9000000000LL}));
    ASSERT_TRUE(insert.bind_param(4, float64_t{2.5}));
    ASSERT_TRUE(insert.bind_param(5, const_byte_view(bytes.data(), bytes.size())));
    EXPECT_TRUE(insert.execute());
    ASSERT_TRUE(insert.bind_param(1, "second"));
    ASSERT_TRUE(insert.bind_param(2, int32_t{8}));
    ASSERT_TRUE(insert.bind_param(3, int64_t{9}));
    ASSERT_TRUE(insert.bind_param(4, float64_t{1.5}));
    ASSERT_TRUE(insert.bind_param(5, const_byte_view(bytes.data(), bytes.size())));
    EXPECT_TRUE(insert.execute());
    sqlite_prepared_statement query{conn.native_handle(), "SELECT s, i, l, d, b FROM typed WHERE s = ?"};
    ASSERT_TRUE(query.bind_param(1, string_view{"hello"}));
    auto result = query.execute_query();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->next());
    EXPECT_EQ(result->get(0), string_view{"hello"});
    EXPECT_EQ(result->get_int32(1), 7);
    EXPECT_EQ(result->get_int64(2), 9000000000LL);
    EXPECT_DOUBLE_EQ(result->get_float64(3), 2.5);
    auto blob = result->get_blob(4);
    ASSERT_EQ(blob.size(), 3u);
    EXPECT_EQ(blob[0], 'A');
    EXPECT_EQ(blob[1], 'B');
    EXPECT_EQ(blob[2], 'C');
    EXPECT_FALSE(result->next());
    result.reset();
    auto result2 = query.execute_query();
    ASSERT_NE(result2, nullptr);
    ASSERT_TRUE(result2->next());
    EXPECT_EQ(result2->get(0), string_view{"hello"});
}

TEST(SqlitePreparedStatementTest, ExecuteOnSelectFailsAndQueryStillWorks) {
    sqlite_connect conn;
    ASSERT_TRUE(conn.connect(db_config::for_sqlite(":memory:")));
    sqlite_prepared_statement stmt{conn.native_handle(), "SELECT 1"};
    EXPECT_FALSE(stmt.execute());
    EXPECT_FALSE(stmt.get_error().empty());
    auto result = stmt.execute_query();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->next());
    EXPECT_EQ(result->get_int32(0), 1);
}

TEST(SqlitePreparedStatementTest, ExecuteConstraintFailureReportsError) {
    sqlite_connect conn;
    ASSERT_TRUE(conn.connect(db_config::for_sqlite(":memory:")));
    ASSERT_TRUE(conn.update("CREATE TABLE uniq (name TEXT UNIQUE)"));
    sqlite_prepared_statement stmt{conn.native_handle(), "INSERT INTO uniq (name) VALUES (?)"};
    ASSERT_TRUE(stmt.bind_param(1, string_view{"dup"}));
    EXPECT_TRUE(stmt.execute());
    ASSERT_TRUE(stmt.bind_param(1, string_view{"dup"}));
    EXPECT_FALSE(stmt.execute());
    EXPECT_FALSE(stmt.get_error().empty());
}

TEST(SqlitePreparedStatementTest, MoveConstructorAndAssignmentTransferOwnership) {
    sqlite_connect conn;
    ASSERT_TRUE(conn.connect(db_config::for_sqlite(":memory:")));
    sqlite_prepared_statement source{conn.native_handle(), "SELECT ? AS v"};
    source.bind_param(1, int32_t{1});
    sqlite_prepared_statement moved{move(source)};
    EXPECT_EQ(source.param_count(), 0u);
    EXPECT_EQ(moved.param_count(), 1u);
    EXPECT_FALSE(source.bind_param(1, int32_t{1}));
    EXPECT_FALSE(source.execute());
    EXPECT_EQ(source.execute_query(), nullptr);
    EXPECT_EQ(source.get_errno(), 0u);
    EXPECT_FALSE(source.get_error().empty());
    ASSERT_TRUE(moved.bind_param(1, int32_t{5}));
    {
        auto result = moved.execute_query();
        ASSERT_NE(result, nullptr);
        ASSERT_TRUE(result->next());
        EXPECT_EQ(result->get_int32(0), 5);
    }
    sqlite_prepared_statement target{conn.native_handle(), "SELECT 1"};
    sqlite_prepared_statement other{conn.native_handle(), "SELECT ? AS v"};
    target = move(other);
    EXPECT_EQ(target.param_count(), 1u);
    EXPECT_EQ(other.param_count(), 0u);
    ASSERT_TRUE(target.bind_param(1, int32_t{7}));
    {
        auto result = target.execute_query();
        ASSERT_NE(result, nullptr);
        ASSERT_TRUE(result->next());
        EXPECT_EQ(result->get_int32(0), 7);
    }
    sqlite_prepared_statement* self = &target;
    target = move(*self);
    EXPECT_EQ(target.param_count(), 1u);
    ASSERT_TRUE(target.bind_param(1, int32_t{9}));
    {
        auto result = target.execute_query();
        ASSERT_NE(result, nullptr);
        ASSERT_TRUE(result->next());
        EXPECT_EQ(result->get_int32(0), 9);
    }
}

TEST(SqlitePreparedStatementTest, NullHandleCreatedFromClosedConnection) {
    sqlite_connect conn;
    conn.close();
    auto stmt = conn.prepare_statement("SELECT 1");
    ASSERT_NE(stmt, nullptr);
    EXPECT_FALSE(stmt->execute());
    EXPECT_EQ(stmt->execute_query(), nullptr);
}

TEST(SqliteResultTest, EmptyConstructorsExposeNoData) {
    sqlite_result default_result;
    EXPECT_TRUE(default_result.empty());
    EXPECT_EQ(default_result.column_count(), 0u);
    EXPECT_TRUE(default_result.column_names().empty());
    EXPECT_TRUE(default_result.column_types().empty());
    EXPECT_FALSE(default_result.next());
    sqlite_result null_result{nullptr};
    EXPECT_TRUE(null_result.empty());
    EXPECT_EQ(null_result.column_count(), 0u);
    EXPECT_FALSE(null_result.next());
    sqlite_result null_reset{nullptr, sqlite_cleanup::reset};
    EXPECT_TRUE(null_reset.empty());
    EXPECT_FALSE(null_reset.next());
    sqlite_result null_finalize{nullptr, sqlite_cleanup::finalize};
    EXPECT_TRUE(null_finalize.empty());
}

TEST(SqliteResultTest, ReadsEveryColumnTypeAndMetadata) {
    sqlite_connect conn;
    ASSERT_TRUE(conn.connect(db_config::for_sqlite(":memory:")));
    ASSERT_TRUE(conn.update(
            "CREATE TABLE data (id INTEGER, active INTEGER, small INTEGER, huge INTEGER, ratio REAL, "
            "name TEXT, raw TEXT, flags TEXT, day TEXT, clock TEXT, stamp TEXT, epoch INTEGER, missing TEXT)"));
    ASSERT_TRUE(conn.update(
            "INSERT INTO data (id, active, small, huge, ratio, name, raw, flags, day, clock, stamp, epoch, missing) "
            "VALUES (1, 1, -12, 9000000000, 2.5, 'Alice', 'blobtext', 'AB', '2024-01-02 03:04:05', "
            "'2024-01-02 03:04:05', '2024-01-02 03:04:05', 1700000000, NULL)"));
    auto result = conn.query("SELECT * FROM data");
    ASSERT_NE(result, nullptr);
    EXPECT_FALSE(result->empty());
    EXPECT_EQ(result->column_count(), 13u);
    EXPECT_EQ(result->row_count(), 0u);
    ASSERT_EQ(result->column_names().size(), 13u);
    EXPECT_EQ(result->column_names()[0], string_view{"id"});
    EXPECT_EQ(result->column_names()[5], string_view{"name"});
    auto meta = result->column_metadata(5);
    EXPECT_EQ(meta.name, string_view{"name"});
    EXPECT_GE(meta.type, 0);
    EXPECT_LE(meta.type, 5);
    EXPECT_EQ(meta.max_length, 0u);
    EXPECT_TRUE(meta.nullable);
    ASSERT_TRUE(result->next());
    EXPECT_EQ(result->get_int32(0), 1);
    EXPECT_TRUE(result->get_bool(1));
    EXPECT_EQ(result->get_int16(2), -12);
    EXPECT_EQ(result->get_int64(3), 9000000000LL);
    EXPECT_FLOAT_EQ(result->get_float32(4), 2.5f);
    EXPECT_DOUBLE_EQ(result->get_float64(4), 2.5);
    EXPECT_DOUBLE_EQ(static_cast<double>(result->get_decimal(4)), 2.5);
    EXPECT_EQ(result->get(5), string_view{"Alice"});
    auto blob = result->get_blob(6);
    ASSERT_EQ(blob.size(), 8u);
    EXPECT_EQ(blob[0], 'b');
    EXPECT_EQ(blob[7], 't');
    EXPECT_EQ(result->get_bit(7), 0x4142u);
    auto day = result->get_date(8);
    EXPECT_EQ(day.year().count(), 2024);
    EXPECT_EQ(day.month().count(), 1);
    EXPECT_EQ(day.day().count(), 2);
    auto clock = result->get_time(9);
    EXPECT_EQ(clock.hour().count(), 3);
    EXPECT_EQ(clock.minute().count(), 4);
    EXPECT_EQ(clock.second().count(), 5);
    auto stamp = result->get_datetime(10);
    EXPECT_EQ(stamp.to_string(), string("2024-01-02 03:04:05"));
    EXPECT_EQ(result->get_timestamp(11).to_int64(), 1700000000);
    EXPECT_TRUE(result->get(12).empty());
    EXPECT_EQ(result->get_datetime(12).year().count(), 1970);
    EXPECT_TRUE(result->get_blob(12).empty());
    EXPECT_EQ(result->get_bit(12), 0u);
    EXPECT_FALSE(result->next());
}

TEST(SqliteResultTest, EmptyQueryResultStillHasColumns) {
    sqlite_connect conn;
    ASSERT_TRUE(conn.connect(db_config::for_sqlite(":memory:")));
    ASSERT_TRUE(conn.update("CREATE TABLE empty_t (id INTEGER, name TEXT)"));
    auto result = conn.query("SELECT id, name FROM empty_t");
    ASSERT_NE(result, nullptr);
    EXPECT_FALSE(result->empty());
    EXPECT_EQ(result->column_count(), 2u);
    EXPECT_EQ(result->column_names()[1], string_view{"name"});
    EXPECT_FALSE(result->next());
}

#endif
