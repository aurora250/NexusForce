#include <NeForce/db/sqlite/sqlite_connect.hpp>
#include <gtest/gtest.h>
using namespace neforce;
#ifdef NEFORCE_SUPPORT_SQLITE3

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

#endif
