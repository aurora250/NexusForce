#include <NeForce/db/redis/redis_result.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_SUPPORT_HIREDIS
#    include <hiredis/hiredis.h>
using namespace neforce;

namespace {
    ::redisReply* parse_reply(const string_view data) {
        ::redisReader* reader = ::redisReaderCreate();
        if (reader == nullptr) {
            return nullptr;
        }
        ::redisReaderFeed(reader, data.data(), data.size());
        void* reply = nullptr;
        ::redisReaderGetReply(reader, &reply);
        ::redisReaderFree(reader);
        return static_cast<::redisReply*>(reply);
    }
} // namespace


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

TEST_F(RedisResultTest, StringReplyExposesSingleValue) {
    auto* reply = parse_reply(string_view("$5\r\nhello\r\n"));
    ASSERT_NE(reply, nullptr);
    redis_result result{reply};
    EXPECT_FALSE(result.empty());
    EXPECT_EQ(result.type(), REDIS_REPLY_STRING);
    EXPECT_FALSE(result.is_nil());
    ASSERT_EQ(result.value_hash().size(), 1u);
    EXPECT_TRUE(result.value_hash()[0].first.empty());
    EXPECT_EQ(result.value_hash()[0].second, string("hello"));
    EXPECT_TRUE(result.key().empty());
    EXPECT_TRUE(result.value().empty());
    ASSERT_TRUE(result.next());
    EXPECT_TRUE(result.key().empty());
    EXPECT_EQ(result.value(), string_view{"hello"});
    EXPECT_FALSE(result.next());
}

TEST_F(RedisResultTest, StringReplyParsesScalarAccessors) {
    auto* truth = parse_reply(string_view("$4\r\ntrue\r\n"));
    ASSERT_NE(truth, nullptr);
    redis_result truth_result{truth};
    EXPECT_TRUE(truth_result.value_bool());
    auto* falsity = parse_reply(string_view("$5\r\nfalse\r\n"));
    ASSERT_NE(falsity, nullptr);
    redis_result false_result{falsity};
    EXPECT_FALSE(false_result.value_bool());
    auto* number = parse_reply(string_view("$2\r\n42\r\n"));
    ASSERT_NE(number, nullptr);
    redis_result number_result{number};
    EXPECT_EQ(number_result.value_int64(), 42);
    EXPECT_DOUBLE_EQ(number_result.value_double(), 42.0);
    auto* word = parse_reply(string_view("$5\r\nhello\r\n"));
    ASSERT_NE(word, nullptr);
    redis_result word_result{word};
    EXPECT_THROW(static_cast<void>(word_result.value_bool()), typecast_exception);
    EXPECT_THROW(static_cast<void>(word_result.value_int64()), typecast_exception);
}

TEST_F(RedisResultTest, StatusAndErrorReplies) {
    auto* status = parse_reply(string_view("+OK\r\n"));
    ASSERT_NE(status, nullptr);
    redis_result status_result{status};
    EXPECT_EQ(status_result.type(), REDIS_REPLY_STATUS);
    EXPECT_FALSE(status_result.empty());
    ASSERT_TRUE(status_result.next());
    EXPECT_EQ(status_result.value(), string_view{"OK"});
    auto* error = parse_reply(string_view("-ERR boom\r\n"));
    ASSERT_NE(error, nullptr);
    redis_result error_result{error};
    EXPECT_EQ(error_result.type(), REDIS_REPLY_ERROR);
    ASSERT_TRUE(error_result.next());
    EXPECT_EQ(error_result.value(), string_view{"ERR boom"});
}

TEST_F(RedisResultTest, IntegerReplyUsesIntegerDirectly) {
    auto* reply = parse_reply(string_view(":42\r\n"));
    ASSERT_NE(reply, nullptr);
    redis_result result{reply};
    EXPECT_EQ(result.type(), REDIS_REPLY_INTEGER);
    EXPECT_FALSE(result.empty());
    ASSERT_EQ(result.value_hash().size(), 1u);
    EXPECT_EQ(result.value_hash()[0].second, string("42"));
    ASSERT_TRUE(result.next());
    EXPECT_EQ(result.value(), string_view{"42"});
    EXPECT_EQ(result.value_int64(), 42);
    EXPECT_TRUE(result.value_bool());
    EXPECT_DOUBLE_EQ(result.value_double(), 42.0);
    auto* negative = parse_reply(string_view(":-7\r\n"));
    ASSERT_NE(negative, nullptr);
    redis_result negative_result{negative};
    EXPECT_EQ(negative_result.value_int64(), -7);
}

TEST_F(RedisResultTest, NilReplyIsEmptyAndThrowsOnScalarParse) {
    auto* reply = parse_reply(string_view("$-1\r\n"));
    ASSERT_NE(reply, nullptr);
    redis_result result{reply};
    EXPECT_TRUE(result.empty());
    EXPECT_TRUE(result.is_nil());
    EXPECT_EQ(result.type(), REDIS_REPLY_NIL);
    EXPECT_FALSE(result.next());
    EXPECT_TRUE(result.key().empty());
    EXPECT_TRUE(result.value().empty());
    EXPECT_TRUE(result.value_hash().empty());
    EXPECT_TRUE(result.value_array().empty());
    EXPECT_THROW(static_cast<void>(result.value_bool()), typecast_exception);
}

TEST_F(RedisResultTest, EvenArrayBecomesKeyValuePairs) {
    auto* reply = parse_reply(string_view("*4\r\n$2\r\nk1\r\n$2\r\nv1\r\n$2\r\nk2\r\n$2\r\nv2\r\n"));
    ASSERT_NE(reply, nullptr);
    redis_result result{reply};
    EXPECT_EQ(result.type(), REDIS_REPLY_ARRAY);
    EXPECT_FALSE(result.empty());
    ASSERT_EQ(result.value_hash().size(), 2u);
    EXPECT_EQ(result.value_hash()[0].first, string("k1"));
    EXPECT_EQ(result.value_hash()[0].second, string("v1"));
    EXPECT_EQ(result.value_hash()[1].first, string("k2"));
    EXPECT_EQ(result.value_hash()[1].second, string("v2"));
    ASSERT_TRUE(result.next());
    EXPECT_EQ(result.key(), string_view{"k1"});
    EXPECT_EQ(result.value(), string_view{"v1"});
    ASSERT_TRUE(result.next());
    EXPECT_EQ(result.key(), string_view{"k2"});
    EXPECT_EQ(result.value(), string_view{"v2"});
    EXPECT_FALSE(result.next());
    auto values = result.value_array();
    ASSERT_EQ(values.size(), 4u);
    EXPECT_EQ(values[0], string("k1"));
    EXPECT_EQ(values[1], string("v1"));
    EXPECT_EQ(values[2], string("k2"));
    EXPECT_EQ(values[3], string("v2"));
}

TEST_F(RedisResultTest, OddArrayFormatsEachElement) {
    auto* reply = parse_reply(string_view("*5\r\n$1\r\na\r\n:12\r\n$-1\r\n*2\r\n$1\r\nx\r\n$1\r\ny\r\n$4\r\ntrue\r\n"));
    ASSERT_NE(reply, nullptr);
    redis_result result{reply};
    EXPECT_EQ(result.type(), REDIS_REPLY_ARRAY);
    EXPECT_FALSE(result.empty());
    EXPECT_TRUE(result.value_hash().empty());
    auto values = result.value_array();
    ASSERT_EQ(values.size(), 5u);
    EXPECT_EQ(values[0], string("a"));
    EXPECT_EQ(values[1], string("12"));
    EXPECT_EQ(values[2], string());
    EXPECT_EQ(values[3], string("x y"));
    EXPECT_EQ(values[4], string("true"));
    ASSERT_TRUE(result.next());
    EXPECT_THROW(static_cast<void>(result.value_bool()), typecast_exception);
    EXPECT_TRUE(result.key().empty());
    EXPECT_TRUE(result.value().empty());
    ASSERT_TRUE(result.next());
    EXPECT_EQ(result.value_int64(), 12);
    ASSERT_TRUE(result.next());
    EXPECT_THROW(static_cast<void>(result.value_bool()), typecast_exception);
    ASSERT_TRUE(result.next());
    EXPECT_THROW(static_cast<void>(result.value_bool()), typecast_exception);
    ASSERT_TRUE(result.next());
    EXPECT_TRUE(result.value_bool());
    EXPECT_FALSE(result.next());
}

TEST_F(RedisResultTest, EmptyArrayIsEmpty) {
    auto* reply = parse_reply(string_view("*0\r\n"));
    ASSERT_NE(reply, nullptr);
    redis_result result{reply};
    EXPECT_EQ(result.type(), REDIS_REPLY_ARRAY);
    EXPECT_TRUE(result.empty());
    EXPECT_FALSE(result.next());
    EXPECT_TRUE(result.value_hash().empty());
    EXPECT_TRUE(result.value_array().empty());
}

TEST_F(RedisResultTest, EmptyStringReply) {
    auto* reply = parse_reply(string_view("$0\r\n\r\n"));
    ASSERT_NE(reply, nullptr);
    redis_result result{reply};
    EXPECT_FALSE(result.empty());
    EXPECT_EQ(result.type(), REDIS_REPLY_STRING);
    ASSERT_EQ(result.value_hash().size(), 1u);
    EXPECT_TRUE(result.value_hash()[0].second.empty());
    ASSERT_TRUE(result.next());
    EXPECT_TRUE(result.value().empty());
}

TEST_F(RedisResultTest, UnsupportedReplyTypeUsesDefaultHandling) {
    auto* reply = parse_reply(string_view(",3.14\r\n"));
    ASSERT_NE(reply, nullptr);
    redis_result result{reply};
    EXPECT_EQ(result.type(), REDIS_REPLY_DOUBLE);
    EXPECT_FALSE(result.empty());
    EXPECT_FALSE(result.is_nil());
    EXPECT_TRUE(result.value_hash().empty());
    EXPECT_TRUE(result.value_array().empty());
    ASSERT_TRUE(result.next());
    EXPECT_THROW(static_cast<void>(result.value_bool()), typecast_exception);
}

#endif
