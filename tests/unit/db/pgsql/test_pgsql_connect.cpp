#include <NeForce/db/pgsql/pgsql_connect.hpp>
#include <NeForce/db/pgsql/pgsql_prepared_statement.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_SUPPORT_POSTGRESQL
#    include <libpq-fe.h>
using namespace neforce;

class PgsqlConnectTest : public ::testing::Test {
protected:
    pgsql_connect conn;
};

TEST_F(PgsqlConnectTest, DefaultConstructedIsNotConnected) { EXPECT_FALSE(conn.connected()); }

TEST_F(PgsqlConnectTest, CloseOnUnconnectedIsSafe) {
    EXPECT_NO_THROW(conn.close());
    EXPECT_FALSE(conn.connected());
}

TEST_F(PgsqlConnectTest, NativeHandleIsNullBeforeConnect) { EXPECT_EQ(conn.native_handle(), nullptr); }

TEST_F(PgsqlConnectTest, GetErrorBeforeConnectReturnsEmpty) { EXPECT_TRUE(conn.get_error().empty()); }

TEST_F(PgsqlConnectTest, GetErrnoBeforeConnectIsZero) { EXPECT_EQ(conn.get_errno(), 0); }

TEST_F(PgsqlConnectTest, IsValidBeforeConnectReturnsFalse) { EXPECT_FALSE(conn.connected()); }

TEST_F(PgsqlConnectTest, GetCharacterSetBeforeConnectReturnsEmpty) { EXPECT_TRUE(conn.get_character_set().empty()); }

TEST_F(PgsqlConnectTest, SetCharacterSetBeforeConnectReturnsFalse) { EXPECT_FALSE(conn.set_character_set("UTF8")); }

TEST_F(PgsqlConnectTest, ConnectToUnavailableServerFailsWithError) {
    db_config cfg = db_config::for_postgresql("test");
    cfg.host = "127.0.0.1";
    cfg.port = ports(static_cast<uint16_t>(1));
    cfg.username = "postgres";
    cfg.password = "secret";
    cfg.charset = "utf8";
    EXPECT_FALSE(conn.connect(cfg));
    EXPECT_FALSE(conn.connected());
    EXPECT_FALSE(conn.is_valid());
    EXPECT_EQ(conn.native_handle(), nullptr);
    EXPECT_FALSE(conn.get_error().empty());
    EXPECT_EQ(conn.get_errno(), 1u);
}

TEST_F(PgsqlConnectTest, ConnectWithOptionalFieldsOmittedFails) {
    db_config cfg;
    cfg.host = "127.0.0.1";
    EXPECT_FALSE(conn.connect(cfg));
    EXPECT_FALSE(conn.connected());
    EXPECT_EQ(conn.native_handle(), nullptr);
    EXPECT_FALSE(conn.get_error().empty());
    EXPECT_EQ(conn.get_errno(), 1u);
}

TEST_F(PgsqlConnectTest, ReconnectToUnavailableServerFails) {
    db_config cfg = db_config::for_postgresql("test");
    cfg.host = "127.0.0.1";
    cfg.port = ports(static_cast<uint16_t>(1));
    EXPECT_FALSE(conn.reconnect(cfg));
    EXPECT_FALSE(conn.connected());
    EXPECT_FALSE(conn.get_error().empty());
    EXPECT_EQ(conn.get_errno(), 1u);
}

TEST_F(PgsqlConnectTest, OperationsWithoutConnectionFailSafely) {
    EXPECT_FALSE(conn.update("SELECT 1"));
    EXPECT_EQ(conn.query("SELECT 1"), nullptr);
    EXPECT_EQ(conn.prepare_statement("SELECT 1"), nullptr);
    EXPECT_FALSE(conn.table_exists("users"));
    EXPECT_FALSE(conn.is_valid());
    EXPECT_FALSE(conn.begin());
    EXPECT_FALSE(conn.commit());
    EXPECT_FALSE(conn.rollback());
}

TEST_F(PgsqlConnectTest, BatchInsertEmptyRowsOrColumnsReturnsZero) {
    vector<string> columns{"name"};
    vector<vector<string>> empty_rows;
    EXPECT_EQ(conn.batch_insert("users", columns, empty_rows), 0u);
    vector<string> no_columns;
    vector<vector<string>> rows;
    rows.push_back({"value"});
    EXPECT_EQ(conn.batch_insert("users", no_columns, rows), 0u);
}

TEST(PgsqlPreparedStatementTest, BadConnectionReportsPrepareBindExecuteErrors) {
    ::PGconn* pg = ::PQconnectdb("host=127.0.0.1 port=1 connect_timeout=1");
    ASSERT_NE(pg, nullptr);
    ASSERT_NE(::PQstatus(pg), ::CONNECTION_OK);
    {
        pgsql_prepared_statement stmt(pg, "SELECT $1, $10, $2, $abc, $");
        EXPECT_EQ(stmt.param_count(), 10u);
        EXPECT_FALSE(stmt.get_error().empty());
        EXPECT_TRUE(stmt.get_errno() == 1u || stmt.get_errno() == 2u);
        EXPECT_FALSE(stmt.bind_param(0, string_view{"x"}));
        EXPECT_EQ(stmt.get_errno(), 3u);
        EXPECT_FALSE(stmt.bind_param(11, string_view{"x"}));
        EXPECT_TRUE(stmt.bind_param(1, string_view{"x"}));
        EXPECT_TRUE(stmt.bind_param(1, string("y")));
        EXPECT_TRUE(stmt.bind_param(1, "z"));
        EXPECT_TRUE(stmt.bind_param(1, int32_t{42}));
        EXPECT_TRUE(stmt.bind_param(2, int64_t{1234567890123LL}));
        EXPECT_TRUE(stmt.bind_param(3, float64_t{1.5}));
        byte_vector bytes{0x41, 0x42};
        EXPECT_TRUE(stmt.bind_param(4, const_byte_view(bytes.data(), bytes.size())));
        EXPECT_TRUE(stmt.bind_param(5, const_byte_view{}));
        EXPECT_FALSE(stmt.bind_param(0, const_byte_view(bytes.data(), bytes.size())));
        EXPECT_FALSE(stmt.bind_param(11, const_byte_view(bytes.data(), bytes.size())));
        EXPECT_FALSE(stmt.execute());
        EXPECT_FALSE(stmt.get_error().empty());
        EXPECT_TRUE(stmt.get_errno() == 4u || stmt.get_errno() == 5u);
        auto result = stmt.execute_query();
        EXPECT_EQ(result, nullptr);
        EXPECT_FALSE(stmt.get_error().empty());
        EXPECT_TRUE(stmt.get_errno() == 6u || stmt.get_errno() == 7u);
    }
    {
        pgsql_prepared_statement zero(pg, "SELECT 1, $abc, $");
        EXPECT_EQ(zero.param_count(), 0u);
        EXPECT_FALSE(zero.bind_param(1, string_view{"x"}));
        EXPECT_EQ(zero.get_errno(), 3u);
        EXPECT_FALSE(zero.bind_param(0, const_byte_view{}));
        EXPECT_FALSE(zero.execute());
        EXPECT_EQ(zero.execute_query(), nullptr);
    }
    ::PQfinish(pg);
}

class PgsqlFactoryTest : public ::testing::Test {
protected:
    db_config config{db_config::for_postgresql("test")};
};

TEST_F(PgsqlFactoryTest, FactoryConstruction) {
    pgsql_factory factory{config};
    SUCCEED();
}

TEST_F(PgsqlFactoryTest, CreateResultWithNullReturnsNull) {
    pgsql_factory factory{config};
    auto* result = factory.create_result(nullptr);
    EXPECT_EQ(result, nullptr);
}

TEST_F(PgsqlFactoryTest, CreateConnectFailureReturnsNull) {
    db_config bad = config;
    bad.host = "127.0.0.1";
    bad.port = ports(static_cast<uint16_t>(1));
    pgsql_factory factory{bad};
    EXPECT_EQ(factory.create_connect(), nullptr);
}

#endif
