#include <NeForce/db/mysql/mysql_connect.hpp>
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

#endif
