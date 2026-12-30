#include <NeForce/core/async/coroutine/callback_awaiter.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/system/process.hpp>
#ifdef NEFORCE_PLATFORM_LINUX
#    include <NeForce/core/system/io_queue.hpp>
#    include <dirent.h>
#    include <fcntl.h>
#    include <sys/resource.h>
#    include <unistd.h>
#endif
#include <helper/async.hpp>
#include <helper/emulation.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
#ifdef NEFORCE_PLATFORM_LINUX
    class scoped_rlimit {
    public:
        scoped_rlimit(const int resource, const rlim_t value) :
        resource_(resource) {
            if (::getrlimit(resource_, &previous_) == 0) {
                struct rlimit limited = previous_;
                limited.rlim_cur = value;
                applied_ = ::setrlimit(resource_, &limited) == 0;
            }
        }

        ~scoped_rlimit() { restore(); }

        void restore() noexcept {
            if (applied_) {
                ::setrlimit(resource_, &previous_);
                applied_ = false;
            }
        }

        bool applied() const noexcept { return applied_; }

    private:
        int resource_;
        struct rlimit previous_{};
        bool applied_{false};
    };

    int find_io_uring_descriptor() {
        ::DIR* directory = ::opendir("/proc/self/fd");
        if (directory == nullptr) {
            return -1;
        }
        int found = -1;
        for (;;) {
            const struct ::dirent* const entry = ::readdir(directory);
            if (entry == nullptr) {
                break;
            }
            if (entry->d_name[0] == '.') {
                continue;
            }
            const path link = path("/proc/self/fd") / path(entry->d_name);
            char target[256]{};
            const ssize_t length = ::readlink(link.str().data(), target, sizeof(target) - 1);
            if (length <= 0) {
                continue;
            }
            target[length] = '\0';
            if (string(target).find("io_uring") != string::npos) {
                int fd = 0;
                for (const char* p = entry->d_name; *p >= '0' && *p <= '9'; ++p) {
                    fd = fd * 10 + (*p - '0');
                }
                found = fd;
                break;
            }
        }
        ::closedir(directory);
        return found;
    }
#endif
} // namespace


class FileAsyncTest : public ::testing::Test {
protected:
    void SetUp() override {
        test_dir_ = path::temp_directory_path() / path("neforce_async_test_" + to_string(process::current_id()));
        if (test_dir_.exists()) {
            filesystem::remove_all(test_dir_);
        }
        filesystem::create_directories(test_dir_);
    }

    void TearDown() override {
        if (test_dir_.exists()) {
            filesystem::remove_all(test_dir_);
        }
    }

    path get_path(const string& name) const { return test_dir_ / path(name); }

    path test_dir_;
    reactor ctx_;
};

TEST_F(FileAsyncTest, Constructor) {
    auto p = get_path("ctor_test.bin");
    filesystem::create_and_write(p, "async constructor test");

    file f(p, false, file_access::read, file_shared::share_read);
    file_async async(f.native_handle());

    SUCCEED();
}

#ifdef NEFORCE_STANDARD_20

TEST_F(FileAsyncTest, ReadImmediate) {
    auto p = get_path("read_immediate.bin");
    filesystem::create_and_write(p, "async read immediate test data here");
    file f(p, false, file_access::read, file_shared::share_read);
    file_async async(f.native_handle());

    string buffer;
    const auto outcome = test::run(ctx_, async.async_read(buffer, 10));
    ASSERT_TRUE(outcome);
    EXPECT_EQ(*outcome, 10u);
    EXPECT_EQ(buffer.substr(0, 10), "async read");
}

TEST_F(FileAsyncTest, ReadWithOffset) {
    auto p = get_path("read_offset.bin");
    filesystem::create_and_write(p, "0123456789ABCDEFGHIJ");

    file f(p, false, file_access::read, file_shared::share_read);
    file_async async(f.native_handle());

    string buffer;
    const auto outcome = test::run(ctx_, async.async_read(buffer, 10, 10));
    ASSERT_TRUE(outcome);
    EXPECT_EQ(*outcome, 10u);
    EXPECT_EQ(buffer.substr(0, 10), "ABCDEFGHIJ");
}

TEST_F(FileAsyncTest, ReadZeroSize) {
    auto p = get_path("read_zero.bin");
    filesystem::create_and_write(p, "some data");

    file f(p, false, file_access::read, file_shared::share_read);
    file_async async(f.native_handle());

    string buffer = "original";
    const auto outcome = test::run(ctx_, async.async_read(buffer, 0));
    ASSERT_TRUE(outcome);
    EXPECT_EQ(*outcome, 0u);
}

TEST_F(FileAsyncTest, ReadEntireFile) {
    auto p = get_path("read_entire.bin");
    string content(1000, 'X');
    content[0] = 'S';
    content[999] = 'E';
    filesystem::create_and_write(p, content);

    file f(p, false, file_access::read, file_shared::share_read);
    file_async async(f.native_handle());

    string buffer;
    const auto outcome = test::run(ctx_, async.async_read(buffer, 1000));
    ASSERT_TRUE(outcome);
    EXPECT_EQ(*outcome, 1000u);
    EXPECT_EQ(buffer[0], 'S');
    EXPECT_EQ(buffer[999], 'E');
}

TEST_F(FileAsyncTest, ReadCurrentFilePointer) {
    auto p = get_path("read_current_ptr.bin");
    filesystem::create_and_write(p, "ABCDEFGHIJKLMNOP");

    file f(p, false, file_access::read, file_shared::share_read);
    f.seek(5, file_pointer::begin);

    file_async async(f.native_handle());

    string buffer;
    const auto outcome = test::run(ctx_, async.async_read(buffer, 5));
    ASSERT_TRUE(outcome);
    EXPECT_EQ(buffer.substr(0, 5), "FGHIJ");
}

TEST_F(FileAsyncTest, WriteImmediate) {
    auto p = get_path("write_immediate.bin");
    filesystem::create_and_write(p, "");

    file f(p, false, file_access::write, file_shared::share_read);
    file_async async(f.native_handle());

    const auto outcome = test::run(ctx_, async.async_write(string("async write test data"), 21));
    ASSERT_TRUE(outcome);
    EXPECT_EQ(*outcome, 21u);
    f.close();

    file reader(p);
    EXPECT_EQ(reader.read(21), "async write test data");
}

TEST_F(FileAsyncTest, WriteWithOffset) {
    auto p = get_path("write_offset.bin");
    filesystem::create_and_write(p, string(50, 'X'));

    file f(p, false, file_access::write, file_shared::share_read);
    file_async async(f.native_handle());

    const auto outcome = test::run(ctx_, async.async_write(string("HELLO"), 5, 10));
    ASSERT_TRUE(outcome);
    EXPECT_EQ(*outcome, 5u);
    f.close();

    file reader(p);
    auto content = reader.read();
    EXPECT_EQ(content.substr(0, 10), string(10, 'X'));
    EXPECT_EQ(content.substr(10, 5), "HELLO");
    EXPECT_EQ(content.substr(15), string(35, 'X'));
}

TEST_F(FileAsyncTest, WriteMaxSize) {
    auto p = get_path("write_max_size.bin");
    filesystem::create_and_write(p, "");

    file f(p, false, file_access::write, file_shared::share_read);
    file_async async(f.native_handle());

    string data = "write all of this string";
    const auto outcome = test::run(ctx_, async.async_write(data, numeric_traits<file_async::size_type>::max()));
    ASSERT_TRUE(outcome);
    EXPECT_EQ(*outcome, data.size());
    f.close();

    file reader(p);
    EXPECT_EQ(reader.read(data.size()), data);
}

TEST_F(FileAsyncTest, WaitWithTimeout) {
    auto p = get_path("wait_timeout.bin");
    filesystem::create_and_write(p, string(10000, 'W'));

    file f(p, false, file_access::read, file_shared::share_read);
    file_async async(f.native_handle());

    string buffer;
    const auto outcome = test::run(ctx_, async.async_read(buffer, 10000));
    ASSERT_TRUE(outcome);
    EXPECT_EQ(*outcome, 10000u);
}

TEST_F(FileAsyncTest, WaitAlreadyCompleted) {
    auto p = get_path("wait_completed.bin");
    filesystem::create_and_write(p, "done");

    file f(p, false, file_access::read, file_shared::share_read);
    file_async async(f.native_handle());

    string buffer;
    const auto outcome = test::run(ctx_, async.async_read(buffer, 4));
    ASSERT_TRUE(outcome);
    EXPECT_EQ(*outcome, 4u);
}

TEST_F(FileAsyncTest, WaitInfiniteTimeout) {
    auto p = get_path("wait_infinite.bin");
    filesystem::create_and_write(p, string(500, 'I'));

    file f(p, false, file_access::read, file_shared::share_read);
    file_async async(f.native_handle());

    string buffer;
    const auto outcome = test::run(ctx_, async.async_read(buffer, 500));
    ASSERT_TRUE(outcome);
    EXPECT_EQ(*outcome, 500u);
}

TEST_F(FileAsyncTest, CancelRead) {
    auto p = get_path("cancel_read.bin");
    filesystem::create_and_write(p, string(50000, 'C'));

    file f(p, false, file_access::read, file_shared::share_read);
    file_async async(f.native_handle());

    string buffer;
    const auto outcome = test::run(ctx_, async.async_read(buffer, 50000));
    ASSERT_TRUE(outcome);
    EXPECT_EQ(*outcome, 50000u);
}

TEST_F(FileAsyncTest, CancelWrite) {
    auto p = get_path("cancel_write.bin");
    filesystem::create_and_write(p, "");

    file f(p, false, file_access::write, file_shared::share_read);
    file_async async(f.native_handle());

    const auto outcome = test::run(ctx_, async.async_write(string(50000, 'C'), 50000));
    ASSERT_TRUE(outcome);
    EXPECT_EQ(*outcome, 50000u);
}

TEST_F(FileAsyncTest, CancelAlreadyCompleted) {
    auto p = get_path("cancel_completed.bin");
    filesystem::create_and_write(p, "data");
    file f(p, false, file_access::read, file_shared::share_read);
    file_async async(f.native_handle());

    string buffer;
    const auto outcome = test::run(ctx_, async.async_read(buffer, 4));
    ASSERT_TRUE(outcome);
    EXPECT_EQ(*outcome, 4u);
    EXPECT_EQ(buffer.substr(0, 4), "data");
}

TEST_F(FileAsyncTest, MultipleReads) {
    auto p = get_path("multi_read.bin");
    filesystem::create_and_write(p, string(3000, 'M'));

    file f(p, false, file_access::read, file_shared::share_read);
    file_async async(f.native_handle());

    string buf1;
    string buf2;
    string buf3;
    const auto outcome1 = test::run(ctx_, async.async_read(buf1, 1000, 0));
    const auto outcome2 = test::run(ctx_, async.async_read(buf2, 1000, 1000));
    const auto outcome3 = test::run(ctx_, async.async_read(buf3, 1000, 2000));
    ASSERT_TRUE(outcome1);
    ASSERT_TRUE(outcome2);
    ASSERT_TRUE(outcome3);
    EXPECT_EQ(buf1, string(1000, 'M'));
    EXPECT_EQ(buf2, string(1000, 'M'));
    EXPECT_EQ(buf3, string(1000, 'M'));
}

TEST_F(FileAsyncTest, MultipleWrites) {
    auto p = get_path("multi_write.bin");
    filesystem::create_and_write(p, "");

    file f(p, false, file_access::write, file_shared::share_read);
    file_async async(f.native_handle());

    const auto outcome1 = test::run(ctx_, async.async_write(string(100, 'A'), 100, 0));
    const auto outcome2 = test::run(ctx_, async.async_write(string(100, 'B'), 100, 100));
    const auto outcome3 = test::run(ctx_, async.async_write(string(100, 'C'), 100, 200));
    ASSERT_TRUE(outcome1);
    ASSERT_TRUE(outcome2);
    ASSERT_TRUE(outcome3);
    f.close();

    file reader(p);
    auto content = reader.read();
    EXPECT_EQ(content.substr(0, 100), string(100, 'A'));
    EXPECT_EQ(content.substr(100, 100), string(100, 'B'));
    EXPECT_EQ(content.substr(200, 100), string(100, 'C'));
}

TEST_F(FileAsyncTest, ReadLargeBuffer) {
    auto p = get_path("read_large.bin");
    size_t large_size = 100000;
    string content(large_size, 'L');
    content[0] = 'H';
    content[large_size - 1] = 'T';
    filesystem::create_and_write(p, content);

    file f(p, false, file_access::read, file_shared::share_read);
    file_async async(f.native_handle());

    string buffer;
    const auto outcome = test::run(ctx_, async.async_read(buffer, large_size));
    ASSERT_TRUE(outcome);
    EXPECT_EQ(*outcome, large_size);
    EXPECT_EQ(buffer[0], 'H');
    EXPECT_EQ(buffer[large_size - 1], 'T');
}

TEST_F(FileAsyncTest, WriteLargeData) {
    auto p = get_path("write_large.bin");
    filesystem::create_and_write(p, "");

    file f(p, false, file_access::write, file_shared::share_read);
    file_async async(f.native_handle());

    size_t large_size = 50000;
    string data(large_size, 'Z');
    data[0] = 'F';
    data[large_size - 1] = 'L';

    const auto outcome = test::run(ctx_, async.async_write(data, large_size));
    ASSERT_TRUE(outcome);
    EXPECT_EQ(*outcome, large_size);
    f.close();

    file reader(p);
    auto content = reader.read();
    EXPECT_EQ(content[0], 'F');
    EXPECT_EQ(content[large_size - 1], 'L');
}

TEST_F(FileAsyncTest, MoveConstructor) {
    auto p = get_path("move_ctor_async.bin");
    filesystem::create_and_write(p, "move constructor async test");
    file f(p, false, file_access::read, file_shared::share_read);

    file_async async1(f.native_handle());
    file_async async2(move(async1));

    string buffer;
    const auto outcome = test::run(ctx_, async2.async_read(buffer, 11));
    ASSERT_TRUE(outcome);
    EXPECT_EQ(buffer.substr(0, 11), "move constr");
}

TEST_F(FileAsyncTest, MoveAssignment) {
    auto p1 = get_path("move_assign_a.bin");
    auto p2 = get_path("move_assign_b.bin");
    filesystem::create_and_write(p1, "first async file data");
    filesystem::create_and_write(p2, "second async file data");

    file f1(p1, false, file_access::read, file_shared::share_read);
    file f2(p2, false, file_access::read, file_shared::share_read);

    file_async async1(f1.native_handle());
    file_async async2(f2.native_handle());

    async1 = move(async2);

    string buffer;
    const auto outcome = test::run(ctx_, async1.async_read(buffer, 6));
    ASSERT_TRUE(outcome);
    EXPECT_EQ(buffer.substr(0, 6), "second");
}

TEST_F(FileAsyncTest, MoveAssignmentSelf) {
    auto p = get_path("move_self_async.bin");
    filesystem::create_and_write(p, "self assignment async");

    file f(p, false, file_access::read, file_shared::share_read);
    file_async async(f.native_handle());

    string buffer;
    const auto outcome = test::run(ctx_, async.async_read(buffer, 4));
    ASSERT_TRUE(outcome);
    EXPECT_EQ(buffer.substr(0, 4), "self");

    async = move(async);
    SUCCEED();
}

TEST_F(FileAsyncTest, DestructorCancelsOperations) {
    auto p = get_path("dtor_cancel.bin");
    filesystem::create_and_write(p, string(20000, 'D'));

    {
        file f(p, false, file_access::read, file_shared::share_read);
        file_async async(f.native_handle());

        string buffer;
        const auto outcome = test::run(ctx_, async.async_read(buffer, 20000));
        ASSERT_TRUE(outcome);
        EXPECT_EQ(*outcome, 20000u);
    }

    SUCCEED();
}

TEST_F(FileAsyncTest, ReadBufferPreallocation) {
    auto p = get_path("read_prealloc.bin");
    filesystem::create_and_write(p, "preallocation test data here");

    file f(p, false, file_access::read, file_shared::share_read);
    file_async async(f.native_handle());

    string buffer;
    buffer.reserve(50);
    buffer = string(50, '\0');

    const auto outcome = test::run(ctx_, async.async_read(buffer, 21));
    ASSERT_TRUE(outcome);
    EXPECT_EQ(*outcome, 21u);
    EXPECT_EQ(buffer.substr(0, 21), "preallocation test da");
}

TEST_F(FileAsyncTest, PreCancelledSlotReadReportsAborted) {
    const auto p = get_path("precancel.bin");
    filesystem::create_and_write(p, string(256, 'P'));

    cancellation_source ss;
    ss.cancel();
    cancellation_slot slot(ss.signal());

    file f(p, false, file_access::read, file_shared::share_read);
    file_async async(f.native_handle());

    string buffer(256, '\0');
    const auto outcome = test::run(ctx_, async.async_read(buffer, 256, -1, slot));
    ASSERT_FALSE(outcome);
    EXPECT_EQ(outcome.error().value(), static_cast<int>(errc::operation_canceled));
    EXPECT_EQ(buffer.size(), 0u);
}

TEST_F(FileAsyncTest, CancelInFlightOverlappedReadCompletesExactlyOnce) {
    const auto p = get_path("cancel_inflight.bin");
    constexpr file_async::size_type read_size = 1u << 22;
    filesystem::create_and_write(p, string(static_cast<size_t>(read_size), 'C'));

    file f(p, false, file_access::read, file_shared::share_read, file_creation::open_exist, file_attri::overlapped);
    file_async async(f.native_handle());

    string buffer;
    cancellation_source ss;
    cancellation_slot slot(ss.signal());
    atomic<int> calls{0};
    error_code ec;
    inner::spawn_callback(ctx_.get_executor(), async.async_read(buffer, read_size, -1, slot),
                          [&](result<file_async::size_type> outcome) {
                              ec = outcome ? error_code{} : outcome.error();
                              calls.fetch_add(1);
                          });
    ss.cancel();
    for (int i = 0; i < 60 && calls.load() == 0; ++i) {
        ctx_.run_one(200);
    }
    EXPECT_EQ(calls.load(), 1);
    if (ec.value() == static_cast<int>(errc::operation_canceled)) {
        EXPECT_EQ(buffer.size(), 0u);
    } else {
        EXPECT_FALSE(ec);
        EXPECT_EQ(buffer.size(), static_cast<size_t>(read_size));
    }
}

TEST_F(FileAsyncTest, ConcurrentMixedReadsAndWritesOnSameHandle) {
    const auto p = get_path("conc_mixed.bin");
    const string content(2048, 'M');
    filesystem::create_and_write(p, content);

    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_exist);
    file_async async(f.native_handle());

    constexpr int kOps = 8;
    atomic<int> pending{kOps};
    error_code ecs[kOps];
    string bufs[4];
    for (int i = 0; i < 4; ++i) {
        inner::spawn_callback(ctx_.get_executor(),
                              async.async_read(bufs[i], 256, static_cast<file_async::difference_type>(i * 256)),
                              [&, i](result<file_async::size_type> outcome) {
                                  ecs[i] = outcome ? error_code{} : outcome.error();
                                  pending.fetch_sub(1);
                              });
    }
    for (int i = 0; i < 4; ++i) {
        inner::spawn_callback(ctx_.get_executor(),
                              async.async_write(string(64, static_cast<char>('A' + i)), 64,
                                                static_cast<file_async::difference_type>(1024 + i * 64)),
                              [&, i](result<file_async::size_type> outcome) {
                                  ecs[4 + i] = outcome ? error_code{} : outcome.error();
                                  pending.fetch_sub(1);
                              });
    }
    for (int i = 0; i < 60 && pending.load() > 0; ++i) {
        ctx_.run_one(200);
    }
    EXPECT_EQ(pending.load(), 0);
    for (int i = 0; i < kOps; ++i) {
        EXPECT_FALSE(ecs[i]);
    }
    for (int i = 0; i < 4; ++i) {
        EXPECT_EQ(bufs[i], content.substr(static_cast<size_t>(i * 256), 256));
    }
    f.close();

    file check(p, false, file_access::read, file_shared::share_read);
    const string after = check.read();
    for (int i = 0; i < 4; ++i) {
        EXPECT_EQ(after.substr(1024 + i * 64, 64), string(64, static_cast<char>('A' + i)));
    }
}

TEST_F(FileAsyncTest, OverlappedHandleWriteThenReadBack) {
    const auto p = get_path("overlapped_rw.bin");
    filesystem::create_and_write(p, "");

    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_force,
           file_attri::overlapped);
    ASSERT_TRUE(f.is_opened());
    file_async async(f.native_handle());

    const auto written = test::run(ctx_, async.async_write(string("overlapped-write"), 16, 0));
    ASSERT_TRUE(written);
    EXPECT_EQ(*written, 16u);

    string buf;
    const auto read = test::run(ctx_, async.async_read(buf, 16, 0));
    ASSERT_TRUE(read);
    EXPECT_EQ(buf, "overlapped-write");
}

TEST_F(FileAsyncTest, RunOneDoesNotIdleAfterCompletion) {
    const auto p = get_path("runone_idle.bin");
    filesystem::create_and_write(p, "inline completion");

    file f(p, false, file_access::read, file_shared::share_read);
    file_async async(f.native_handle());

    string buffer;
    atomic<bool> done{false};
    inner::spawn_callback(ctx_.get_executor(), async.async_read(buffer, 5),
                          [&](result<file_async::size_type>) { done.store(true, memory_order_release); });

    const auto start = steady_clock::now();
    while (!done.load(memory_order_acquire) && steady_clock::now() - start < seconds(2)) {
        ctx_.run_one(1000);
    }
    const auto elapsed = time_cast<milliseconds>(steady_clock::now() - start);

    EXPECT_EQ(buffer, "inlin");
    EXPECT_LT(elapsed.count(), 500);
}

TEST_F(FileAsyncTest, PreCancelledSlotWriteReportsAborted) {
    const auto p = get_path("precancel_write.bin");
    filesystem::create_and_write(p, "");

    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_exist);
    file_async async(f.native_handle());

    cancellation_source ss;
    ss.cancel();
    cancellation_slot slot(ss.signal());

    const auto outcome = test::run(ctx_, async.async_write(string("should not be written"), 21, 0, slot));
    ASSERT_FALSE(outcome);
    EXPECT_EQ(outcome.error().value(), static_cast<int>(errc::operation_canceled));
    f.close();

    file reader(p);
    EXPECT_TRUE(reader.read().empty());
}

TEST_F(FileAsyncTest, WriteZeroSize) {
    const auto p = get_path("write_zero_size.bin");
    filesystem::create_and_write(p, "keep this content");

    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_exist);
    file_async async(f.native_handle());

    const auto outcome = test::run(ctx_, async.async_write(string("do not write"), 0, 0));
    ASSERT_TRUE(outcome);
    EXPECT_EQ(*outcome, 0u);
    f.close();

    file reader(p);
    EXPECT_EQ(reader.read(), "keep this content");
}

TEST_F(FileAsyncTest, WriteMaxSizeEmptyData) {
    const auto p = get_path("write_max_empty.bin");
    filesystem::create_and_write(p, "");

    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_exist);
    file_async async(f.native_handle());

    const auto outcome = test::run(ctx_, async.async_write(string(), numeric_traits<file_async::size_type>::max()));
    ASSERT_TRUE(outcome);
    EXPECT_EQ(*outcome, 0u);
    f.close();

    file reader(p);
    EXPECT_TRUE(reader.read().empty());
}

TEST_F(FileAsyncTest, ClosedHandleReadWriteReportError) {
    const auto p = get_path("closed_handle.bin");
    filesystem::create_and_write(p, "closed handle data");

    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_exist);
    file_async async(f.native_handle());

    string initial;
    const auto first = test::run(ctx_, async.async_read(initial, 5, 0));
    ASSERT_TRUE(first);
    EXPECT_EQ(initial, "close");

    f.close();

    string buffer(8, '\0');
    const auto read_outcome = test::run(ctx_, async.async_read(buffer, 8, 0));
    ASSERT_FALSE(read_outcome);
    EXPECT_EQ(buffer.size(), 0u);
#    ifndef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(read_outcome.error().value(), static_cast<int>(errc::bad_file_descriptor));
#    endif

    const auto write_outcome = test::run(ctx_, async.async_write(string("x"), 1, 0));
    ASSERT_FALSE(write_outcome);
#    ifndef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(write_outcome.error().value(), static_cast<int>(errc::bad_file_descriptor));
#    endif
}

TEST_F(FileAsyncTest, RebindToAnotherReactor) {
    const auto p = get_path("rebind_reactor.bin");
    filesystem::create_and_write(p, "0123456789ABCDEF");

    file f(p, false, file_access::read, file_shared::share_read);
    file_async async(f.native_handle());

    string first;
    const auto first_outcome = test::run(ctx_, async.async_read(first, 4, 0));
    ASSERT_TRUE(first_outcome);
    EXPECT_EQ(first, "0123");

    reactor other;
    string second;
    const auto second_outcome = test::run(other, async.async_read(second, 4, 4));
    ASSERT_TRUE(second_outcome);
    EXPECT_EQ(second, "4567");

    string third;
    const auto third_outcome = test::run(ctx_, async.async_read(third, 4, 8));
    ASSERT_TRUE(third_outcome);
    EXPECT_EQ(third, "89AB");
}

TEST_F(FileAsyncTest, WritePayloadSurvivesCallerMutation) {
    const auto p = get_path("write_payload_copy.bin");
    filesystem::create_and_write(p, "");

    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_exist);
    file_async async(f.native_handle());

    string payload(4096, 'A');
    payload[0] = 'S';
    payload[4095] = 'E';
    atomic<bool> done{false};
    error_code ec;
    inner::spawn_callback(ctx_.get_executor(),
                          async.async_write(payload, static_cast<file_async::size_type>(payload.size()), 0),
                          [&](result<file_async::size_type> outcome) {
                              ec = outcome ? error_code{} : outcome.error();
                              done.store(true, memory_order_release);
                          });
    payload = string(payload.size(), 'Z');

    const auto start = steady_clock::now();
    while (!done.load(memory_order_acquire) && steady_clock::now() - start < seconds(2)) {
        ctx_.run_one(100);
    }
    ASSERT_TRUE(done.load(memory_order_acquire));
    EXPECT_FALSE(ec);
    f.close();

    file reader(p);
    const string content = reader.read();
    ASSERT_EQ(content.size(), 4096u);
    EXPECT_EQ(content[0], 'S');
    EXPECT_EQ(content[4095], 'E');
    EXPECT_EQ(content[2048], 'A');
}

TEST_F(FileAsyncTest, CancelWriteInFlightCompletesExactlyOnce) {
    const auto p = get_path("cancel_write_inflight.bin");
    constexpr file_async::size_type write_size = 1u << 22;
    filesystem::create_and_write(p, string(static_cast<size_t>(write_size), 'W'));

    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_exist);
    file_async async(f.native_handle());

    string payload(static_cast<size_t>(write_size), 'X');
    cancellation_source ss;
    cancellation_slot slot(ss.signal());
    atomic<int> calls{0};
    error_code ec;
    file_async::size_type written = 0;
    inner::spawn_callback(ctx_.get_executor(), async.async_write(payload, write_size, 0, slot),
                          [&](result<file_async::size_type> outcome) {
                              ec = outcome ? error_code{} : outcome.error();
                              if (outcome) {
                                  written = *outcome;
                              }
                              calls.fetch_add(1);
                          });
    ss.cancel();
    for (int i = 0; i < 60 && calls.load() == 0; ++i) {
        ctx_.run_one(200);
    }
    EXPECT_EQ(calls.load(), 1);
    if (ec.value() == static_cast<int>(errc::operation_canceled)) {
        EXPECT_EQ(written, 0u);
    } else {
        EXPECT_FALSE(ec);
        EXPECT_EQ(written, write_size);
    }
}

TEST_F(FileAsyncTest, CancelWriteAfterMoveIsIgnored) {
    const auto p = get_path("cancel_write_move.bin");
    constexpr file_async::size_type write_size = 1u << 20;
    filesystem::create_and_write(p, string(static_cast<size_t>(write_size), 'W'));

    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_exist);
    file_async async(f.native_handle());

    cancellation_source ss;
    cancellation_slot slot(ss.signal());
    atomic<int> calls{0};
    error_code ec;
    inner::spawn_callback(ctx_.get_executor(),
                          async.async_write(string(static_cast<size_t>(write_size), 'X'), write_size, 0, slot),
                          [&](result<file_async::size_type> outcome) {
                              ec = outcome ? error_code{} : outcome.error();
                              calls.fetch_add(1);
                          });
    file_async moved(move(async));
    ss.cancel();

    string probe;
    const auto probe_outcome = test::run(ctx_, moved.async_read(probe, 4, 0));
    ASSERT_TRUE(probe_outcome);
    for (int i = 0; i < 60 && calls.load() == 0; ++i) {
        ctx_.run_one(200);
    }
    EXPECT_EQ(calls.load(), 1);
    EXPECT_FALSE(ec);
    EXPECT_EQ(probe.size(), 4u);
}

TEST_F(FileAsyncTest, CancelReadAfterMoveIsIgnored) {
    const auto p = get_path("cancel_read_move.bin");
    constexpr file_async::size_type read_size = 1u << 20;
    filesystem::create_and_write(p, string(static_cast<size_t>(read_size), 'R'));

    file f(p, false, file_access::read, file_shared::share_read);
    file_async async(f.native_handle());

    cancellation_source ss;
    cancellation_slot slot(ss.signal());
    atomic<int> calls{0};
    error_code ec;
    string buffer;
    inner::spawn_callback(ctx_.get_executor(), async.async_read(buffer, read_size, 0, slot),
                          [&](result<file_async::size_type> outcome) {
                              ec = outcome ? error_code{} : outcome.error();
                              calls.fetch_add(1);
                          });
    file_async moved(move(async));
    ss.cancel();

    string probe;
    const auto probe_outcome = test::run(ctx_, moved.async_read(probe, 4, 0));
    ASSERT_TRUE(probe_outcome);
    for (int i = 0; i < 60 && calls.load() == 0; ++i) {
        ctx_.run_one(200);
    }
    EXPECT_EQ(calls.load(), 1);
    EXPECT_FALSE(ec);
    EXPECT_EQ(buffer.size(), static_cast<size_t>(read_size));
    EXPECT_EQ(buffer[0], 'R');
}

TEST_F(FileAsyncTest, FallbackReadWhenIoUringUnavailable) {
#    ifdef NEFORCE_PLATFORM_LINUX
    const auto p = get_path("fallback_read.bin");
    const string content = "fallback read content";
    filesystem::create_and_write(p, content);

    file f(p, false, file_access::read, file_shared::share_read);
    file_async async(f.native_handle());

    scoped_rlimit limit(RLIMIT_NOFILE, 0);
    ASSERT_TRUE(limit.applied());
    const io_queue probe;
    ASSERT_FALSE(probe.is_open());

    string first;
    const auto first_outcome = test::run(ctx_, async.async_read(first, 8, 0));
    ASSERT_TRUE(first_outcome);
    EXPECT_EQ(*first_outcome, 8u);
    EXPECT_EQ(first, content.substr(0, 8));

    f.seek(9, file_pointer::begin);
    string second;
    const auto second_outcome = test::run(ctx_, async.async_read(second, 8, -1));
    ASSERT_TRUE(second_outcome);
    EXPECT_EQ(*second_outcome, 8u);
    EXPECT_EQ(second, content.substr(9, 8));
#    else
    GTEST_SKIP() << "skip in non-LINUX platform";
#    endif
}

TEST_F(FileAsyncTest, FallbackReadErrorWhenIoUringUnavailable) {
#    ifdef NEFORCE_PLATFORM_LINUX
    scoped_rlimit limit(RLIMIT_NOFILE, 0);
    ASSERT_TRUE(limit.applied());
    const io_queue probe;
    ASSERT_FALSE(probe.is_open());

    file_async async(-1);
    string buffer(16, '\0');
    const auto outcome = test::run(ctx_, async.async_read(buffer, 16, 0));
    ASSERT_FALSE(outcome);
    EXPECT_EQ(outcome.error().value(), static_cast<int>(errc::bad_file_descriptor));
    EXPECT_EQ(buffer.size(), 0u);
#    else
    GTEST_SKIP() << "skip in non-LINUX platform";
#    endif
}

TEST_F(FileAsyncTest, FallbackWriteWhenIoUringUnavailable) {
#    ifdef NEFORCE_PLATFORM_LINUX
    const auto p = get_path("fallback_write.bin");
    filesystem::create_and_write(p, "");

    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_exist);
    file_async async(f.native_handle());

    scoped_rlimit limit(RLIMIT_NOFILE, 0);
    ASSERT_TRUE(limit.applied());
    const io_queue probe;
    ASSERT_FALSE(probe.is_open());

    const auto first_outcome = test::run(ctx_, async.async_write(string("fallback"), 8, 0));
    ASSERT_TRUE(first_outcome);
    EXPECT_EQ(*first_outcome, 8u);

    f.seek(8, file_pointer::begin);
    const auto second_outcome = test::run(ctx_, async.async_write(string("-write"), 6, -1));
    ASSERT_TRUE(second_outcome);
    EXPECT_EQ(*second_outcome, 6u);

    limit.restore();
    f.close();

    file reader(p);
    EXPECT_EQ(reader.read(), "fallback-write");
#    else
    GTEST_SKIP() << "skip in non-LINUX platform";
#    endif
}

TEST_F(FileAsyncTest, FallbackWriteErrorWhenIoUringUnavailable) {
#    ifdef NEFORCE_PLATFORM_LINUX
    scoped_rlimit limit(RLIMIT_NOFILE, 0);
    ASSERT_TRUE(limit.applied());
    const io_queue probe;
    ASSERT_FALSE(probe.is_open());

    file_async async(-1);
    const auto outcome = test::run(ctx_, async.async_write(string("x"), 1, 0));
    ASSERT_FALSE(outcome);
    EXPECT_EQ(outcome.error().value(), static_cast<int>(errc::bad_file_descriptor));
#    else
    GTEST_SKIP() << "skip in non-LINUX platform";
#    endif
}

TEST_F(FileAsyncTest, FallbackThreadCreationFailureReportsResourceUnavailable) {
#    ifdef NEFORCE_PLATFORM_LINUX
    if (::geteuid() == 0) {
        GTEST_SKIP() << "RLIMIT_NPROC is not enforced for root";
    }
    const auto p = get_path("fallback_thread_fail.bin");
    filesystem::create_and_write(p, "thread failure data");

    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_exist);
    file_async async(f.native_handle());

    scoped_rlimit process_limit(RLIMIT_NPROC, 0);
    if (!process_limit.applied()) {
        GTEST_SKIP() << "Cannot set RLIMIT_NPROC";
    }
    scoped_rlimit descriptor_limit(RLIMIT_NOFILE, 0);
    ASSERT_TRUE(descriptor_limit.applied());
    const io_queue probe;
    ASSERT_FALSE(probe.is_open());

    string buffer(16, '\0');
    const auto outcome = test::run(ctx_, async.async_read(buffer, 16, 0));
    ASSERT_FALSE(outcome);
    EXPECT_EQ(outcome.error().value(), static_cast<int>(errc::resource_unavailable_try_again));
    EXPECT_EQ(buffer.size(), 0u);

    const auto write_outcome = test::run(ctx_, async.async_write(string("data"), 4, 0));
    ASSERT_FALSE(write_outcome);
    EXPECT_EQ(write_outcome.error().value(), static_cast<int>(errc::resource_unavailable_try_again));
#    else
    GTEST_SKIP() << "skip in non-LINUX platform";
#    endif
}

TEST_F(FileAsyncTest, FallbackRunOneDrivesWorkerRead) {
#    ifdef NEFORCE_PLATFORM_LINUX
    const auto p = get_path("fallback_runone.bin");
    const string content(4096, 'K');
    filesystem::create_and_write(p, content);

    file f(p, false, file_access::read, file_shared::share_read);
    file_async async(f.native_handle());

    scoped_rlimit limit(RLIMIT_NOFILE, 0);
    ASSERT_TRUE(limit.applied());
    const io_queue probe;
    ASSERT_FALSE(probe.is_open());

    string buffer;
    atomic<bool> done{false};
    inner::spawn_callback(ctx_.get_executor(), async.async_read(buffer, 4096, 0),
                          [&](result<file_async::size_type>) { done.store(true, memory_order_release); });
    const auto start = steady_clock::now();
    while (!done.load(memory_order_acquire) && steady_clock::now() - start < seconds(2)) {
        ctx_.run_one(1000);
    }
    ASSERT_TRUE(done.load(memory_order_acquire));
    EXPECT_EQ(buffer, content);
#    else
    GTEST_SKIP() << "skip in non-LINUX platform";
#    endif
}

TEST_F(FileAsyncTest, SubmitFailureReportsResourceUnavailable) {
#    ifdef NEFORCE_PLATFORM_LINUX
    if (emulation::running_under_emulation()) {
        GTEST_SKIP() << "io_uring is unavailable under user-mode emulation";
    }
    const auto p = get_path("submit_failure.bin");
    filesystem::create_and_write(p, "data");

    file f(p, false, file_access::read_write, file_shared::share_read_write);
    file_async async(f.native_handle());

    string buffer;
    const auto first = test::run(ctx_, async.async_read(buffer, 4, 0));
    ASSERT_TRUE(first);
    EXPECT_EQ(*first, 4u);

    const int ring = find_io_uring_descriptor();
    ASSERT_GE(ring, 0);
    const int saved = ::dup(ring);
    ASSERT_GE(saved, 0);
    const int dev_null = ::open("/dev/null", O_RDONLY);
    ASSERT_GE(dev_null, 0);
    ASSERT_NE(::dup2(dev_null, ring), -1);
    ::close(dev_null);

    buffer = "keep";
    const auto read_outcome = test::run(ctx_, async.async_read(buffer, 4, 0));
    ASSERT_FALSE(read_outcome);
    EXPECT_EQ(read_outcome.error().value(), static_cast<int>(errc::resource_unavailable_try_again));
    EXPECT_TRUE(buffer.empty());

    const auto write_outcome = test::run(ctx_, async.async_write(string("data"), 4, 0));
    ASSERT_FALSE(write_outcome);
    EXPECT_EQ(write_outcome.error().value(), static_cast<int>(errc::resource_unavailable_try_again));

    ASSERT_NE(::dup2(saved, ring), -1);
    ::close(saved);

    buffer.clear();
    const auto after = test::run(ctx_, async.async_read(buffer, 4, 0));
    ASSERT_TRUE(after);
    EXPECT_EQ(*after, 4u);
#    else
    GTEST_SKIP() << "skip in non-LINUX platform";
#    endif
}

TEST_F(FileAsyncTest, ReadZeroOffsetIgnoresHandlePosition) {
#    ifdef NEFORCE_PLATFORM_LINUX
    const auto p = get_path("offset_read_zero.bin");
    filesystem::create_and_write(p, "0123456789");

    file f(p);
    ASSERT_TRUE(f.seek(4, file_pointer::begin));
    file_async async(f.native_handle());

    string buffer;
    const auto outcome = test::run(ctx_, async.async_read(buffer, 4, 0));
    ASSERT_TRUE(outcome);
    EXPECT_EQ(*outcome, 4u);
    EXPECT_EQ(buffer, "0123");
#    else
    GTEST_SKIP() << "skip in non-LINUX platform";
#    endif
}

TEST_F(FileAsyncTest, WriteZeroOffsetIgnoresHandlePosition) {
#    ifdef NEFORCE_PLATFORM_LINUX
    const auto p = get_path("offset_write_zero.bin");
    filesystem::create_and_write(p, "0123456789");

    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_exist);
    ASSERT_TRUE(f.seek(4, file_pointer::begin));
    file_async async(f.native_handle());

    const auto outcome = test::run(ctx_, async.async_write(string("XY"), 2, 0));
    ASSERT_TRUE(outcome);
    EXPECT_EQ(*outcome, 2u);
    file other(p);
    EXPECT_EQ(other.read(), "XY23456789");
#    else
    GTEST_SKIP() << "skip in non-LINUX platform";
#    endif
}

#endif
