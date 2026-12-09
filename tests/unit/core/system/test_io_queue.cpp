#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/system/io_queue.hpp>
#include <NeForce/core/system/process.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_PLATFORM_LINUX
#    include <poll.h>
#endif
using namespace neforce;
#ifdef NEFORCE_PLATFORM_LINUX

namespace {
    int drain_with_poll(io_queue& queue, const int timeout_ms) {
        ::pollfd entry{};
        entry.fd = queue.native_handle();
        entry.events = POLLIN;
        if (::poll(&entry, 1, timeout_ms) <= 0) {
            return 0;
        }
        return static_cast<int>(queue.drain());
    }
} // namespace


class LinuxIoQueueTest : public ::testing::Test {
protected:
    void SetUp() override {
        path_ = filesystem::temp_directory() / path("nf_linux_io_queue_" + to_string(process::current_id()) + ".tmp");
        ASSERT_TRUE(files_.open(path_, false, file_access::read_write, file_shared::share_read_write,
                                file_creation::create_force));
        const string content = "abcdefghijklmnopqrstuvwxyz";
        ASSERT_EQ(files_.write(content), content.size());
        ASSERT_TRUE(files_.flush());
        fd_ = files_.native_handle();
        ASSERT_GE(fd_, 0);
    }

    void TearDown() override {
        files_.close();
        filesystem::remove(path_);
    }

    file files_;
    path path_;
    int fd_{-1};
};

TEST_F(LinuxIoQueueTest, OpensWithPollableHandle) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    io_queue queue;
    EXPECT_TRUE(queue.is_open());
    EXPECT_GE(queue.native_handle(), 0);
    EXPECT_EQ(queue.pending(), 0u);
}

TEST_F(LinuxIoQueueTest, ReadCompletesOnDrain) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    io_queue queue;
    ASSERT_TRUE(queue.is_open());

    char buffer[9]{};
    error_code ec{make_error_code(errc::io_error)};
    size_t bytes = 0;
    const auto token = queue.submit_read(fd_, buffer, 8, 2, [&](const error_code error, const size_t count) {
        ec = error;
        bytes = count;
    });
    ASSERT_NE(token, 0u);
    EXPECT_EQ(queue.pending(), 1u);
    ASSERT_EQ(drain_with_poll(queue, 2000), 1);
    EXPECT_FALSE(ec);
    EXPECT_EQ(bytes, 8u);
    EXPECT_EQ(string(buffer), "cdefghij");
    EXPECT_EQ(queue.pending(), 0u);
}

TEST_F(LinuxIoQueueTest, WriteCompletesOnDrain) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    io_queue queue;
    ASSERT_TRUE(queue.is_open());

    const string payload = "XYZ";
    error_code ec{make_error_code(errc::io_error)};
    size_t bytes = 0;
    const auto token =
            queue.submit_write(fd_, payload.data(), payload.size(), 0, [&](const error_code error, const size_t count) {
                ec = error;
                bytes = count;
            });
    ASSERT_NE(token, 0u);
    ASSERT_EQ(drain_with_poll(queue, 2000), 1);
    EXPECT_FALSE(ec);
    EXPECT_EQ(bytes, 3u);

    char check[4]{};
    ASSERT_TRUE(files_.seek(0, file_pointer::begin));
    EXPECT_EQ(files_.read(check, 3), 3u);
    EXPECT_EQ(string(check), "XYZ");
}

TEST_F(LinuxIoQueueTest, ReadOnInvalidFdReportsError) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    io_queue queue;
    ASSERT_TRUE(queue.is_open());

    char buffer[4]{};
    bool called = false;
    error_code ec;
    size_t bytes = 99;
    const auto token =
            queue.submit_read(-1, buffer, sizeof(buffer), 0, [&](const error_code error, const size_t count) {
                called = true;
                ec = error;
                bytes = count;
            });
    ASSERT_NE(token, 0u);
    ASSERT_EQ(drain_with_poll(queue, 2000), 1);
    EXPECT_TRUE(called);
    EXPECT_TRUE(ec);
    EXPECT_EQ(bytes, 0u);
}

TEST_F(LinuxIoQueueTest, ZeroSizeIsRejected) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    io_queue queue;
    ASSERT_TRUE(queue.is_open());

    char buffer[1]{};
    const auto token = queue.submit_read(fd_, buffer, 0, 0, [](error_code, size_t) {});
    EXPECT_EQ(token, 0u);
    EXPECT_EQ(queue.pending(), 0u);
}

TEST_F(LinuxIoQueueTest, DrainWithoutCompletionsReturnsZero) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    io_queue queue;
    ASSERT_TRUE(queue.is_open());
    EXPECT_EQ(queue.drain(), 0u);
}

TEST_F(LinuxIoQueueTest, CancelInFlightReadReportsAborted) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    neforce::pipe source(false);

    io_queue queue;
    ASSERT_TRUE(queue.is_open());

    char buffer[16]{};
    int calls = 0;
    error_code ec;
    size_t bytes = 99;
    const auto token = queue.submit_read(source.native_read_handle(), buffer, sizeof(buffer), 0,
                                         [&](const error_code error, const size_t count) {
                                             ++calls;
                                             ec = error;
                                             bytes = count;
                                         });
    ASSERT_NE(token, 0u);
    EXPECT_TRUE(queue.cancel(token));
    for (int i = 0; i < 50 && calls == 0; ++i) {
        drain_with_poll(queue, 100);
    }
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(ec.value(), static_cast<int>(errc::operation_canceled));
    EXPECT_EQ(bytes, 0u);
}

TEST_F(LinuxIoQueueTest, CloseDropsPendingWork) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    io_queue queue;
    ASSERT_TRUE(queue.is_open());

    char buffer[8]{};
    int calls = 0;
    const auto token = queue.submit_read(fd_, buffer, sizeof(buffer), 0, [&](error_code, size_t) { ++calls; });
    ASSERT_NE(token, 0u);
    EXPECT_EQ(queue.pending(), 1u);

    queue.close();
    EXPECT_FALSE(queue.is_open());
    EXPECT_EQ(queue.pending(), 0u);
    EXPECT_EQ(queue.drain(), 0u);
    EXPECT_EQ(calls, 0);
}

#endif // NEFORCE_PLATFORM_LINUX
