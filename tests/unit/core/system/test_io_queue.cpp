#include <NeForce/core/exception/system_exception.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/system/io_queue.hpp>
#include <NeForce/core/system/process.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_PLATFORM_LINUX
#    include <NeForce/core/atomic/atomic.hpp>
#    include <NeForce/core/thread/thread.hpp>
#    include <fcntl.h>
#    include <poll.h>
#    include <sys/mman.h>
#    include <sys/wait.h>
#    include <unistd.h>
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

    class stdin_scope {
    public:
        stdin_scope() :
        saved_(::fcntl(0, F_DUPFD, 10)) {
            ::close(0);
        }

        ~stdin_scope() {
            ::close(0);
            if (saved_ >= 0) {
                ::dup2(saved_, 0);
                ::close(saved_);
            }
        }

        stdin_scope(const stdin_scope&) = delete;
        stdin_scope& operator=(const stdin_scope&) = delete;

    private:
        int saved_;
    };

    bool fill_unsubmitted_submissions(io_queue& queue, const int data_fd, char* buffer, const size_t count,
                                      const bool restore_handle) {
        const int ring = queue.native_handle();
        const int saved = ::dup(ring);
        if (saved < 0) {
            return false;
        }
        const int devnull = ::open("/dev/null", O_RDONLY);
        if (devnull < 0) {
            ::close(saved);
            return false;
        }
        bool ok = ::dup2(devnull, ring) >= 0;
        ::close(devnull);
        auto noop = [](error_code, size_t) {};
        for (size_t i = 0; ok && i < count; ++i) {
            if (queue.submit_read(data_fd, buffer, 1, 0, noop) != 0u) {
                ok = false;
            }
        }
        if (restore_handle && ::dup2(saved, ring) < 0) {
            ok = false;
        }
        ::close(saved);
        return ok;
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

TEST_F(LinuxIoQueueTest, OpensWithLowestDescriptorWhenStdinClosed) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    stdin_scope scope;
    io_queue queue;
    ASSERT_TRUE(queue.is_open());
    EXPECT_EQ(queue.native_handle(), 0);

    char buffer[5]{};
    error_code ec{make_error_code(errc::io_error)};
    size_t bytes = 0;
    const auto token = queue.submit_read(fd_, buffer, 4, 0, [&](const error_code error, const size_t count) {
        ec = error;
        bytes = count;
    });
    ASSERT_NE(token, 0u);
    ASSERT_EQ(drain_with_poll(queue, 2000), 1);
    EXPECT_FALSE(ec);
    EXPECT_EQ(bytes, 4u);
    EXPECT_EQ(string(buffer), "abcd");
}

TEST_F(LinuxIoQueueTest, InvalidEntryCountLeavesQueueClosed) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    io_queue queue(static_cast<size_t>(-1));
    EXPECT_FALSE(queue.is_open());
    EXPECT_EQ(queue.native_handle(), -1);
    EXPECT_EQ(queue.pending(), 0u);
    EXPECT_EQ(queue.ready(), 0u);
    EXPECT_EQ(queue.drain(), 0u);
    EXPECT_FALSE(queue.cancel(1u));
    char buffer[1]{};
    EXPECT_EQ(queue.submit_read(fd_, buffer, sizeof(buffer), 0, [](error_code, size_t) {}), 0u);
    EXPECT_FALSE(queue.register_buffers(nullptr, nullptr, 0));
    queue.close();
    EXPECT_FALSE(queue.is_open());
}

TEST_F(LinuxIoQueueTest, SubmitFailuresCleanUpPendingOperations) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    io_queue queue;
    ASSERT_TRUE(queue.is_open());
    const int ring = queue.native_handle();
    const int replacement = ::open("/dev/null", O_RDONLY);
    ASSERT_GE(replacement, 0);
    ASSERT_NE(replacement, ring);
    ASSERT_NE(::dup2(replacement, ring), -1);
    ::close(replacement);
    auto noop = [](error_code, size_t) {};
    char buffer[4]{};
    EXPECT_EQ(queue.submit_read(fd_, buffer, sizeof(buffer), 0, noop), 0u);
    EXPECT_EQ(queue.pending(), 0u);
    EXPECT_EQ(queue.submit_write(fd_, buffer, sizeof(buffer), 0, noop), 0u);
    EXPECT_EQ(queue.pending(), 0u);
    EXPECT_EQ(queue.submit_read_fixed(fd_, buffer, sizeof(buffer), 0, 0, noop), 0u);
    EXPECT_EQ(queue.pending(), 0u);
    EXPECT_EQ(queue.submit_write_fixed(fd_, buffer, sizeof(buffer), 0, 0, noop), 0u);
    EXPECT_EQ(queue.pending(), 0u);
    EXPECT_EQ(queue.submit_accept(-1, noop), 0u);
    EXPECT_EQ(queue.pending(), 0u);
    EXPECT_EQ(queue.submit_connect(-1, buffer, sizeof(buffer), noop), 0u);
    EXPECT_EQ(queue.pending(), 0u);
    queue.close();
    EXPECT_FALSE(queue.is_open());
}

TEST_F(LinuxIoQueueTest, NullBufferAndZeroSizeSubmissionsAreRejected) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    io_queue queue;
    ASSERT_TRUE(queue.is_open());
    auto noop = [](error_code, size_t) {};
    char buffer[4]{};
    EXPECT_EQ(queue.submit_read(fd_, nullptr, sizeof(buffer), 0, noop), 0u);
    EXPECT_EQ(queue.submit_write(fd_, nullptr, sizeof(buffer), 0, noop), 0u);
    EXPECT_EQ(queue.submit_read(fd_, buffer, 0, 0, noop), 0u);
    EXPECT_EQ(queue.submit_write(fd_, buffer, 0, 0, noop), 0u);
    EXPECT_EQ(queue.submit_read_fixed(fd_, nullptr, sizeof(buffer), 0, 0, noop), 0u);
    EXPECT_EQ(queue.submit_read_fixed(fd_, buffer, 0, 0, 0, noop), 0u);
    EXPECT_EQ(queue.submit_write_fixed(fd_, nullptr, sizeof(buffer), 0, 0, noop), 0u);
    EXPECT_EQ(queue.submit_write_fixed(fd_, buffer, 0, 0, 0, noop), 0u);
    EXPECT_EQ(queue.pending(), 0u);
}

TEST_F(LinuxIoQueueTest, ClosedQueueRejectsBufferRegistration) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    io_queue queue;
    ASSERT_TRUE(queue.is_open());
    char data[2]{};
    const void* buffers[1] = {data};
    size_t sizes[1] = {sizeof(data)};
    queue.close();
    EXPECT_FALSE(queue.register_buffers(buffers, sizes, 1));
    EXPECT_FALSE(queue.register_buffers(buffers, sizes, 0));
}

TEST_F(LinuxIoQueueTest, ExhaustedRingRetriesSubmissionThroughWorkingHandle) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    io_queue source(2);
    io_queue target(4);
    ASSERT_TRUE(source.is_open());
    ASSERT_TRUE(target.is_open());
    static char source_buffer[4]{};
    static char target_buffer[4]{};
    ASSERT_TRUE(fill_unsubmitted_submissions(source, fd_, source_buffer, 2, true));
    ASSERT_TRUE(fill_unsubmitted_submissions(target, fd_, target_buffer, 3, true));
    ASSERT_NE(::dup2(target.native_handle(), source.native_handle()), -1);
    auto noop = [](error_code, size_t) {};
    EXPECT_EQ(source.submit_read(fd_, source_buffer, 1, 0, noop), 0u);
    EXPECT_EQ(source.pending(), 0u);
    source.close();
    target.close();
    EXPECT_FALSE(source.is_open());
}

TEST_F(LinuxIoQueueTest, RestoredExhaustedRingCompletesDeferredSubmission) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    io_queue queue(2);
    ASSERT_TRUE(queue.is_open());
    static char buffer[4]{};
    auto noop = [](error_code, size_t) {};
    ASSERT_TRUE(fill_unsubmitted_submissions(queue, fd_, buffer, 2, true));
    const auto token = queue.submit_read(fd_, buffer, 1, 0, noop);
    EXPECT_NE(token, 0u);
    EXPECT_EQ(queue.pending(), 1u);
    queue.close();
}

TEST_F(LinuxIoQueueTest, RegisterBuffersStopsAtCountAndDoesNotTouchGuardPage) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    const long page_size = ::sysconf(_SC_PAGESIZE);
    ASSERT_GT(page_size, 0);
    void* buffer_region = ::mmap(nullptr, static_cast<size_t>(page_size) * 2, PROT_READ | PROT_WRITE,
                                 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    ASSERT_NE(buffer_region, MAP_FAILED);
    void* size_region = ::mmap(nullptr, static_cast<size_t>(page_size) * 2, PROT_READ | PROT_WRITE,
                               MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    ASSERT_NE(size_region, MAP_FAILED);
    ASSERT_EQ(::mprotect(static_cast<char*>(buffer_region) + page_size, static_cast<size_t>(page_size), PROT_NONE), 0);
    ASSERT_EQ(::mprotect(static_cast<char*>(size_region) + page_size, static_cast<size_t>(page_size), PROT_NONE), 0);
    static char payload[4]{};
    const void** buffers = reinterpret_cast<const void**>(static_cast<char*>(buffer_region) + page_size -
                                                          static_cast<long>(sizeof(const void*)));
    size_t* sizes =
            reinterpret_cast<size_t*>(static_cast<char*>(size_region) + page_size - static_cast<long>(sizeof(size_t)));
    *buffers = payload;
    *sizes = sizeof(payload);
    const ::pid_t child = ::fork();
    ASSERT_GE(child, 0);
    if (child == 0) {
        io_queue queue;
        const bool ok = queue.is_open() && queue.register_buffers(buffers, sizes, 1);
        ::_exit(ok ? 0 : 2);
    }
    int status = 0;
    ASSERT_EQ(::waitpid(child, &status, 0), child);
    EXPECT_TRUE(WIFEXITED(status));
    if (WIFEXITED(status)) {
        EXPECT_EQ(WEXITSTATUS(status), 0);
    }
    ::munmap(buffer_region, static_cast<size_t>(page_size) * 2);
    ::munmap(size_region, static_cast<size_t>(page_size) * 2);
}

TEST_F(LinuxIoQueueTest, PartialSubmissionAdjustsPendingCount) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    io_queue source(2);
    io_queue target(2);
    ASSERT_TRUE(source.is_open());
    ASSERT_TRUE(target.is_open());
    static char source_buffer[4]{};
    static char target_buffer[4]{};
    ASSERT_TRUE(fill_unsubmitted_submissions(source, fd_, source_buffer, 2, true));
    ASSERT_TRUE(fill_unsubmitted_submissions(target, fd_, target_buffer, 1, true));
    ASSERT_NE(::dup2(target.native_handle(), source.native_handle()), -1);
    auto noop = [](error_code, size_t) {};
    EXPECT_EQ(source.submit_read(fd_, source_buffer, 1, 0, noop), 0u);
    EXPECT_EQ(source.pending(), 0u);
    source.close();
    target.close();
}

TEST_F(LinuxIoQueueTest, ExhaustedBrokenRingRejectsAddressAndCancelSubmissions) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    io_queue queue(2);
    ASSERT_TRUE(queue.is_open());
    static char buffer[16]{};
    auto noop = [](error_code, size_t) {};
    const auto token = queue.submit_read(fd_, buffer, 1, 0, noop);
    ASSERT_NE(token, 0u);
    for (int i = 0; i < 1000 && queue.ready() == 0; ++i) {
        this_thread::sleep_for(milliseconds(1));
    }
    ASSERT_TRUE(fill_unsubmitted_submissions(queue, fd_, buffer, 2, false));
    EXPECT_EQ(queue.pending(), 1u);
    EXPECT_EQ(queue.submit_accept(-1, noop), 0u);
    EXPECT_EQ(queue.pending(), 1u);
    EXPECT_EQ(queue.submit_connect(-1, buffer, 1, noop), 0u);
    EXPECT_EQ(queue.pending(), 1u);
    EXPECT_FALSE(queue.cancel(token));
    EXPECT_EQ(queue.pending(), 1u);
    queue.close();
    EXPECT_FALSE(queue.is_open());
}

TEST_F(LinuxIoQueueTest, ConcurrentDrainsConsumeReadyCompletionsOnce) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    constexpr size_t count = 4096;
    io_queue queue(count);
    ASSERT_TRUE(queue.is_open());
    static char buffer[4]{};
    for (size_t i = 0; i < count; ++i) {
        ASSERT_NE(queue.submit_read(-1, buffer, 1, 0, [](error_code, size_t) {}), 0u);
    }
    for (int i = 0; i < 5000 && queue.ready() < count; ++i) {
        this_thread::sleep_for(milliseconds(1));
    }
    ASSERT_EQ(queue.ready(), count);
    atomic<int> started{0};
    atomic<bool> go{false};
    atomic<size_t> drained{0};
    auto worker = [&] {
        started.fetch_add(1);
        while (!go.load()) {
            this_thread::yield();
        }
        drained.fetch_add(queue.drain());
    };
    thread first(worker);
    thread second(worker);
    while (started.load() < 2) {
        this_thread::yield();
    }
    go.store(true);
    first.join();
    second.join();
    EXPECT_EQ(drained.load(), count);
    EXPECT_EQ(queue.pending(), 0u);
    EXPECT_EQ(queue.ready(), 0u);
}

TEST_F(LinuxIoQueueTest, SubmitFailureRollsBackPublishedSqe) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    io_queue queue(2);
    ASSERT_TRUE(queue.is_open());
    const int ring = queue.native_handle();
    const int saved = ::dup(ring);
    ASSERT_GE(saved, 0);
    const int replacement = ::open("/dev/null", O_RDONLY);
    ASSERT_GE(replacement, 0);
    ASSERT_NE(::dup2(replacement, ring), -1);
    ::close(replacement);
    static char rejected[4] = {'B', 'A', 'D', 0};
    auto noop = [](error_code, size_t) {};
    EXPECT_EQ(queue.submit_write(fd_, rejected, 3, 0, noop), 0u);
    EXPECT_EQ(queue.pending(), 0u);
    EXPECT_EQ(queue.ready(), 0u);
    ASSERT_NE(::dup2(saved, ring), -1);
    ::close(saved);

    char buffer[4]{};
    error_code ec{make_error_code(errc::io_error)};
    size_t bytes = 0;
    const auto token = queue.submit_read(fd_, buffer, 3, 0, [&](const error_code error, const size_t count) {
        ec = error;
        bytes = count;
    });
    ASSERT_NE(token, 0u);
    for (int i = 0; i < 2000 && queue.pending() != 0; ++i) {
        if (queue.ready() > 0) {
            (void) queue.drain();
        }
        this_thread::sleep_for(milliseconds(1));
    }
    this_thread::sleep_for(milliseconds(50));
    EXPECT_FALSE(ec);
    EXPECT_EQ(bytes, 3u);
    EXPECT_EQ(string(buffer), "abc");
    EXPECT_EQ(queue.pending(), 0u);
    char check[4]{};
    ASSERT_TRUE(files_.seek(0, file_pointer::begin));
    ASSERT_EQ(files_.read(check, 3), 3u);
    EXPECT_EQ(string(check), "abc");
    queue.close();
}

TEST_F(LinuxIoQueueTest, DrainHandlerExceptionPreservesRemainingCompletions) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    io_queue queue;
    ASSERT_TRUE(queue.is_open());
    static char first[4]{};
    static char second[4]{};
    int calls = 0;
    auto handler = [&calls](error_code, size_t) {
        ++calls;
        if (calls == 1) {
            throw system_exception("drain handler failure");
        }
    };
    ASSERT_NE(queue.submit_read(-1, first, 1, 0, handler), 0u);
    ASSERT_NE(queue.submit_read(-1, second, 1, 0, handler), 0u);
    for (int i = 0; i < 2000 && queue.ready() < 2; ++i) {
        this_thread::sleep_for(milliseconds(1));
    }
    ASSERT_GE(queue.ready(), 2u);
    EXPECT_THROW(queue.drain(), system_exception);
    EXPECT_EQ(calls, 2);
    EXPECT_EQ(queue.pending(), 0u);
    EXPECT_EQ(queue.ready(), 0u);
}

TEST_F(LinuxIoQueueTest, CloseWhileSubmittingAndDrainingIsSafe) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    io_queue queue(64);
    ASSERT_TRUE(queue.is_open());
    atomic<bool> stop{false};
    auto submitter = [&] {
        static char buffer[4]{};
        auto noop = [](error_code, size_t) {};
        while (!stop.load()) {
            (void) queue.submit_read(-1, buffer, 1, 0, noop);
            this_thread::yield();
        }
    };
    auto drainer = [&] {
        while (!stop.load()) {
            (void) queue.drain();
            this_thread::yield();
        }
    };
    thread first(submitter);
    thread second(drainer);
    this_thread::sleep_for(milliseconds(20));
    queue.close();
    queue.close();
    stop.store(true);
    first.join();
    second.join();
    EXPECT_FALSE(queue.is_open());
    EXPECT_EQ(queue.native_handle(), -1);
    EXPECT_EQ(queue.pending(), 0u);
    EXPECT_EQ(queue.drain(), 0u);
    EXPECT_EQ(queue.ready(), 0u);
}
TEST_F(LinuxIoQueueTest, CancelFailureRestoresOperationState) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    io_queue queue(2);
    ASSERT_TRUE(queue.is_open());
    char buffer[4]{};
    error_code ec{make_error_code(errc::io_error)};
    size_t bytes = 0;
    int calls = 0;
    const auto token = queue.submit_read(fd_, buffer, 3, 0, [&](const error_code error, const size_t count) {
        ec = error;
        bytes = count;
        ++calls;
    });
    ASSERT_NE(token, 0u);
    const int ring = queue.native_handle();
    const int saved = ::dup(ring);
    ASSERT_GE(saved, 0);
    const int replacement = ::open("/dev/null", O_RDONLY);
    ASSERT_GE(replacement, 0);
    ASSERT_NE(::dup2(replacement, ring), -1);
    ::close(replacement);
    EXPECT_FALSE(queue.cancel(token));
    EXPECT_EQ(queue.pending(), 1u);
    ASSERT_NE(::dup2(saved, ring), -1);
    ::close(saved);
    for (int i = 0; i < 2000 && calls == 0; ++i) {
        if (queue.ready() > 0) {
            (void) queue.drain();
        }
        this_thread::sleep_for(milliseconds(1));
    }
    EXPECT_EQ(calls, 1);
    EXPECT_FALSE(ec);
    EXPECT_EQ(bytes, 3u);
    EXPECT_EQ(string(buffer), "abc");
    EXPECT_EQ(queue.pending(), 0u);
}

TEST_F(LinuxIoQueueTest, CloseWaitsForActiveHandler) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    io_queue queue;
    ASSERT_TRUE(queue.is_open());
    static char buffer[4]{};
    atomic<bool> entered{false};
    atomic<bool> release{false};
    atomic<bool> close_started{false};
    atomic<bool> close_returned{false};
    const auto token = queue.submit_read(-1, buffer, 1, 0, [&](error_code, size_t) {
        entered.store(true);
        while (!release.load()) {
            this_thread::sleep_for(milliseconds(1));
        }
    });
    ASSERT_NE(token, 0u);
    thread drainer([&] { (void) queue.drain(); });
    for (int i = 0; i < 2000 && !entered.load(); ++i) {
        this_thread::sleep_for(milliseconds(1));
    }
    if (!entered.load()) {
        release.store(true);
        drainer.join();
        FAIL() << "handler did not run";
    }
    thread closer([&] {
        close_started.store(true);
        queue.close();
        close_returned.store(true);
    });
    for (int i = 0; i < 1000 && !close_started.load(); ++i) {
        this_thread::sleep_for(milliseconds(1));
    }
    this_thread::sleep_for(milliseconds(100));
    EXPECT_TRUE(close_started.load());
    EXPECT_FALSE(close_returned.load());
    release.store(true);
    drainer.join();
    closer.join();
    EXPECT_TRUE(close_returned.load());
    EXPECT_FALSE(queue.is_open());
    EXPECT_EQ(queue.native_handle(), -1);
    EXPECT_EQ(queue.pending(), 0u);
}

TEST_F(LinuxIoQueueTest, CloseInsideHandlerDoesNotDeadlock) {
    if (!io_queue::available()) {
        GTEST_SKIP();
    }

    io_queue queue;
    ASSERT_TRUE(queue.is_open());
    static char buffer[4]{};
    atomic<bool> called{false};
    atomic<size_t> drained{0};
    const auto token = queue.submit_read(-1, buffer, 1, 0, [&](error_code, size_t) {
        queue.close();
        called.store(true);
    });
    ASSERT_NE(token, 0u);
    thread drainer([&] { drained.store(queue.drain()); });
    drainer.join();
    EXPECT_TRUE(called.load());
    EXPECT_EQ(drained.load(), 1u);
    EXPECT_FALSE(queue.is_open());
    EXPECT_EQ(queue.native_handle(), -1);
    EXPECT_EQ(queue.pending(), 0u);
    EXPECT_EQ(queue.ready(), 0u);
    EXPECT_EQ(queue.drain(), 0u);
}

#endif // NEFORCE_PLATFORM_LINUX
