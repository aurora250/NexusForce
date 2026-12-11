#include <NeForce/db/redis/redis_result.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_SUPPORT_HIREDIS
using namespace neforce;

class RedisResultTest : public ::testing::Test {};

TEST_F(RedisResultTest, DefaultConstructorCreatesEmpty) {
    redis_result result;
    EXPECT_TRUE(result.empty());
}

TEST_F(RedisResultTest, DefaultConstructorTypeIsNegative) {
    redis_result result;
    EXPECT_EQ(result.type(), -1);
}

TEST_F(RedisResultTest, DefaultConstructorIsNotNil) {
    redis_result result;
    EXPECT_FALSE(result.is_nil());
}

TEST_F(RedisResultTest, NullReplyIsEmpty) {
    redis_result result{nullptr};
    EXPECT_TRUE(result.empty());
}

TEST_F(RedisResultTest, ValueHashIsEmptyByDefault) {
    redis_result result;
    EXPECT_TRUE(result.value_hash().empty());
}

#endif
