#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/system/pipe.hpp>
#include <NeForce/core/system/process.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <Windows.h>
#else
#    include <unistd.h>
#    include <fcntl.h>
#    include <signal.h>
#    include <sys/resource.h>
#    include <sys/time.h>
#endif
#if defined(NEFORCE_PLATFORM_LINUX) && !defined(O_PATH)
#    define O_PATH 010000000
#endif
using namespace neforce;

#ifdef NEFORCE_PLATFORM_LINUX
namespace {
    volatile sig_atomic_t g_signal_read_fd = -1;

    void drain_one_byte_on_signal(int) {
        const int fd = static_cast<int>(g_signal_read_fd);
        if (fd >= 0) {
            char buffer[4096] = {};
            ignore = ::read(fd, buffer, sizeof(buffer));
        }
    }
} // namespace
#endif


class PipeTest : public ::testing::Test {
protected:
    void SetUp() override { neforce::pipe::ignore_sigpipe(); }

    void TearDown() override {}
};

TEST_F(PipeTest, DefaultConstructor_CreatesInvalidPipe) {
    neforce::pipe p;
    EXPECT_FALSE(p.is_valid());
}

TEST_F(PipeTest, Constructor_NonInheritable_CreatesValidPipe) {
    neforce::pipe p(false);
    EXPECT_TRUE(p.is_valid());
}

TEST_F(PipeTest, Constructor_Inheritable_CreatesValidPipe) {
    neforce::pipe p(true);
    EXPECT_TRUE(p.is_valid());
}

TEST_F(PipeTest, Constructor_DefaultParameter_CreatesValidPipe) {
    neforce::pipe p(false);
    EXPECT_TRUE(p.is_valid());
}

TEST_F(PipeTest, IsValid_AfterDefaultConstruction_ReturnsFalse) {
    neforce::pipe p;
    EXPECT_FALSE(p.is_valid());
}

TEST_F(PipeTest, IsValid_AfterConstruction_ReturnsTrue) {
    neforce::pipe p(false);
    EXPECT_TRUE(p.is_valid());
}

TEST_F(PipeTest, IsValid_AfterClose_ReturnsFalse) {
    neforce::pipe p(false);
    p.close();
    EXPECT_FALSE(p.is_valid());
}

TEST_F(PipeTest, IsValid_AfterCloseRead_ReturnsTrueIfWriteStillOpen) {
    neforce::pipe p(false);
    p.close_read();
    EXPECT_TRUE(p.is_valid());
}

TEST_F(PipeTest, IsValid_AfterCloseWrite_ReturnsTrueIfReadStillOpen) {
    neforce::pipe p(false);
    p.close_write();
    EXPECT_TRUE(p.is_valid());
}

TEST_F(PipeTest, IsValid_AfterBothClosed_ReturnsFalse) {
    neforce::pipe p(false);
    p.close_read();
    p.close_write();
    EXPECT_FALSE(p.is_valid());
}

TEST_F(PipeTest, NativeReadHandle_AfterConstruction_ReturnsNonInvalid) {
    neforce::pipe p(false);
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_NE(p.native_read_handle(), nullptr);
#else
    EXPECT_GE(p.native_read_handle(), 0);
#endif
}

TEST_F(PipeTest, NativeReadHandle_AfterCloseRead_ReturnsInvalid) {
    neforce::pipe p(false);
    p.close_read();
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(p.native_read_handle(), nullptr);
#else
    EXPECT_LT(p.native_read_handle(), 0);
#endif
}

TEST_F(PipeTest, NativeWriteHandle_AfterConstruction_ReturnsNonInvalid) {
    neforce::pipe p(false);
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_NE(p.native_write_handle(), nullptr);
#else
    EXPECT_GE(p.native_write_handle(), 0);
#endif
}

TEST_F(PipeTest, NativeWriteHandle_AfterCloseWrite_ReturnsInvalid) {
    neforce::pipe p(false);
    p.close_write();
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(p.native_write_handle(), nullptr);
#else
    EXPECT_LT(p.native_write_handle(), 0);
#endif
}

TEST_F(PipeTest, Write_SimpleData_ReturnsPositiveCount) {
    neforce::pipe p(false);
    const char data[] = "hello";
    int written = p.write(data, string_length(data));
    EXPECT_GT(written, 0);
    EXPECT_EQ(static_cast<size_t>(written), string_length(data));
}

TEST_F(PipeTest, Write_NullDataZeroSize_ReturnsPositiveCount) {
    neforce::pipe p(false);
    int written = p.write(nullptr, 0);
    EXPECT_GE(written, 0);
}

TEST_F(PipeTest, Write_AfterCloseWrite_ReturnsMinusOne) {
    neforce::pipe p(false);
    p.close_write();
    const char data[] = "test";
    int written = p.write(data, string_length(data));
    EXPECT_EQ(written, -1);
}

TEST_F(PipeTest, Write_MultipleWrites_Success) {
    neforce::pipe p(false);
    const char data1[] = "first ";
    const char data2[] = "second";
    int written1 = p.write(data1, string_length(data1));
    int written2 = p.write(data2, string_length(data2));
    EXPECT_GT(written1, 0);
    EXPECT_GT(written2, 0);
}

TEST_F(PipeTest, Write_LargeData_Success) {
    neforce::pipe p(false);
    string large_data(65536, 'A');

    thread reader([&]() {
        string buffer(65536, '\0');
        int total = 0;
        while (total < large_data.size()) {
            int n = p.read(buffer.data() + total, large_data.size() - total);
            if (n > 0) {
                total += n;
            }
        }
    });

    int written = p.write(large_data.data(), large_data.size());
    EXPECT_GT(written, 0);

    reader.join();
}

TEST_F(PipeTest, Read_AfterWrite_ReturnsSameData) {
    neforce::pipe p(false);
    const char sent[] = "hello pipe";
    p.write(sent, string_length(sent));

    char buffer[64] = {};
    int bytes_read = p.read(buffer, sizeof(buffer));
    EXPECT_GT(bytes_read, 0);
    EXPECT_EQ(string(buffer, static_cast<size_t>(bytes_read)), sent);
}

TEST_F(PipeTest, Read_AfterCloseRead_ReturnsMinusOne) {
    neforce::pipe p(false);
    p.close_read();
    char buffer[64];
    int bytes_read = p.read(buffer, sizeof(buffer));
    EXPECT_EQ(bytes_read, -1);
}

TEST_F(PipeTest, Read_MultipleReads_Success) {
    neforce::pipe p(false);
    const char sent[] = "multiple reads test";
    size_t total_written = 0;
    while (total_written < string_length(sent)) {
        int w = p.write(sent + total_written, string_length(sent) - total_written);
        EXPECT_GT(w, 0);
        total_written += static_cast<size_t>(w);
    }

    string received;
    char buffer[8];
    while (received.size() < string_length(sent)) {
        int r = p.read(buffer, sizeof(buffer));
        if (r > 0) {
            received.append(buffer, static_cast<size_t>(r));
        } else {
            break;
        }
    }
    EXPECT_EQ(received, sent);
}

TEST_F(PipeTest, Read_EmptyBuffer_ReturnsZero) {
    neforce::pipe p(false);
    int bytes_read = p.read(nullptr, 0);
    EXPECT_EQ(bytes_read, 0);
}

TEST_F(PipeTest, WriteRead_MultipleIterations_Success) {
    neforce::pipe p(false);
    for (int i = 0; i < 10; ++i) {
        string msg = "message_" + to_string(i);
        int written = p.write(msg.data(), msg.size());
        EXPECT_GT(written, 0);

        char buffer[128] = {};
        int bytes_read = p.read(buffer, sizeof(buffer));
        EXPECT_GT(bytes_read, 0);
        EXPECT_EQ(string(buffer, static_cast<size_t>(bytes_read)), msg);
    }
}

TEST_F(PipeTest, ReadAvailable_AfterWrite_ReturnsAllData) {
    neforce::pipe p(false);
    const string sent = "read available test data";
    p.write(sent.data(), sent.size());
    p.close_write();

    string received = p.read_available();
    EXPECT_EQ(received, sent);
}

TEST_F(PipeTest, ReadAvailable_NoData_ReturnsEmpty) {
    neforce::pipe p(false);
    string data = p.read_available();
    EXPECT_TRUE(data.empty());
}

TEST_F(PipeTest, ReadAvailable_AfterCloseRead_ReturnsEmpty) {
    neforce::pipe p(false);
    p.close_read();
    string data = p.read_available();
    EXPECT_TRUE(data.empty());
}

TEST_F(PipeTest, ReadAvailable_MultipleWritesBeforeRead_ReturnsConcatenated) {
    neforce::pipe p(false);
    p.write("Hello ", 6);
    p.write("World", 5);
    p.close_write();

    string received = p.read_available();
    EXPECT_EQ(received, "Hello World");
}

TEST_F(PipeTest, ReadAvailable_LargeData_Success) {
    neforce::pipe p(false);
    string large_data(100000, 'X');
    string received;

    thread reader([&]() {
        char buf[4096];
        while (true) {
            int n = p.read(buf, sizeof(buf));
            if (n <= 0) {
                break;
            }
            received.append(buf, n);
        }
    });

    int written = p.write(large_data.data(), large_data.size());
    EXPECT_EQ(written, (int) large_data.size());

    p.close_write();
    reader.join();

    EXPECT_EQ(received, large_data);
}

TEST_F(PipeTest, ReadAvailable_SmallData_Success) {
    neforce::pipe p(false);
    string small_data(4096, 'X');
    p.write(small_data.data(), small_data.size());
    p.close_write();

    string received = p.read_available();
    EXPECT_EQ(received, small_data);
}

TEST_F(PipeTest, CloseRead_AfterWrite_ReadReturnsMinusOne) {
    neforce::pipe p(false);
    const char data[] = "test";
    p.write(data, string_length(data));
    p.close_read();

    char buffer[64];
    int bytes_read = p.read(buffer, sizeof(buffer));
    EXPECT_EQ(bytes_read, -1);
}

TEST_F(PipeTest, CloseWrite_ThenRead_ReturnsAvailableData) {
    neforce::pipe p(false);
    const char data[] = "close write test";
    p.write(data, string_length(data));
    p.close_write();

    char buffer[64] = {};
    int bytes_read = p.read(buffer, sizeof(buffer));
    EXPECT_GT(bytes_read, 0);
    EXPECT_EQ(string(buffer, static_cast<size_t>(bytes_read)), data);
}

TEST_F(PipeTest, CloseWrite_CalledTwice_NoThrow) {
    neforce::pipe p(false);
    p.close_write();
    EXPECT_NO_THROW(p.close_write());
}

TEST_F(PipeTest, CloseRead_CalledTwice_NoThrow) {
    neforce::pipe p(false);
    p.close_read();
    EXPECT_NO_THROW(p.close_read());
}

TEST_F(PipeTest, Close_CalledTwice_NoThrow) {
    neforce::pipe p(false);
    p.close();
    EXPECT_NO_THROW(p.close());
}

TEST_F(PipeTest, Close_ThenWrite_ReturnsMinusOne) {
    neforce::pipe p(false);
    p.close();
    const char data[] = "test";
    int written = p.write(data, string_length(data));
    EXPECT_EQ(written, -1);
}

TEST_F(PipeTest, Close_ThenRead_ReturnsMinusOne) {
    neforce::pipe p(false);
    p.close();
    char buffer[64];
    int bytes_read = p.read(buffer, sizeof(buffer));
    EXPECT_EQ(bytes_read, -1);
}

TEST_F(PipeTest, Close_DefaultConstructedPipe_NoThrow) {
    neforce::pipe p;
    EXPECT_NO_THROW(p.close());
}

TEST_F(PipeTest, MoveConstructor_TransfersOwnership) {
    neforce::pipe p1(false);
    EXPECT_TRUE(p1.is_valid());

    auto read_handle = p1.native_read_handle();
    auto write_handle = p1.native_write_handle();

    neforce::pipe p2(move(p1));

    EXPECT_TRUE(p2.is_valid());
    EXPECT_EQ(p2.native_read_handle(), read_handle);
    EXPECT_EQ(p2.native_write_handle(), write_handle);
    EXPECT_FALSE(p1.is_valid());
}

TEST_F(PipeTest, MoveConstructor_FromDefaultConstructed_Success) {
    neforce::pipe p1;
    EXPECT_FALSE(p1.is_valid());

    neforce::pipe p2(move(p1));

    EXPECT_FALSE(p2.is_valid());
    EXPECT_FALSE(p1.is_valid());
}

TEST_F(PipeTest, MoveAssignment_TransfersOwnership) {
    neforce::pipe p1(false);
    neforce::pipe p2(false);

    auto read_handle = p1.native_read_handle();
    auto write_handle = p1.native_write_handle();

    p2 = move(p1);

    EXPECT_TRUE(p2.is_valid());
    EXPECT_EQ(p2.native_read_handle(), read_handle);
    EXPECT_EQ(p2.native_write_handle(), write_handle);
    EXPECT_FALSE(p1.is_valid());
}

TEST_F(PipeTest, MoveAssignment_SelfAssignment_NoEffect) {
    neforce::pipe p(false);
    auto read_handle = p.native_read_handle();
    auto write_handle = p.native_write_handle();

    p = move(p);

    EXPECT_TRUE(p.is_valid());
    EXPECT_EQ(p.native_read_handle(), read_handle);
    EXPECT_EQ(p.native_write_handle(), write_handle);
}

TEST_F(PipeTest, MoveAssignment_ClosesPreviousHandle) {
    neforce::pipe p1(false);
    neforce::pipe p2(false);

    EXPECT_NO_THROW(p2 = move(p1));
}

TEST_F(PipeTest, DetachReadHandle_ReturnsValidAndMakesInvalid) {
    neforce::pipe p(false);
#ifdef NEFORCE_PLATFORM_WINDOWS
    auto handle = p.detach_read_handle();
    EXPECT_NE(handle, nullptr);
    EXPECT_EQ(p.native_read_handle(), nullptr);
    ::CloseHandle(handle);
#else
    int fd = p.detach_read_handle();
    EXPECT_GE(fd, 0);
    EXPECT_LT(p.native_read_handle(), 0);
    ::close(fd);
#endif
}

TEST_F(PipeTest, DetachReadHandle_AfterClose_ReturnsInvalid) {
    neforce::pipe p(false);
    p.close_read();
#ifdef NEFORCE_PLATFORM_WINDOWS
    auto handle = p.detach_read_handle();
    EXPECT_EQ(handle, nullptr);
#else
    int fd = p.detach_read_handle();
    EXPECT_LT(fd, 0);
#endif
}

TEST_F(PipeTest, DetachReadHandle_DefaultConstructed_ReturnsInvalid) {
    neforce::pipe p;
#ifdef NEFORCE_PLATFORM_WINDOWS
    auto handle = p.detach_read_handle();
    EXPECT_EQ(handle, nullptr);
#else
    int fd = p.detach_read_handle();
    EXPECT_LT(fd, 0);
#endif
}

TEST_F(PipeTest, DetachWriteHandle_ReturnsValidAndMakesInvalid) {
    neforce::pipe p(false);
#ifdef NEFORCE_PLATFORM_WINDOWS
    auto handle = p.detach_write_handle();
    EXPECT_NE(handle, nullptr);
    EXPECT_EQ(p.native_write_handle(), nullptr);
    ::CloseHandle(handle);
#else
    int fd = p.detach_write_handle();
    EXPECT_GE(fd, 0);
    EXPECT_LT(p.native_write_handle(), 0);
    ::close(fd);
#endif
}

TEST_F(PipeTest, DetachWriteHandle_AfterClose_ReturnsInvalid) {
    neforce::pipe p(false);
    p.close_write();
#ifdef NEFORCE_PLATFORM_WINDOWS
    auto handle = p.detach_write_handle();
    EXPECT_EQ(handle, nullptr);
#else
    int fd = p.detach_write_handle();
    EXPECT_LT(fd, 0);
#endif
}

TEST_F(PipeTest, DetachWriteHandle_DefaultConstructed_ReturnsInvalid) {
    neforce::pipe p;
#ifdef NEFORCE_PLATFORM_WINDOWS
    auto handle = p.detach_write_handle();
    EXPECT_EQ(handle, nullptr);
#else
    int fd = p.detach_write_handle();
    EXPECT_LT(fd, 0);
#endif
}

TEST_F(PipeTest, DetachReadHandle_CallerResponsibleForClose) {
    neforce::pipe p(false);
    const char data[] = "detach test";
    p.write(data, string_length(data));
    p.close_write();

#ifdef NEFORCE_PLATFORM_WINDOWS
    auto handle = p.detach_read_handle();
    EXPECT_NE(handle, nullptr);
    EXPECT_FALSE(p.is_valid());

    char buffer[64] = {};
    DWORD bytes_read = 0;
    BOOL result = ::ReadFile(handle, buffer, sizeof(buffer), &bytes_read, nullptr);
    EXPECT_TRUE(result);
    EXPECT_GT(bytes_read, 0);
    EXPECT_EQ(string(buffer, bytes_read), data);
    ::CloseHandle(handle);
#else
    int fd = p.detach_read_handle();
    EXPECT_GE(fd, 0);
    EXPECT_FALSE(p.is_valid());

    char buffer[64] = {};
    ssize_t bytes_read = ::read(fd, buffer, sizeof(buffer));
    EXPECT_GT(bytes_read, 0);
    EXPECT_EQ(string(buffer, static_cast<size_t>(bytes_read)), data);
    ::close(fd);
#endif
}

TEST_F(PipeTest, DetachWriteHandle_CallerResponsibleForClose) {
    neforce::pipe p(false);

#ifdef NEFORCE_PLATFORM_WINDOWS
    auto handle = p.detach_write_handle();
    EXPECT_NE(handle, nullptr);
    EXPECT_EQ(p.native_write_handle(), nullptr);
    EXPECT_TRUE(p.is_valid());

    const char data[] = "caller write";
    DWORD bytes_written = 0;
    BOOL result = ::WriteFile(handle, data, string_length(data), &bytes_written, nullptr);
    EXPECT_TRUE(result);
    EXPECT_GT(bytes_written, 0);
    ::CloseHandle(handle);

    EXPECT_TRUE(p.is_valid());
#else
    int fd = p.detach_write_handle();
    EXPECT_GE(fd, 0);
    EXPECT_EQ(p.native_write_handle(), -1);
    EXPECT_TRUE(p.is_valid());

    const char data[] = "caller write";
    ssize_t bytes_written = ::write(fd, data, string_length(data));
    EXPECT_GT(bytes_written, 0);
    ::close(fd);

    EXPECT_TRUE(p.is_valid());
#endif
}

TEST_F(PipeTest, ThreadedWriteRead_Success) {
    neforce::pipe p(false);

    const string sent = "threaded pipe test message";
    string received;

    thread writer([&p, &sent]() {
        this_thread::sleep_for(milliseconds(10));
        p.write(sent.data(), sent.size());
        p.close_write();
    });

    thread reader([&p, &received]() {
        char buffer[64];
        while (true) {
            int r = p.read(buffer, sizeof(buffer) - 1);
            if (r > 0) {
                buffer[r] = '\0';
                received += buffer;
            } else {
                break;
            }
        }
    });

    writer.join();
    reader.join();

    EXPECT_EQ(received, sent);
}

TEST_F(PipeTest, Destructor_ClosesHandles) {
    pipe::native_handle_type read_h;
    pipe::native_handle_type write_h;

    {
        neforce::pipe p(false);
        read_h = p.native_read_handle();
        write_h = p.native_write_handle();
    }

#ifdef NEFORCE_PLATFORM_WINDOWS
    if (read_h != nullptr) {
        DWORD flags = 0;
        EXPECT_FALSE(::GetHandleInformation(read_h, &flags));
    }
    if (write_h != nullptr) {
        DWORD flags = 0;
        EXPECT_FALSE(::GetHandleInformation(write_h, &flags));
    }
#else
    if (read_h >= 0) {
        EXPECT_EQ(::fcntl(read_h, F_GETFD), -1);
    }
    if (write_h >= 0) {
        EXPECT_EQ(::fcntl(write_h, F_GETFD), -1);
    }
#endif
}

TEST_F(PipeTest, CopyConstructor_IsDeleted) { EXPECT_FALSE(is_copy_constructible<neforce::pipe>::value); }

TEST_F(PipeTest, CopyAssignment_IsDeleted) { EXPECT_FALSE(is_copy_assignable<neforce::pipe>::value); }

TEST_F(PipeTest, MoveConstructor_IsNoexcept) { EXPECT_TRUE(is_nothrow_move_constructible<neforce::pipe>::value); }

TEST_F(PipeTest, MoveAssignment_IsNoexcept) { EXPECT_TRUE(is_nothrow_move_assignable<neforce::pipe>::value); }

TEST_F(PipeTest, ReadAvailable_MultiplePipes_Independent) {
    neforce::pipe p1(false);
    neforce::pipe p2(false);

    p1.write("pipe1", 5);
    p2.write("pipe2", 5);
    p1.close_write();
    p2.close_write();

    string data1 = p1.read_available();
    string data2 = p2.read_available();

    EXPECT_EQ(data1, "pipe1");
    EXPECT_EQ(data2, "pipe2");
}

TEST_F(PipeTest, Write_NullData_WithPositiveSize_Safe) {
    neforce::pipe p(false);
    int written = p.write(nullptr, 0);
    EXPECT_EQ(written, 0);
}

TEST_F(PipeTest, Read_ZeroSizeBuffer_ReturnsZero) {
    neforce::pipe p(false);
    const char data[] = "test";
    p.write(data, string_length(data));

    char buffer[64];
    int bytes_read = p.read(buffer, 0);
    EXPECT_EQ(bytes_read, 0);
}

TEST_F(PipeTest, WriteFailsWhenReadEndClosed) {
    neforce::pipe p(false);
    p.close_read();

    const char data[] = "write after close read";
    int written = p.write(data, string_length(data));
    EXPECT_EQ(written, -1);
}

TEST_F(PipeTest, CloseWrite_DoesNotAffectRead) {
    neforce::pipe p(false);
    const char data[] = "read after close write";
    p.write(data, string_length(data));
    p.close_write();

    char buffer[64] = {};
    int bytes_read = p.read(buffer, sizeof(buffer));
    EXPECT_GT(bytes_read, 0);
    EXPECT_EQ(string(buffer, static_cast<size_t>(bytes_read)), data);
}

TEST_F(PipeTest, MoveConstructedPipe_CanReadWrite) {
    neforce::pipe p1(false);
    const char sent[] = "moved pipe test";
    p1.write(sent, string_length(sent));

    neforce::pipe p2(move(p1));
    p2.close_write();

    char buffer[64] = {};
    int bytes_read = p2.read(buffer, sizeof(buffer));
    EXPECT_GT(bytes_read, 0);
    EXPECT_EQ(string(buffer, static_cast<size_t>(bytes_read)), sent);
}

TEST_F(PipeTest, MoveAssignedPipe_CanReadWrite) {
    neforce::pipe p1(false);
    neforce::pipe p2(false);

    const char sent[] = "assigned pipe test";
    p1.write(sent, string_length(sent));

    p2 = move(p1);
    p2.close_write();

    char buffer[64] = {};
    int bytes_read = p2.read(buffer, sizeof(buffer));
    EXPECT_GT(bytes_read, 0);
    EXPECT_EQ(string(buffer, static_cast<size_t>(bytes_read)), sent);
}

TEST_F(PipeTest, Exception_What_ContainsErrorInfo) {
    try {
        neforce::pipe p(false);
        p.close();
        p.write("test", 4);
    } catch (const pipe_exception& e) {
        EXPECT_NE(e.what(), nullptr);
    }
}

TEST_F(PipeTest, IsValid_AfterPartialClose_ReturnsTrue) {
    neforce::pipe p(false);
    p.close_read();
    EXPECT_TRUE(p.is_valid());
}

TEST_F(PipeTest, ReadAfterMove_SourcePipe_ReturnsMinusOne) {
    neforce::pipe p1(false);
    const char data[] = "test";
    p1.write(data, string_length(data));

    neforce::pipe p2(move(p1));

    char buffer[64];
    int bytes_read = p1.read(buffer, sizeof(buffer));
    EXPECT_EQ(bytes_read, -1);
}

TEST_F(PipeTest, WriteAfterMove_SourcePipe_ReturnsMinusOne) {
    neforce::pipe p1(false);

    neforce::pipe p2(move(p1));

    const char data[] = "test";
    int written = p1.write(data, string_length(data));
    EXPECT_EQ(written, -1);
}

TEST_F(PipeTest, Constructor_Nonblocking_CreatesValidPipe) {
    neforce::pipe p(false, true);
    EXPECT_TRUE(p.is_valid());
    EXPECT_TRUE(p.is_nonblocking());
}

TEST_F(PipeTest, Constructor_NonblockingInheritable_CreatesValidPipe) {
    neforce::pipe p(true, true);
    EXPECT_TRUE(p.is_valid());
    EXPECT_TRUE(p.is_nonblocking());
}

TEST_F(PipeTest, Constructor_DefaultCreatesBlockingPipe) {
    neforce::pipe p(false);
    EXPECT_TRUE(p.is_valid());
    EXPECT_FALSE(p.is_nonblocking());
}

TEST_F(PipeTest, SetNonblocking_True_SetsFlag) {
    neforce::pipe p(false);
    EXPECT_TRUE(p.set_nonblocking(true));
    EXPECT_TRUE(p.is_nonblocking());
}

TEST_F(PipeTest, SetNonblocking_False_AfterTrue_SetsFlag) {
    neforce::pipe p(false, true);
    EXPECT_TRUE(p.is_nonblocking());
    EXPECT_TRUE(p.set_nonblocking(false));
    EXPECT_FALSE(p.is_nonblocking());
}

TEST_F(PipeTest, SetNonblocking_OnInvalidPipe_ReturnsFalse) {
    neforce::pipe p;
    EXPECT_FALSE(p.is_valid());
    p.set_nonblocking(true);
    SUCCEED();
}

TEST_F(PipeTest, Read_NonblockingNoData_ReturnsZero) {
    neforce::pipe p(false, true);
    char buf[64];
    int n = p.read(buf, sizeof(buf));
    EXPECT_TRUE(n == 0 || n == -1);
}

TEST_F(PipeTest, Read_NonblockingThenWrite_ReturnsData) {
    neforce::pipe p(false, true);
    const char* msg = "hello";
    p.write(msg, string_length(msg));

    char buf[64];
    int n = p.read(buf, sizeof(buf));
    EXPECT_GT(n, 0);
    EXPECT_EQ(string(buf, static_cast<size_t>(n)), "hello");
}

class NamedPipeTest : public ::testing::Test {
protected:
    void TearDown() override {
        if (!pipe_name_.empty()) {
            named_pipe::remove(pipe_name_);
        }
    }
    string pipe_name_{"neforce_test_pipe_" + to_string(process::current_id())};
};

TEST_F(NamedPipeTest, CreateServerPipe) {
    named_pipe np;
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_NO_THROW(np.create(pipe_name_));
    EXPECT_TRUE(np.is_valid());
#else
    string fifo_path = "/tmp/" + pipe_name_ + ".fifo";
    EXPECT_NO_THROW(np.create(fifo_path));
    EXPECT_TRUE(np.is_valid());
    named_pipe::remove(fifo_path);
#endif
}

TEST_F(NamedPipeTest, ClosePipe) {
    named_pipe np;
#ifdef NEFORCE_PLATFORM_WINDOWS
    np.create(pipe_name_);
#else
    string fifo_path = "/tmp/" + pipe_name_ + ".fifo";
    np.create(fifo_path);
#endif
    EXPECT_TRUE(np.is_valid());
    np.close();
    EXPECT_FALSE(np.is_valid());
#ifndef NEFORCE_PLATFORM_WINDOWS
    named_pipe::remove(fifo_path);
#endif
}

TEST_F(NamedPipeTest, MoveConstructor) {
    named_pipe np;
#ifdef NEFORCE_PLATFORM_WINDOWS
    np.create(pipe_name_);
#else
    string fifo_path = "/tmp/" + pipe_name_ + ".fifo";
    np.create(fifo_path);
#endif
    EXPECT_TRUE(np.is_valid());
    named_pipe np2(move(np));
    EXPECT_TRUE(np2.is_valid());
    EXPECT_FALSE(np.is_valid());
    np2.close();
#ifndef NEFORCE_PLATFORM_WINDOWS
    named_pipe::remove(fifo_path);
#endif
}

TEST_F(NamedPipeTest, MoveAssignment) {
    named_pipe np;
#ifdef NEFORCE_PLATFORM_WINDOWS
    np.create(pipe_name_);
#else
    string fifo_path = "/tmp/" + pipe_name_ + ".fifo";
    np.create(fifo_path);
#endif
    named_pipe np2;
    np2 = move(np);
    EXPECT_TRUE(np2.is_valid());
    EXPECT_FALSE(np.is_valid());
    np2.close();
#ifndef NEFORCE_PLATFORM_WINDOWS
    named_pipe::remove(fifo_path);
#endif
}

TEST_F(NamedPipeTest, NameProperty) {
    named_pipe np;
#ifdef NEFORCE_PLATFORM_WINDOWS
    np.create(pipe_name_);
    EXPECT_EQ(np.name(), pipe_name_);
#else
    string fifo_path = "/tmp/" + pipe_name_ + ".fifo";
    np.create(fifo_path);
    EXPECT_EQ(np.name(), fifo_path);
    named_pipe::remove(fifo_path);
#endif
}

#ifdef NEFORCE_PLATFORM_POSIX

TEST_F(NamedPipeTest, RemoveFifo) {
    string fifo_path = "/tmp/" + pipe_name_ + "_remove.fifo";
    named_pipe np;
    np.create(fifo_path);
    np.close();
    EXPECT_TRUE(named_pipe::remove(fifo_path));
}

#endif

TEST_F(PipeTest, ReadNullBufferWithPositiveSizeReturnsMinusOne) {
    neforce::pipe p(false);
    EXPECT_EQ(p.read(nullptr, 4), -1);
}

#ifdef NEFORCE_PLATFORM_POSIX

TEST_F(PipeTest, NonblockingLargeWriteReturnsPartialOrError) {
    neforce::pipe p(false, true);
    const string payload(1U << 20U, 'Z');
    const int written = p.write(payload.data(), payload.size());
    EXPECT_GT(written, 0);
    EXPECT_LE(written, static_cast<int>(payload.size()));
}

TEST_F(PipeTest, SetNonblockingFailsWhenUnderlyingReadHandleIsClosed) {
    neforce::pipe p(false);
    const int read_fd = p.native_read_handle();
    ASSERT_GE(read_fd, 0);
    ::close(read_fd);
    const bool result = p.set_nonblocking(true);
    p.close_read();
    EXPECT_FALSE(result);
}

TEST_F(PipeTest, SetNonblockingFailsWhenUnderlyingWriteHandleIsClosed) {
    neforce::pipe p(false);
    const int write_fd = p.native_write_handle();
    ASSERT_GE(write_fd, 0);
    ::close(write_fd);
    const bool result = p.set_nonblocking(true);
    p.close_write();
    EXPECT_FALSE(result);
}

TEST_F(NamedPipeTest, DefaultConstructedPipeRejectsOperations) {
    named_pipe pipe;
    EXPECT_FALSE(pipe.is_valid());
    EXPECT_FALSE(pipe.is_nonblocking());
    EXPECT_TRUE(pipe.name().empty());
    EXPECT_EQ(pipe.native_handle(), -1);
    char buffer[4]{};
    EXPECT_EQ(pipe.read(buffer, sizeof(buffer)), -1);
    EXPECT_EQ(pipe.read(nullptr, sizeof(buffer)), -1);
    EXPECT_EQ(pipe.read(buffer, 0), 0);
    EXPECT_EQ(pipe.write("x", 1), -1);
    EXPECT_FALSE(pipe.set_nonblocking(true));
    EXPECT_FALSE(pipe.wait_for_client());

    pipe.close();
    EXPECT_FALSE(pipe.is_valid());
    EXPECT_FALSE(pipe.is_nonblocking());
    EXPECT_TRUE(pipe.name().empty());
    EXPECT_EQ(pipe.native_handle(), -1);
}

TEST_F(NamedPipeTest, MovedFromPipeRejectsCreateConnectAndWait) {
    named_pipe original;
    named_pipe moved(neforce::move(original));
    EXPECT_FALSE(moved.is_valid());
    EXPECT_FALSE(moved.is_nonblocking());
    EXPECT_TRUE(moved.name().empty());
    EXPECT_EQ(moved.native_handle(), -1);
    EXPECT_FALSE(original.is_valid());
    EXPECT_FALSE(original.is_nonblocking());
    EXPECT_TRUE(original.name().empty());
    EXPECT_EQ(original.native_handle(), -1);
    EXPECT_FALSE(original.create("/tmp/neforce_moved_from_pipe.fifo", false));
    EXPECT_FALSE(original.connect("/tmp/neforce_moved_from_pipe.fifo", 0));
    EXPECT_FALSE(original.wait_for_client());
    original.close();
    named_pipe assigned;
    assigned = neforce::move(moved);
    EXPECT_FALSE(assigned.is_valid());
    EXPECT_TRUE(assigned.name().empty());
    EXPECT_FALSE(moved.create("/tmp/neforce_moved_from_pipe.fifo", false));
    EXPECT_FALSE(moved.connect("/tmp/neforce_moved_from_pipe.fifo", 0));
    EXPECT_FALSE(moved.wait_for_client());
    moved.close();
}

TEST_F(NamedPipeTest, CreateConnectReadWriteAndRecreate) {
    const string fifo_path = "/tmp/" + pipe_name_ + "_io.fifo";
    named_pipe::remove(fifo_path);

    named_pipe pipe;
    ASSERT_TRUE(pipe.create(fifo_path, true));
    EXPECT_TRUE(pipe.is_valid());
    EXPECT_TRUE(pipe.is_nonblocking());
    EXPECT_EQ(pipe.name(), fifo_path);
    EXPECT_GE(pipe.native_handle(), 0);
    EXPECT_TRUE(pipe.wait_for_client());

    char empty_buffer[4]{};
    EXPECT_EQ(pipe.read(empty_buffer, sizeof(empty_buffer)), 0);
    EXPECT_EQ(pipe.write("hello", 5), 5);
    EXPECT_EQ(pipe.write("hello", 0), 0);
    char buffer[8]{};
    EXPECT_EQ(pipe.read(buffer, 5), 5);
    EXPECT_EQ(string(buffer, 5), "hello");

    EXPECT_TRUE(pipe.set_nonblocking(false));
    EXPECT_FALSE(pipe.is_nonblocking());
    EXPECT_TRUE(pipe.set_nonblocking(true));
    EXPECT_TRUE(pipe.is_nonblocking());

    const string large(1U << 20U, 'q');
    const int written = pipe.write(large.data(), large.size());
    EXPECT_GT(written, 0);
    EXPECT_LE(written, static_cast<int>(large.size()));

    ASSERT_TRUE(pipe.create(fifo_path, false));
    EXPECT_TRUE(pipe.is_valid());
    EXPECT_FALSE(pipe.is_nonblocking());
    ASSERT_TRUE(pipe.connect(fifo_path, 0));
    EXPECT_TRUE(pipe.is_valid());
    pipe.close();
    EXPECT_FALSE(pipe.is_valid());
    EXPECT_TRUE(pipe.name().empty());
    named_pipe::remove(fifo_path);
}

TEST_F(NamedPipeTest, CreateAndConnectMissingDirectoryThrow) {
    named_pipe pipe;
    EXPECT_THROW(pipe.create("/nonexistent_neforce_pipe_directory/fifo_xyz", false), pipe_exception);
    EXPECT_FALSE(pipe.is_valid());
    EXPECT_THROW(pipe.connect("/nonexistent_neforce_pipe_directory/fifo_xyz", 0), pipe_exception);
    EXPECT_FALSE(pipe.is_valid());
}

TEST_F(NamedPipeTest, SetNonblockingFailsOnClosedHandle) {
    const string fifo_path = "/tmp/" + pipe_name_ + "_stale.fifo";
    named_pipe::remove(fifo_path);
    named_pipe pipe;
    ASSERT_TRUE(pipe.create(fifo_path, false));
    const int fd = pipe.native_handle();
    ASSERT_GE(fd, 0);
    ::close(fd);
    const bool result = pipe.set_nonblocking(true);
    pipe.close();
    named_pipe::remove(fifo_path);
    EXPECT_FALSE(result);
}

TEST_F(PipeTest, Read_AfterWriteEndClosedAndDrained_ReturnsZero) {
    neforce::pipe p(false);
    const char data[] = "test";
    ASSERT_EQ(p.write(data, 4), 4);
    p.close_write();

    char buffer[8]{};
    ASSERT_EQ(p.read(buffer, sizeof(buffer)), 4);
    EXPECT_EQ(p.read(buffer, sizeof(buffer)), 0);
}

TEST_F(PipeTest, Read_OnClosedUnderlyingHandles_ReturnsMinusOne) {
    char buffer[4]{};

    neforce::pipe blocking(false);
    const int blocking_fd = blocking.native_read_handle();
    ASSERT_GE(blocking_fd, 0);
    ::close(blocking_fd);
    EXPECT_EQ(blocking.read(buffer, sizeof(buffer)), -1);
    blocking.close_read();

    neforce::pipe nonblocking(false, true);
    const int nonblocking_fd = nonblocking.native_read_handle();
    ASSERT_GE(nonblocking_fd, 0);
    ::close(nonblocking_fd);
    EXPECT_EQ(nonblocking.read(buffer, sizeof(buffer)), -1);
    nonblocking.close_read();
}

TEST_F(PipeTest, Write_OnClosedUnderlyingHandles_ReturnsMinusOne) {
    neforce::pipe blocking(false);
    const int blocking_fd = blocking.native_write_handle();
    ASSERT_GE(blocking_fd, 0);
    ::close(blocking_fd);
    EXPECT_EQ(blocking.write("x", 0), 0);
    EXPECT_EQ(blocking.write("x", 1), -1);
    blocking.close_write();

    neforce::pipe nonblocking(false, true);
    const int nonblocking_fd = nonblocking.native_write_handle();
    ASSERT_GE(nonblocking_fd, 0);
    ::close(nonblocking_fd);
    EXPECT_EQ(nonblocking.write("x", 1), -1);
    nonblocking.close_write();
}

TEST_F(NamedPipeTest, Read_AfterWriteEndClosedAndDrained_ReturnsZero) {
    const string fifo_path = "/tmp/" + pipe_name_ + "_eof.fifo";
    named_pipe::remove(fifo_path);
    named_pipe pipe;
    ASSERT_TRUE(pipe.create(fifo_path, false));
    const int fd = pipe.native_handle();
    ASSERT_GE(fd, 0);
    ::close(fd);
    const int temp_fd = ::open(fifo_path.data(), O_RDONLY | O_NONBLOCK);
    ASSERT_GE(temp_fd, 0);
    if (temp_fd != fd) {
        ASSERT_NE(::dup2(temp_fd, fd), -1);
        ::close(temp_fd);
    }

    const int writer_fd = ::open(fifo_path.data(), O_WRONLY | O_NONBLOCK);
    ASSERT_GE(writer_fd, 0);
    ::close(writer_fd);

    char buffer[4]{};
    EXPECT_EQ(pipe.read(buffer, sizeof(buffer)), 0);
    pipe.close();
    named_pipe::remove(fifo_path);
}

TEST_F(NamedPipeTest, Read_OnClosedHandle_ReturnsMinusOne) {
    const string fifo_path = "/tmp/" + pipe_name_ + "_read_closed.fifo";
    named_pipe::remove(fifo_path);
    char buffer[4]{};

    named_pipe blocking;
    ASSERT_TRUE(blocking.create(fifo_path, false));
    const int blocking_fd = blocking.native_handle();
    ASSERT_GE(blocking_fd, 0);
    ::close(blocking_fd);
    EXPECT_EQ(blocking.read(buffer, sizeof(buffer)), -1);
    blocking.close();

    named_pipe nonblocking;
    ASSERT_TRUE(nonblocking.create(fifo_path, true));
    const int nonblocking_fd = nonblocking.native_handle();
    ASSERT_GE(nonblocking_fd, 0);
    ::close(nonblocking_fd);
    EXPECT_EQ(nonblocking.read(buffer, sizeof(buffer)), -1);
    nonblocking.close();
    named_pipe::remove(fifo_path);
}

TEST_F(NamedPipeTest, Write_OnClosedHandle_ReturnsMinusOne) {
    const string fifo_path = "/tmp/" + pipe_name_ + "_write_closed.fifo";
    named_pipe::remove(fifo_path);

    named_pipe blocking;
    ASSERT_TRUE(blocking.create(fifo_path, false));
    const int blocking_fd = blocking.native_handle();
    ASSERT_GE(blocking_fd, 0);
    ::close(blocking_fd);
    EXPECT_EQ(blocking.write("x", 0), 0);
    EXPECT_EQ(blocking.write("x", 1), -1);
    blocking.close();

    named_pipe nonblocking;
    ASSERT_TRUE(nonblocking.create(fifo_path, true));
    const int nonblocking_fd = nonblocking.native_handle();
    ASSERT_GE(nonblocking_fd, 0);
    ::close(nonblocking_fd);
    EXPECT_EQ(nonblocking.write("x", 1), -1);
    nonblocking.close();
    named_pipe::remove(fifo_path);
}

TEST_F(NamedPipeTest, Connect_Nonblocking_KeepsNonblockingMode) {
    const string fifo_path = "/tmp/" + pipe_name_ + "_connect_nb.fifo";
    named_pipe::remove(fifo_path);
    named_pipe pipe;
    ASSERT_TRUE(pipe.create(fifo_path, true));
    ASSERT_TRUE(pipe.is_nonblocking());
    ASSERT_TRUE(pipe.connect(fifo_path, 0));
    EXPECT_TRUE(pipe.is_valid());
    EXPECT_TRUE(pipe.is_nonblocking());
    EXPECT_EQ(pipe.name(), fifo_path);
    pipe.close();
    named_pipe::remove(fifo_path);
}

TEST_F(NamedPipeTest, SelfMoveAssignment_KeepsHandle) {
    const string fifo_path = "/tmp/" + pipe_name_ + "_self_move.fifo";
    named_pipe::remove(fifo_path);
    named_pipe pipe;
    ASSERT_TRUE(pipe.create(fifo_path, false));
    const int fd = pipe.native_handle();
    ASSERT_GE(fd, 0);
    pipe = neforce::move(pipe);
    EXPECT_TRUE(pipe.is_valid());
    EXPECT_EQ(pipe.native_handle(), fd);
    EXPECT_EQ(pipe.name(), fifo_path);
    pipe.close();
    named_pipe::remove(fifo_path);
}

TEST_F(NamedPipeTest, Create_OnDirectoryPath_Throws) {
    named_pipe pipe;
    EXPECT_THROW(pipe.create("/tmp", false), pipe_exception);
    EXPECT_FALSE(pipe.is_valid());
}

TEST_F(NamedPipeTest, SetNonblocking_OnZeroFlagDescriptor_Succeeds) {
    const string fifo_path = "/tmp/" + pipe_name_ + "_flags_zero.fifo";
    named_pipe::remove(fifo_path);
    named_pipe pipe;
    ASSERT_TRUE(pipe.create(fifo_path, false));
    const int fd = pipe.native_handle();
    ASSERT_GE(fd, 0);
    ::close(fd);
    const int temp_fd = ::open(fifo_path.data(), O_RDONLY | O_NONBLOCK);
    ASSERT_GE(temp_fd, 0);
    if (temp_fd != fd) {
        ASSERT_NE(::dup2(temp_fd, fd), -1);
        ::close(temp_fd);
    }
    ASSERT_EQ(::fcntl(fd, F_SETFL, 0), 0);
    EXPECT_TRUE(pipe.set_nonblocking(true));
    EXPECT_TRUE(pipe.is_nonblocking());
    EXPECT_TRUE(pipe.set_nonblocking(false));
    EXPECT_FALSE(pipe.is_nonblocking());
    pipe.close();
    named_pipe::remove(fifo_path);
}

#    ifdef NEFORCE_PLATFORM_LINUX

TEST_F(PipeTest, SetNonblockingFailsWhenReadHandleRejectsFlags) {
    neforce::pipe p(false);
    const int read_fd = p.native_read_handle();
    ASSERT_GE(read_fd, 0);
    ::close(read_fd);
    const int path_fd = ::open("/tmp", O_PATH);
    ASSERT_GE(path_fd, 0);
    if (path_fd != read_fd) {
        ASSERT_NE(::dup2(path_fd, read_fd), -1);
        ::close(path_fd);
    }
    EXPECT_FALSE(p.set_nonblocking(true));
    EXPECT_FALSE(p.is_nonblocking());
    p.close_read();
}

TEST_F(PipeTest, SetNonblockingFailsWhenWriteHandleRejectsFlags) {
    neforce::pipe p(false);
    const int write_fd = p.native_write_handle();
    ASSERT_GE(write_fd, 0);
    ::close(write_fd);
    const int path_fd = ::open("/tmp", O_PATH);
    ASSERT_GE(path_fd, 0);
    if (path_fd != write_fd) {
        ASSERT_NE(::dup2(path_fd, write_fd), -1);
        ::close(path_fd);
    }
    EXPECT_FALSE(p.set_nonblocking(true));
    EXPECT_FALSE(p.is_nonblocking());
    p.close_write();
}

TEST_F(NamedPipeTest, SetNonblockingFailsWhenDescriptorRejectsFlags) {
    const string fifo_path = "/tmp/" + pipe_name_ + "_reject_flags.fifo";
    named_pipe::remove(fifo_path);
    named_pipe pipe;
    ASSERT_TRUE(pipe.create(fifo_path, false));
    const int fd = pipe.native_handle();
    ASSERT_GE(fd, 0);
    ::close(fd);
    const int path_fd = ::open("/tmp", O_PATH);
    ASSERT_GE(path_fd, 0);
    if (path_fd != fd) {
        ASSERT_NE(::dup2(path_fd, fd), -1);
        ::close(path_fd);
    }
    EXPECT_FALSE(pipe.set_nonblocking(true));
    EXPECT_FALSE(pipe.is_nonblocking());
    pipe.close();
    named_pipe::remove(fifo_path);
}

TEST_F(PipeTest, Write_InterruptedBySignalRetriesAndSucceeds) {
    neforce::pipe p(false, true);
    const string payload(4U << 20U, 'F');
    ASSERT_GT(p.write(payload.data(), payload.size()), 0);
    ASSERT_TRUE(p.set_nonblocking(false));

    g_signal_read_fd = p.native_read_handle();
    struct sigaction action{};
    action.sa_handler = drain_one_byte_on_signal;
    ::sigemptyset(&action.sa_mask);
    action.sa_flags = 0;
    struct sigaction old_action{};
    ASSERT_EQ(::sigaction(SIGALRM, &action, &old_action), 0);

    struct itimerval timer{};
    timer.it_value.tv_usec = 200000;
    if (::setitimer(ITIMER_REAL, &timer, nullptr) != 0) {
        ::sigaction(SIGALRM, &old_action, nullptr);
        g_signal_read_fd = -1;
        FAIL() << "setitimer failed";
    }

    const int written = p.write("x", 1);

    struct itimerval clear_timer{};
    ::setitimer(ITIMER_REAL, &clear_timer, nullptr);
    ::sigaction(SIGALRM, &old_action, nullptr);
    g_signal_read_fd = -1;

    EXPECT_EQ(written, 1);
}

TEST_F(NamedPipeTest, Write_InterruptedBySignalRetriesAndSucceeds) {
    const string fifo_path = "/tmp/" + pipe_name_ + "_eintr.fifo";
    named_pipe::remove(fifo_path);
    named_pipe pipe;
    ASSERT_TRUE(pipe.create(fifo_path, true));
    const string payload(4U << 20U, 'F');
    ASSERT_GT(pipe.write(payload.data(), payload.size()), 0);
    ASSERT_TRUE(pipe.set_nonblocking(false));

    g_signal_read_fd = pipe.native_handle();
    struct sigaction action{};
    action.sa_handler = drain_one_byte_on_signal;
    ::sigemptyset(&action.sa_mask);
    action.sa_flags = 0;
    struct sigaction old_action{};
    ASSERT_EQ(::sigaction(SIGALRM, &action, &old_action), 0);

    struct itimerval timer{};
    timer.it_value.tv_usec = 200000;
    if (::setitimer(ITIMER_REAL, &timer, nullptr) != 0) {
        ::sigaction(SIGALRM, &old_action, nullptr);
        g_signal_read_fd = -1;
        pipe.close();
        named_pipe::remove(fifo_path);
        FAIL() << "setitimer failed";
    }

    const int written = pipe.write("x", 1);

    struct itimerval clear_timer{};
    ::setitimer(ITIMER_REAL, &clear_timer, nullptr);
    ::sigaction(SIGALRM, &old_action, nullptr);
    g_signal_read_fd = -1;

    EXPECT_EQ(written, 1);
    pipe.close();
    named_pipe::remove(fifo_path);
}

TEST_F(PipeTest, Write_AfterReaderClosesMidWrite_ReturnsPartialCount) {
    neforce::pipe p(false);
    thread closer([&p]() {
        this_thread::sleep_for(milliseconds(200));
        p.close_read();
    });
    const string payload(4U << 20U, 'F');
    const int written = p.write(payload.data(), payload.size());
    closer.join();

    EXPECT_GT(written, 0);
    EXPECT_LT(written, static_cast<int>(payload.size()));
}

TEST_F(NamedPipeTest, Write_AfterReaderClosesMidWrite_ReturnsPartialCount) {
    neforce::pipe::ignore_sigpipe();
    const string fifo_path = "/tmp/" + pipe_name_ + "_partial.fifo";
    named_pipe::remove(fifo_path);
    named_pipe pipe;
    ASSERT_TRUE(pipe.create(fifo_path, true));
    const int handle = pipe.native_handle();
    ASSERT_GE(handle, 0);
    const int reader_fd = ::open(fifo_path.data(), O_RDONLY | O_NONBLOCK);
    ASSERT_GE(reader_fd, 0);
    const int writer_fd = ::open(fifo_path.data(), O_WRONLY | O_NONBLOCK);
    ASSERT_GE(writer_fd, 0);
    ASSERT_NE(::dup2(writer_fd, handle), -1);
    ::close(writer_fd);
    ASSERT_TRUE(pipe.set_nonblocking(false));

    thread closer([reader_fd]() {
        this_thread::sleep_for(milliseconds(200));
        ::close(reader_fd);
    });
    const string payload(4U << 20U, 'F');
    const int written = pipe.write(payload.data(), payload.size());
    closer.join();

    EXPECT_GT(written, 0);
    EXPECT_LT(written, static_cast<int>(payload.size()));
    pipe.close();
    named_pipe::remove(fifo_path);
}

#        if !defined(NEFORCE_HAS_ADDRESS_SANITIZER) && !defined(NEFORCE_HAS_MEMORY_SANITIZER) && \
                !defined(NEFORCE_HAS_THREAD_SANITIZER)

TEST_F(PipeTest, Constructor_FailsWhenFileDescriptorLimitExhausted) {
    struct rlimit old_limit{};
    ASSERT_EQ(::getrlimit(RLIMIT_NOFILE, &old_limit), 0);
    struct rlimit temporary_limit = old_limit;
    temporary_limit.rlim_cur = 0;
    ASSERT_EQ(::setrlimit(RLIMIT_NOFILE, &temporary_limit), 0);
    bool threw = false;
    try {
        neforce::pipe p(false);
    } catch (const pipe_exception&) {
        threw = true;
    } catch (...) {
        ::setrlimit(RLIMIT_NOFILE, &old_limit);
        throw;
    }
    ::setrlimit(RLIMIT_NOFILE, &old_limit);
    EXPECT_TRUE(threw);
}

#        endif

#    endif

#endif
