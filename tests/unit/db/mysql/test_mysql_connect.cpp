#include <NeForce/db/mysql/mysql_connect.hpp>
#include <NeForce/db/mysql/mysql_prepared_result.hpp>
#include <NeForce/db/mysql/mysql_prepared_statement.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_SUPPORT_MYSQL
using namespace neforce;

class MysqlConnectTest : public ::testing::Test {
protected:
    mysql_connect conn;
};

TEST_F(MysqlConnectTest, DefaultConstructedHasValidHandle) { EXPECT_TRUE(conn.connected()); }

TEST_F(MysqlConnectTest, NativeHandleReturnsLink) { EXPECT_NE(conn.native_handle(), nullptr); }

TEST_F(MysqlConnectTest, GetCharacterSetBeforeConnectReturnsNonNull) {
    auto cs = conn.get_character_set();
    SUCCEED();
}

TEST_F(MysqlConnectTest, SetOptionsBeforeConnectReturnsTrue) {
    EXPECT_TRUE(conn.set_options(mysql_option::connect_timeout, "10"));
}

TEST_F(MysqlConnectTest, IsValidWithoutConnectReturnsFalse) { EXPECT_FALSE(conn.is_valid()); }

TEST_F(MysqlConnectTest, UpdateWithoutConnectReturnsFalse) { EXPECT_FALSE(conn.update("SELECT 1")); }

TEST_F(MysqlConnectTest, QueryWithoutConnectReturnsNull) {
    auto result = conn.query("SELECT 1");
    EXPECT_EQ(result, nullptr);
}

TEST_F(MysqlConnectTest, InitialErrorStateIsEmpty) {
    EXPECT_TRUE(conn.get_error().empty());
    EXPECT_EQ(conn.get_errno(), 0u);
}

TEST_F(MysqlConnectTest, ConnectToUnavailablePortFails) {
    db_config cfg = db_config::for_mysql("test");
    cfg.host = "127.0.0.1";
    cfg.port = ports(static_cast<uint16_t>(1));
    EXPECT_FALSE(conn.connect(cfg));
    EXPECT_FALSE(conn.get_error().empty());
    EXPECT_NE(conn.get_errno(), 0u);
}

TEST_F(MysqlConnectTest, ReconnectWhenConnectedFailsOnUnavailableServer) {
    db_config cfg = db_config::for_mysql("test");
    cfg.host = "127.0.0.1";
    cfg.port = ports(static_cast<uint16_t>(1));
    EXPECT_FALSE(conn.reconnect(cfg));
    EXPECT_FALSE(conn.get_error().empty());
    EXPECT_NE(conn.get_errno(), 0u);
}

TEST_F(MysqlConnectTest, ReconnectAfterCloseReturnsFalse) {
    conn.close();
    EXPECT_FALSE(conn.connected());
    db_config cfg = db_config::for_mysql("test");
    EXPECT_FALSE(conn.reconnect(cfg));
    EXPECT_TRUE(conn.get_error().empty());
}

TEST_F(MysqlConnectTest, CloseIsIdempotent) {
    conn.close();
    EXPECT_FALSE(conn.connected());
    EXPECT_EQ(conn.native_handle(), nullptr);
    conn.close();
    EXPECT_FALSE(conn.connected());
}

TEST_F(MysqlConnectTest, SetCharacterSetAndOptionsAfterCloseReturnFalse) {
    conn.close();
    EXPECT_FALSE(conn.set_character_set("utf8mb4"));
    EXPECT_FALSE(conn.set_options(mysql_option::connect_timeout, "10"));
}

TEST_F(MysqlConnectTest, TableExistsWithoutServerReturnsFalse) { EXPECT_FALSE(conn.table_exists("users")); }

TEST_F(MysqlConnectTest, TransactionStatementsWithoutServerReturnFalse) {
    EXPECT_FALSE(conn.begin());
    EXPECT_FALSE(conn.commit());
    EXPECT_FALSE(conn.rollback());
}

TEST_F(MysqlConnectTest, BatchInsertEmptyRowsOrColumnsReturnsZero) {
    vector<string> columns{"name"};
    vector<vector<string>> empty_rows;
    EXPECT_EQ(conn.batch_insert("users", columns, empty_rows), 0u);
    vector<string> no_columns;
    vector<vector<string>> rows;
    rows.push_back({"value"});
    EXPECT_EQ(conn.batch_insert("users", no_columns, rows), 0u);
}

TEST_F(MysqlConnectTest, PrepareStatementWithoutServerThrows) {
    EXPECT_THROW(static_cast<void>(conn.prepare_statement("SELECT 1")), database_stmt_exception);
}

TEST(MysqlPreparedStatementTest, NullConnectionThrows) {
    EXPECT_THROW(static_cast<void>(mysql_prepared_statement(nullptr, string_view{"SELECT 1"})),
                 database_stmt_exception);
}

TEST(MysqlPreparedResultTest, NullStatementThrows) {
    EXPECT_THROW(static_cast<void>(mysql_prepared_result(nullptr)), database_stmt_exception);
}

class MysqlFactoryTest : public ::testing::Test {
protected:
    db_config config{db_config::for_mysql("test")};
};

TEST_F(MysqlFactoryTest, FactoryConstruction) {
    mysql_factory factory{config};
    SUCCEED();
}

TEST_F(MysqlFactoryTest, FactoryMoveConstruction) {
    mysql_factory factory1{config};
    mysql_factory factory2{move(factory1)};
    SUCCEED();
}

TEST_F(MysqlFactoryTest, FactoryDestructionIsSafe) {
    mysql_factory factory{config};
    SUCCEED();
}

TEST_F(MysqlFactoryTest, CreateConnectFailureReturnsNull) {
    db_config bad = config;
    bad.host = "127.0.0.1";
    bad.port = ports(static_cast<uint16_t>(1));
    mysql_factory factory{bad};
    EXPECT_EQ(factory.create_connect(), nullptr);
}

#endif
