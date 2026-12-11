#include <NeForce/db/pgsql/pgsql_connect.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_SUPPORT_POSTGRESQL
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

#endif
