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

TEST_F(LinuxIoQueueTest, SmallAndZeroEntryCountsOpenSuccessfully) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }
    io_queue single(1);
    EXPECT_TRUE(single.is_open());
    io_queue zero(0);
    EXPECT_TRUE(zero.is_open());
    EXPECT_EQ(zero.pending(), 0u);
}

TEST_F(LinuxIoQueueTest, ReadyAndBoundedDrainConsumeCompletions) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }
    io_queue queue;
    ASSERT_TRUE(queue.is_open());
    char first[4]{};
    char second[4]{};
    int calls = 0;
    const auto first_token = queue.submit_read(-1, first, sizeof(first), 0, [&](error_code, size_t) { ++calls; });
    const auto second_token = queue.submit_read(-1, second, sizeof(second), 0, [&](error_code, size_t) { ++calls; });
    ASSERT_NE(first_token, 0u);
    ASSERT_NE(second_token, 0u);
    EXPECT_EQ(queue.pending(), 2u);

    for (int i = 0; i < 1000 && queue.ready() == 0; ++i) {
        this_thread::sleep_for(milliseconds(1));
    }
    EXPECT_GT(queue.ready(), 0u);
    const size_t first_drained = queue.drain(1);
    EXPECT_EQ(first_drained, 1u);
    EXPECT_EQ(queue.pending(), 1u);
    for (int i = 0; i < 1000 && queue.pending() != 0; ++i) {
        (void) queue.drain(1);
        if (queue.pending() != 0) {
            this_thread::sleep_for(milliseconds(1));
        }
    }
    EXPECT_EQ(queue.pending(), 0u);
    EXPECT_EQ(calls, 2);
}

TEST_F(LinuxIoQueueTest, FixedBufferReadWriteAndInvalidRegistrations) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }
    io_queue queue;
    ASSERT_TRUE(queue.is_open());
    char fixed_data[3] = {'X', 'Y', 'Z'};
    const void* buffers[1] = {fixed_data};
    size_t sizes[1] = {sizeof(fixed_data)};
    EXPECT_FALSE(queue.register_buffers(nullptr, sizes, 1));
    EXPECT_FALSE(queue.register_buffers(buffers, nullptr, 1));
    EXPECT_FALSE(queue.register_buffers(buffers, sizes, 0));
    ASSERT_TRUE(queue.register_buffers(buffers, sizes, 1));

    error_code write_error{make_error_code(errc::io_error)};
    size_t written = 0;
    const auto write_token = queue.submit_write_fixed(fd_, fixed_data, sizeof(fixed_data), 0, 0,
                                                      [&](const error_code error, const size_t count) {
                                                          write_error = error;
                                                          written = count;
                                                      });
    ASSERT_NE(write_token, 0u);
    ASSERT_EQ(drain_with_poll(queue, 2000), 1);
    EXPECT_FALSE(write_error);
    EXPECT_EQ(written, 3u);

    error_code read_error{make_error_code(errc::io_error)};
    size_t read_bytes = 0;
    const auto read_token = queue.submit_read_fixed(fd_, fixed_data, sizeof(fixed_data), 0, 0,
                                                    [&](const error_code error, const size_t count) {
                                                        read_error = error;
                                                        read_bytes = count;
                                                    });
    ASSERT_NE(read_token, 0u);
    ASSERT_EQ(drain_with_poll(queue, 2000), 1);
    EXPECT_FALSE(read_error);
    EXPECT_EQ(read_bytes, 3u);
    EXPECT_EQ(string(fixed_data, 3), "XYZ");
}

TEST_F(LinuxIoQueueTest, AcceptAndConnectReportCompletionErrors) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }
    io_queue queue;
    ASSERT_TRUE(queue.is_open());

    bool accept_called = false;
    error_code accept_error;
    size_t accept_bytes = 99;
    const auto accept_token = queue.submit_accept(-1, [&](const error_code error, const size_t count) {
        accept_called = true;
        accept_error = error;
        accept_bytes = count;
    });
    ASSERT_NE(accept_token, 0u);
    for (int i = 0; i < 50 && !accept_called; ++i) {
        drain_with_poll(queue, 100);
    }
    EXPECT_TRUE(accept_called);
    EXPECT_TRUE(accept_error);
    EXPECT_EQ(accept_bytes, 0u);

    char address[16]{};
    bool connect_called = false;
    error_code connect_error;
    size_t connect_bytes = 99;
    const auto connect_token =
            queue.submit_connect(-1, address, sizeof(address), [&](const error_code error, const size_t count) {
                connect_called = true;
                connect_error = error;
                connect_bytes = count;
            });
    ASSERT_NE(connect_token, 0u);
    for (int i = 0; i < 50 && !connect_called; ++i) {
        drain_with_poll(queue, 100);
    }
    EXPECT_TRUE(connect_called);
    EXPECT_TRUE(connect_error);
    EXPECT_EQ(connect_bytes, 0u);
}

TEST_F(LinuxIoQueueTest, CancelUnknownTokenAndClosedQueueQueries) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }
    io_queue queue;
    ASSERT_TRUE(queue.is_open());
    EXPECT_FALSE(queue.cancel(0x123456789ULL));
    EXPECT_EQ(queue.ready(), 0u);
    EXPECT_EQ(queue.drain(0), 0u);

    char buffer[4]{};
    const auto token = queue.submit_read(fd_, buffer, sizeof(buffer), 0, [](error_code, size_t) {});
    ASSERT_NE(token, 0u);
    EXPECT_TRUE(queue.cancel(token));
    queue.close();
    EXPECT_FALSE(queue.is_open());
    EXPECT_EQ(queue.native_handle(), -1);
    EXPECT_EQ(queue.pending(), 0u);
    EXPECT_EQ(queue.ready(), 0u);
    EXPECT_EQ(queue.drain(), 0u);
    EXPECT_FALSE(queue.cancel(token));
    EXPECT_EQ(queue.submit_read(fd_, buffer, sizeof(buffer), 0, [](error_code, size_t) {}), 0u);
    EXPECT_EQ(queue.submit_write(fd_, buffer, sizeof(buffer), 0, [](error_code, size_t) {}), 0u);
}

#endif // NEFORCE_PLATFORM_LINUX
