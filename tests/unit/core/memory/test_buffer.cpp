#include <NeForce/core/async/io/stream.hpp>
#include <NeForce/core/memory/buffer.hpp>
#include <helper/async.hpp>
#include <gtest/gtest.h>
using namespace neforce;

#ifdef NEFORCE_STANDARD_20
namespace {
    class mock_stream : public stream {
    public:
        vector<char> data_;
        size_t read_pos_{0};

        task<result<size_t>> async_read_some(memory_view<char> buffer, cancellation_slot /*unused*/) override {
            const size_t n = min(buffer.size(), data_.size() - read_pos_);
            memory_copy(buffer.data(), data_.data() + read_pos_, n);
            read_pos_ += n;
            co_return n;
        }

        task<result<size_t>> async_write_some(memory_view<const char> buffer, cancellation_slot /*unused*/) override {
            data_.insert(data_.end(), buffer.data(), buffer.data() + buffer.size());
            co_return buffer.size();
        }
    };
} // namespace
#endif


TEST(BufferTest, MutableBuffersSingle) {
    char data[16];
    mutable_buffers bufs(mutable_buffer(data, 16));
    EXPECT_EQ(bufs.size(), 1u);
    EXPECT_EQ(bufs[0].size(), 16u);
}

TEST(BufferTest, MutableBuffersPushBack) {
    char a[8], b[8];
    mutable_buffers bufs;
    bufs.push_back(mutable_buffer(a, 8));
    bufs.push_back(mutable_buffer(b, 8));
    EXPECT_EQ(bufs.size(), 2u);
}

TEST(BufferTest, ConstBuffersSingle) {
    const char data[] = "hello";
    const_buffers bufs(const_buffer(data, 5));
    EXPECT_EQ(bufs.size(), 1u);
}

TEST(BufferTest, DynamicBufferPrepareCommit) {
    dynamic_buffer buf;
    auto bufs = buf.prepare(64);
    EXPECT_GE(bufs[0].size(), 64u);
    buf.commit(10);
    EXPECT_EQ(buf.size(), 10u);
    EXPECT_EQ(string(buf.data(), buf.size()), string(10, '\0'));
}

TEST(BufferTest, DynamicBufferConsume) {
    dynamic_buffer buf;
    buf.prepare(64);
    buf.commit(20);
    buf.consume(5);
    EXPECT_EQ(buf.size(), 15u);
}

TEST(BufferTest, DynamicBufferGrow) {
    dynamic_buffer buf;
    buf.prepare(32);
    buf.commit(32);
    buf.prepare(128);
    EXPECT_GE(buf.capacity(), 160u);
}

TEST(BufferTest, ConsumeCompactsUnreadBytesBeforeAppending) {
    dynamic_buffer buffer;
    auto writable = buffer.prepare(5);
    ASSERT_GE(writable[0].size(), 5u);
    memory_copy(writable[0].data(), "abcde", 5);
    buffer.commit(5);
    buffer.consume(0);
    EXPECT_EQ(string(buffer.data(), buffer.size()), "abcde");
    buffer.consume(2);
    EXPECT_EQ(string(buffer.data(), buffer.size()), "cde");
    writable = buffer.prepare(3);
    memory_copy(writable[0].data(), "fgh", 3);
    buffer.commit(2);
    EXPECT_EQ(string(buffer.data(), buffer.size()), "cdefg");
}

TEST(BufferTest, OverconsumeResetsReadPositionAndRetainsCapacity) {
    dynamic_buffer buffer;
    auto writable = buffer.prepare(7);
    memory_copy(writable[0].data(), "ignored", 7);
    buffer.commit(7);
    const auto capacity = buffer.capacity();
    buffer.consume(100);
    EXPECT_EQ(buffer.size(), 0u);
    EXPECT_EQ(buffer.capacity(), capacity);
    writable = buffer.prepare(1);
    writable[0][0] = 'x';
    buffer.commit(1);
    EXPECT_EQ(string(buffer.data(), buffer.size()), "x");
}

#ifdef NEFORCE_STANDARD_20

TEST(BufferTest, ScatterGatherRead) {
    mock_stream stream;
    const char* data = "abcdefghijklmnop";
    stream.data_.assign(data, data + 16);

    reactor ctx;
    char buf1[4] = {}, buf2[4] = {}, buf3[8] = {};
    mutable_buffers bufs;
    bufs.push_back(memory_view<char>(buf1, 4));
    bufs.push_back(memory_view<char>(buf2, 4));
    bufs.push_back(memory_view<char>(buf3, 8));

    const auto total = test::run(ctx, async_read(stream, bufs));

    ASSERT_TRUE(total);
    EXPECT_EQ(*total, 16u);
    EXPECT_EQ(memory_compare(buf1, "abcd", 4), 0);
    EXPECT_EQ(memory_compare(buf2, "efgh", 4), 0);
    EXPECT_EQ(memory_compare(buf3, "ijklmnop", 8), 0);
}

TEST(BufferTest, ScatterGatherWrite) {
    mock_stream stream;
    reactor ctx;
    string_view d1("hello"), d2(" "), d3("world");
    const_buffers bufs;
    bufs.push_back(memory_view<const char>(d1.data(), d1.size()));
    bufs.push_back(memory_view<const char>(d2.data(), d2.size()));
    bufs.push_back(memory_view<const char>(d3.data(), d3.size()));

    const auto total = test::run(ctx, async_write(stream, bufs));

    ASSERT_TRUE(total);
    EXPECT_EQ(*total, 11u);
    EXPECT_EQ(string_view(stream.data_.data(), stream.data_.size()), "hello world");
}

TEST(BufferTest, DynamicBufferRead) {
    mock_stream stream;
    const char* data = "dynamic_buffer_test";
    stream.data_.assign(data, data + 18);

    reactor ctx;
    dynamic_buffer buf;

    const auto total = test::run(ctx, async_read(stream, buf, 18));

    ASSERT_TRUE(total);
    EXPECT_EQ(*total, 18u);
    EXPECT_EQ(buf.size(), 18u);
    EXPECT_EQ(memory_compare(buf.data(), "dynamic_buffer_test", 18), 0);
}

TEST(BufferTest, EmptyScatterGather) {
    mock_stream stream;
    reactor ctx;
    mutable_buffers bufs;

    const auto total = test::run(ctx, async_read(stream, bufs));
    ASSERT_TRUE(total);
    EXPECT_EQ(*total, 0u);
}

#endif

TEST(BufferTest, SingleBufferSequencesAndEmptyOperations) {
    char data[4]{'a', 'b', 'c', 'd'};
    mutable_buffers mutable_single(mutable_buffer(data, 4));
    EXPECT_EQ(mutable_single.size(), 1U);
    EXPECT_FALSE(mutable_single.empty());
    EXPECT_EQ(mutable_single[0].size(), 4U);
    mutable_buffers empty_mutable;
    EXPECT_TRUE(empty_mutable.empty());
    empty_mutable.push_back(mutable_buffer(data, 2));
    EXPECT_EQ(empty_mutable.size(), 1U);
    const_buffers const_single(const_buffer(data, 4));
    EXPECT_EQ(const_single.size(), 1U);
    EXPECT_FALSE(const_single.empty());
    const_buffers empty_const;
    EXPECT_TRUE(empty_const.empty());
    empty_const.push_back(const_buffer(data, 3));
    EXPECT_EQ(empty_const.size(), 1U);

    dynamic_buffer buffer;
    auto writable = buffer.prepare(0);
    EXPECT_EQ(writable[0].size(), 0U);
    buffer.commit(0);
    EXPECT_EQ(buffer.size(), 0U);
    auto grown = buffer.prepare(8);
    EXPECT_EQ(grown[0].size(), 8U);
}

TEST(BufferTest, SequencePushBackReusesSpareCapacity) {
    char data[8] = {};
    mutable_buffers buffers(mutable_buffer(data, 8));
    for (int i = 0; i < 4; ++i) {
        buffers.push_back(mutable_buffer(data + i, 1));
    }
    EXPECT_EQ(buffers.size(), 5u);
    EXPECT_EQ(buffers[4].data(), data + 3);
    EXPECT_EQ(buffers[4].size(), 1u);

    const_buffers constants(const_buffer(data, 8));
    for (int i = 0; i < 4; ++i) {
        constants.push_back(const_buffer(data + i, 1));
    }
    EXPECT_EQ(constants.size(), 5u);
    EXPECT_EQ(constants[4].data(), data + 3);
    EXPECT_EQ(constants[4].size(), 1u);
}

TEST(BufferTest, PrepareExactlyAtRemainingCapacityKeepsStorage) {
    dynamic_buffer buffer;
    auto prepared = buffer.prepare(8);
    const auto capacity = buffer.capacity();
    buffer.commit(3);
    auto exact = buffer.prepare(capacity - 3);
    EXPECT_EQ(buffer.capacity(), capacity);
    EXPECT_EQ(exact[0].data(), prepared[0].data() + 3);
    EXPECT_EQ(exact[0].size(), capacity - 3);
}

TEST(BufferTest, ConsumeExactlyAllWrittenDataResetsToStart) {
    dynamic_buffer buffer;
    auto writable = buffer.prepare(4);
    memory_copy(writable[0].data(), "abcd", 4);
    buffer.commit(4);
    const auto capacity = buffer.capacity();
    buffer.consume(4);
    EXPECT_EQ(buffer.size(), 0u);
    EXPECT_EQ(buffer.capacity(), capacity);
    writable = buffer.prepare(2);
    writable[0][0] = 'x';
    writable[0][1] = 'y';
    buffer.commit(2);
    EXPECT_EQ(string(buffer.data(), buffer.size()), "xy");
}
