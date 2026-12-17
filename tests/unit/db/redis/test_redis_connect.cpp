#include <NeForce/db/redis/redis_connect.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_SUPPORT_HIREDIS
using namespace neforce;

// The character-set API is deprecated on purpose: this suite verifies it stays safe to call.
#    if defined(NEFORCE_COMPILER_CLANG)
#        pragma clang diagnostic ignored "-Wdeprecated-declarations"
#    elif defined(NEFORCE_COMPILER_GCC)
#        pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#    elif defined(NEFORCE_COMPILER_MSVC)
#        pragma warning(disable : 4996)
#    endif

class RedisConnectTest : public ::testing::Test {
protected:
    redis_connect conn;
};

TEST_F(RedisConnectTest, DefaultConstructedIsNotConnected) { EXPECT_FALSE(conn.connected()); }

TEST_F(RedisConnectTest, CloseOnUnconnectedIsSafe) {
    EXPECT_NO_THROW(conn.close());
    EXPECT_FALSE(conn.connected());
}

TEST_F(RedisConnectTest, NativeHandleIsNullBeforeConnect) { EXPECT_EQ(conn.native_handle(), nullptr); }

TEST_F(RedisConnectTest, GetErrnoIsZeroBeforeConnect) { EXPECT_EQ(conn.get_errno(), 0); }

TEST_F(RedisConnectTest, IsValidWithoutConnectReturnsFalse) { EXPECT_FALSE(conn.is_valid()); }

TEST_F(RedisConnectTest, SetBeforeConnectReturnsFalse) { EXPECT_FALSE(conn.set("key", "value")); }

TEST_F(RedisConnectTest, SetexBeforeConnectReturnsFalse) { EXPECT_FALSE(conn.setex("key", "value", 60)); }

TEST_F(RedisConnectTest, GetBeforeConnectReturnsNull) {
    auto result = conn.get("key");
    EXPECT_EQ(result, nullptr);
}

TEST_F(RedisConnectTest, DelBeforeConnectReturnsFalse) { EXPECT_FALSE(conn.del("key")); }

TEST_F(RedisConnectTest, ExistsBeforeConnectReturnsFalse) { EXPECT_FALSE(conn.exists("key")); }

TEST_F(RedisConnectTest, ExpireBeforeConnectReturnsFalse) { EXPECT_FALSE(conn.expire("key", 60)); }

TEST_F(RedisConnectTest, HsetBeforeConnectReturnsFalse) { EXPECT_FALSE(conn.hset("hash", "field", "value")); }

TEST_F(RedisConnectTest, HgetBeforeConnectReturnsNull) {
    auto result = conn.hget("hash", "field");
    EXPECT_EQ(result, nullptr);
}

TEST_F(RedisConnectTest, HgetallBeforeConnectReturnsNull) {
    auto result = conn.hgetall("hash");
    EXPECT_EQ(result, nullptr);
}

TEST_F(RedisConnectTest, LpushBeforeConnectReturnsFalse) { EXPECT_FALSE(conn.lpush("list", "value")); }

TEST_F(RedisConnectTest, RpushBeforeConnectReturnsFalse) { EXPECT_FALSE(conn.rpush("list", "value")); }

TEST_F(RedisConnectTest, LrangeBeforeConnectReturnsNull) {
    auto result = conn.lrange("list", 0, -1);
    EXPECT_EQ(result, nullptr);
}

TEST_F(RedisConnectTest, SaddBeforeConnectReturnsFalse) { EXPECT_FALSE(conn.sadd("set", "member")); }

TEST_F(RedisConnectTest, SmembersBeforeConnectReturnsNull) {
    auto result = conn.smembers("set");
    EXPECT_EQ(result, nullptr);
}

TEST_F(RedisConnectTest, GetCharacterSetReturnsEmpty) { EXPECT_TRUE(conn.get_character_set().empty()); }

TEST_F(RedisConnectTest, SetCharacterSetReturnsFalse) { EXPECT_FALSE(conn.set_character_set("UTF8")); }

TEST_F(RedisConnectTest, BeginBeforeConnectReturnsFalse) { EXPECT_FALSE(conn.begin()); }

TEST_F(RedisConnectTest, CommitBeforeConnectReturnsFalse) { EXPECT_FALSE(conn.commit()); }

TEST_F(RedisConnectTest, RollbackBeforeConnectReturnsFalse) { EXPECT_FALSE(conn.rollback()); }

TEST_F(RedisConnectTest, InitialErrorStateIsEmpty) {
    EXPECT_TRUE(conn.get_error().empty());
    EXPECT_EQ(conn.get_errno(), 0u);
}

TEST_F(RedisConnectTest, ConnectToUnavailablePortFails) {
    db_config cfg = db_config::for_redis("0");
    cfg.host = "127.0.0.1";
    cfg.port = ports(static_cast<uint16_t>(1));
    cfg.password = "secret";
    EXPECT_FALSE(conn.connect(cfg));
    EXPECT_FALSE(conn.connected());
    EXPECT_EQ(conn.native_handle(), nullptr);
    EXPECT_FALSE(conn.get_error().empty());
    EXPECT_NE(conn.get_errno(), 0u);
}

TEST_F(RedisConnectTest, ReconnectToUnavailablePortFails) {
    db_config cfg = db_config::for_redis("0");
    cfg.host = "127.0.0.1";
    cfg.port = ports(static_cast<uint16_t>(1));
    EXPECT_FALSE(conn.reconnect(cfg));
    EXPECT_FALSE(conn.connected());
    EXPECT_EQ(conn.native_handle(), nullptr);
    EXPECT_FALSE(conn.get_error().empty());
    EXPECT_NE(conn.get_errno(), 0u);
}

class RedisFactoryTest : public ::testing::Test {
protected:
    db_config config{db_config::for_redis("0")};
};

TEST_F(RedisFactoryTest, FactoryConstruction) {
    redis_factory factory{config};
    SUCCEED();
}

TEST_F(RedisFactoryTest, CreateResultWithNullCreatesValidResult) {
    redis_factory factory{config};
    auto* result = factory.create_result(nullptr);
    ASSERT_NE(result, nullptr);
    delete result;
}

TEST_F(RedisFactoryTest, CreateConnectFailureReturnsNull) {
    db_config bad = config;
    bad.host = "127.0.0.1";
    bad.port = ports(static_cast<uint16_t>(1));
    redis_factory factory{bad};
    EXPECT_EQ(factory.create_connect(), nullptr);
}

#endif
