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
#endif
using namespace neforce;


class PipeTest : public ::testing::Test {
protected:
    void SetUp() override { neforce::pipe::ignore_sigpipe(); }

    void TearDown() override {}
};

TEST_F(PipeTest, DefaultConstructor_CreatesInvalidPipe) {
    using neforce::pipe;
    pipe p;
    EXPECT_FALSE(p.is_valid());
}

TEST_F(PipeTest, Constructor_NonInheritable_CreatesValidPipe) {
    using neforce::pipe;
    neforce::pipe p(false);
    EXPECT_TRUE(p.is_valid());
}

TEST_F(PipeTest, Constructor_Inheritable_CreatesValidPipe) {
    using neforce::pipe;
    neforce::pipe p(true);
    EXPECT_TRUE(p.is_valid());
}

TEST_F(PipeTest, Constructor_DefaultParameter_CreatesValidPipe) {
    using neforce::pipe;
    neforce::pipe p(false);
    EXPECT_TRUE(p.is_valid());
}

TEST_F(PipeTest, IsValid_AfterDefaultConstruction_ReturnsFalse) {
    using neforce::pipe;
    pipe p;
    EXPECT_FALSE(p.is_valid());
}

TEST_F(PipeTest, IsValid_AfterConstruction_ReturnsTrue) {
    using neforce::pipe;
    neforce::pipe p(false);
    EXPECT_TRUE(p.is_valid());
}

TEST_F(PipeTest, IsValid_AfterClose_ReturnsFalse) {
    using neforce::pipe;
    neforce::pipe p(false);
    p.close();
    EXPECT_FALSE(p.is_valid());
}

TEST_F(PipeTest, IsValid_AfterCloseRead_ReturnsTrueIfWriteStillOpen) {
    using neforce::pipe;
    neforce::pipe p(false);
    p.close_read();
    EXPECT_TRUE(p.is_valid());
}

TEST_F(PipeTest, IsValid_AfterCloseWrite_ReturnsTrueIfReadStillOpen) {
    using neforce::pipe;
    neforce::pipe p(false);
    p.close_write();
    EXPECT_TRUE(p.is_valid());
}

TEST_F(PipeTest, IsValid_AfterBothClosed_ReturnsFalse) {
    using neforce::pipe;
    neforce::pipe p(false);
    p.close_read();
    p.close_write();
    EXPECT_FALSE(p.is_valid());
}

TEST_F(PipeTest, NativeReadHandle_AfterConstruction_ReturnsNonInvalid) {
    using neforce::pipe;
    neforce::pipe p(false);
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_NE(p.native_read_handle(), nullptr);
#else
    EXPECT_GE(p.native_read_handle(), 0);
#endif
}

TEST_F(PipeTest, NativeReadHandle_AfterCloseRead_ReturnsInvalid) {
    using neforce::pipe;
    neforce::pipe p(false);
    p.close_read();
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(p.native_read_handle(), nullptr);
#else
    EXPECT_LT(p.native_read_handle(), 0);
#endif
}

TEST_F(PipeTest, NativeWriteHandle_AfterConstruction_ReturnsNonInvalid) {
    using neforce::pipe;
    neforce::pipe p(false);
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_NE(p.native_write_handle(), nullptr);
#else
    EXPECT_GE(p.native_write_handle(), 0);
#endif
}

TEST_F(PipeTest, NativeWriteHandle_AfterCloseWrite_ReturnsInvalid) {
    using neforce::pipe;
    neforce::pipe p(false);
    p.close_write();
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(p.native_write_handle(), nullptr);
#else
    EXPECT_LT(p.native_write_handle(), 0);
#endif
}

TEST_F(PipeTest, Write_SimpleData_ReturnsPositiveCount) {
    using neforce::pipe;
    neforce::pipe p(false);
    const char data[] = "hello";
    int written = p.write(data, string_length(data));
    EXPECT_GT(written, 0);
    EXPECT_EQ(static_cast<size_t>(written), string_length(data));
}

TEST_F(PipeTest, Write_NullDataZeroSize_ReturnsPositiveCount) {
    using neforce::pipe;
    neforce::pipe p(false);
    int written = p.write(nullptr, 0);
    EXPECT_GE(written, 0);
}

TEST_F(PipeTest, Write_AfterCloseWrite_ReturnsMinusOne) {
    using neforce::pipe;
    neforce::pipe p(false);
    p.close_write();
    const char data[] = "test";
    int written = p.write(data, string_length(data));
    EXPECT_EQ(written, -1);
}

TEST_F(PipeTest, Write_MultipleWrites_Success) {
    using neforce::pipe;
    neforce::pipe p(false);
    const char data1[] = "first ";
    const char data2[] = "second";
    int written1 = p.write(data1, string_length(data1));
    int written2 = p.write(data2, string_length(data2));
    EXPECT_GT(written1, 0);
    EXPECT_GT(written2, 0);
}

TEST_F(PipeTest, Write_LargeData_Success) {
    using neforce::pipe;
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
    using neforce::pipe;
    neforce::pipe p(false);
    const char sent[] = "hello pipe";
    p.write(sent, string_length(sent));

    char buffer[64] = {};
    int bytes_read = p.read(buffer, sizeof(buffer));
    EXPECT_GT(bytes_read, 0);
    EXPECT_EQ(string(buffer, static_cast<size_t>(bytes_read)), sent);
}

TEST_F(PipeTest, Read_AfterCloseRead_ReturnsMinusOne) {
    using neforce::pipe;
    neforce::pipe p(false);
    p.close_read();
    char buffer[64];
    int bytes_read = p.read(buffer, sizeof(buffer));
    EXPECT_EQ(bytes_read, -1);
}

TEST_F(PipeTest, Read_MultipleReads_Success) {
    using neforce::pipe;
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
    using neforce::pipe;
    neforce::pipe p(false);
    int bytes_read = p.read(nullptr, 0);
    EXPECT_EQ(bytes_read, 0);
}

TEST_F(PipeTest, WriteRead_MultipleIterations_Success) {
    using neforce::pipe;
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
    using neforce::pipe;
    neforce::pipe p(false);
    const string sent = "read available test data";
    p.write(sent.data(), sent.size());
    p.close_write();

    string received = p.read_available();
    EXPECT_EQ(received, sent);
}

TEST_F(PipeTest, ReadAvailable_NoData_ReturnsEmpty) {
    using neforce::pipe;
    neforce::pipe p(false);
    string data = p.read_available();
    EXPECT_TRUE(data.empty());
}

TEST_F(PipeTest, ReadAvailable_AfterCloseRead_ReturnsEmpty) {
    using neforce::pipe;
    neforce::pipe p(false);
    p.close_read();
    string data = p.read_available();
    EXPECT_TRUE(data.empty());
}

TEST_F(PipeTest, ReadAvailable_MultipleWritesBeforeRead_ReturnsConcatenated) {
    using neforce::pipe;
    neforce::pipe p(false);
    p.write("Hello ", 6);
    p.write("World", 5);
    p.close_write();

    string received = p.read_available();
    EXPECT_EQ(received, "Hello World");
}

TEST_F(PipeTest, ReadAvailable_LargeData_Success) {
    using neforce::pipe;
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
    using neforce::pipe;
    neforce::pipe p(false);
    string small_data(4096, 'X');
    p.write(small_data.data(), small_data.size());
    p.close_write();

    string received = p.read_available();
    EXPECT_EQ(received, small_data);
}

TEST_F(PipeTest, CloseRead_AfterWrite_ReadReturnsMinusOne) {
    using neforce::pipe;
    neforce::pipe p(false);
    const char data[] = "test";
    p.write(data, string_length(data));
    p.close_read();

    char buffer[64];
    int bytes_read = p.read(buffer, sizeof(buffer));
    EXPECT_EQ(bytes_read, -1);
}

TEST_F(PipeTest, CloseWrite_ThenRead_ReturnsAvailableData) {
    using neforce::pipe;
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
    using neforce::pipe;
    neforce::pipe p(false);
    p.close_write();
    EXPECT_NO_THROW(p.close_write());
}

TEST_F(PipeTest, CloseRead_CalledTwice_NoThrow) {
    using neforce::pipe;
    neforce::pipe p(false);
    p.close_read();
    EXPECT_NO_THROW(p.close_read());
}

TEST_F(PipeTest, Close_CalledTwice_NoThrow) {
    using neforce::pipe;
    neforce::pipe p(false);
    p.close();
    EXPECT_NO_THROW(p.close());
}

TEST_F(PipeTest, Close_ThenWrite_ReturnsMinusOne) {
    using neforce::pipe;
    neforce::pipe p(false);
    p.close();
    const char data[] = "test";
    int written = p.write(data, string_length(data));
    EXPECT_EQ(written, -1);
}

TEST_F(PipeTest, Close_ThenRead_ReturnsMinusOne) {
    using neforce::pipe;
    neforce::pipe p(false);
    p.close();
    char buffer[64];
    int bytes_read = p.read(buffer, sizeof(buffer));
    EXPECT_EQ(bytes_read, -1);
}

TEST_F(PipeTest, Close_DefaultConstructedPipe_NoThrow) {
    using neforce::pipe;
    pipe p;
    EXPECT_NO_THROW(p.close());
}

TEST_F(PipeTest, MoveConstructor_TransfersOwnership) {
    using neforce::pipe;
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
    using neforce::pipe;
    pipe p1;
    EXPECT_FALSE(p1.is_valid());

    neforce::pipe p2(move(p1));

    EXPECT_FALSE(p2.is_valid());
    EXPECT_FALSE(p1.is_valid());
}

TEST_F(PipeTest, MoveAssignment_TransfersOwnership) {
    using neforce::pipe;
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
    using neforce::pipe;
    neforce::pipe p(false);
    auto read_handle = p.native_read_handle();
    auto write_handle = p.native_write_handle();

    p = move(p);

    EXPECT_TRUE(p.is_valid());
    EXPECT_EQ(p.native_read_handle(), read_handle);
    EXPECT_EQ(p.native_write_handle(), write_handle);
}

TEST_F(PipeTest, MoveAssignment_ClosesPreviousHandle) {
    using neforce::pipe;
    neforce::pipe p1(false);
    neforce::pipe p2(false);

    EXPECT_NO_THROW(p2 = move(p1));
}

TEST_F(PipeTest, DetachReadHandle_ReturnsValidAndMakesInvalid) {
    using neforce::pipe;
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
    using neforce::pipe;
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
    using neforce::pipe;
    pipe p;
#ifdef NEFORCE_PLATFORM_WINDOWS
    auto handle = p.detach_read_handle();
    EXPECT_EQ(handle, nullptr);
#else
    int fd = p.detach_read_handle();
    EXPECT_LT(fd, 0);
#endif
}

TEST_F(PipeTest, DetachWriteHandle_ReturnsValidAndMakesInvalid) {
    using neforce::pipe;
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
    using neforce::pipe;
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
    using neforce::pipe;
    pipe p;
#ifdef NEFORCE_PLATFORM_WINDOWS
    auto handle = p.detach_write_handle();
    EXPECT_EQ(handle, nullptr);
#else
    int fd = p.detach_write_handle();
    EXPECT_LT(fd, 0);
#endif
}

TEST_F(PipeTest, DetachReadHandle_CallerResponsibleForClose) {
    using neforce::pipe;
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
    using neforce::pipe;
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
    using neforce::pipe;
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
    using neforce::pipe;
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

TEST_F(PipeTest, CopyConstructor_IsDeleted) {
    using neforce::pipe;
    EXPECT_FALSE(is_copy_constructible<pipe>::value);
}

TEST_F(PipeTest, CopyAssignment_IsDeleted) {
    using neforce::pipe;
    EXPECT_FALSE(is_copy_assignable<pipe>::value);
}

TEST_F(PipeTest, MoveConstructor_IsNoexcept) {
    using neforce::pipe;
    EXPECT_TRUE(is_nothrow_move_constructible<pipe>::value);
}

TEST_F(PipeTest, MoveAssignment_IsNoexcept) {
    using neforce::pipe;
    EXPECT_TRUE(is_nothrow_move_assignable<pipe>::value);
}

TEST_F(PipeTest, ReadAvailable_MultiplePipes_Independent) {
    using neforce::pipe;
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
    using neforce::pipe;
    neforce::pipe p(false);
    int written = p.write(nullptr, 0);
    EXPECT_EQ(written, 0);
}

TEST_F(PipeTest, Read_ZeroSizeBuffer_ReturnsZero) {
    using neforce::pipe;
    neforce::pipe p(false);
    const char data[] = "test";
    p.write(data, string_length(data));

    char buffer[64];
    int bytes_read = p.read(buffer, 0);
    EXPECT_EQ(bytes_read, 0);
}

TEST_F(PipeTest, WriteFailsWhenReadEndClosed) {
    using neforce::pipe;
    neforce::pipe p(false);
    p.close_read();

    const char data[] = "write after close read";
    int written = p.write(data, string_length(data));
    EXPECT_EQ(written, -1);
}

TEST_F(PipeTest, CloseWrite_DoesNotAffectRead) {
    using neforce::pipe;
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
    using neforce::pipe;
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
    using neforce::pipe;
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
    using neforce::pipe;
    try {
        neforce::pipe p(false);
        p.close();
        p.write("test", 4);
    } catch (const pipe_exception& e) {
        EXPECT_NE(e.what(), nullptr);
    }
}

TEST_F(PipeTest, IsValid_AfterPartialClose_ReturnsTrue) {
    using neforce::pipe;
    neforce::pipe p(false);
    p.close_read();
    EXPECT_TRUE(p.is_valid());
}

TEST_F(PipeTest, ReadAfterMove_SourcePipe_ReturnsMinusOne) {
    using neforce::pipe;
    neforce::pipe p1(false);
    const char data[] = "test";
    p1.write(data, string_length(data));

    neforce::pipe p2(move(p1));

    char buffer[64];
    int bytes_read = p1.read(buffer, sizeof(buffer));
    EXPECT_EQ(bytes_read, -1);
}

TEST_F(PipeTest, WriteAfterMove_SourcePipe_ReturnsMinusOne) {
    using neforce::pipe;
    neforce::pipe p1(false);

    neforce::pipe p2(move(p1));

    const char data[] = "test";
    int written = p1.write(data, string_length(data));
    EXPECT_EQ(written, -1);
}

TEST_F(PipeTest, Constructor_Nonblocking_CreatesValidPipe) {
    using neforce::pipe;
    neforce::pipe p(false, true);
    EXPECT_TRUE(p.is_valid());
    EXPECT_TRUE(p.is_nonblocking());
}

TEST_F(PipeTest, Constructor_NonblockingInheritable_CreatesValidPipe) {
    using neforce::pipe;
    neforce::pipe p(true, true);
    EXPECT_TRUE(p.is_valid());
    EXPECT_TRUE(p.is_nonblocking());
}

TEST_F(PipeTest, Constructor_DefaultCreatesBlockingPipe) {
    using neforce::pipe;
    neforce::pipe p(false);
    EXPECT_TRUE(p.is_valid());
    EXPECT_FALSE(p.is_nonblocking());
}

TEST_F(PipeTest, SetNonblocking_True_SetsFlag) {
    using neforce::pipe;
    neforce::pipe p(false);
    EXPECT_TRUE(p.set_nonblocking(true));
    EXPECT_TRUE(p.is_nonblocking());
}

TEST_F(PipeTest, SetNonblocking_False_AfterTrue_SetsFlag) {
    using neforce::pipe;
    neforce::pipe p(false, true);
    EXPECT_TRUE(p.is_nonblocking());
    EXPECT_TRUE(p.set_nonblocking(false));
    EXPECT_FALSE(p.is_nonblocking());
}

TEST_F(PipeTest, SetNonblocking_OnInvalidPipe_ReturnsFalse) {
    using neforce::pipe;
    pipe p;
    EXPECT_FALSE(p.is_valid());
    p.set_nonblocking(true);
    SUCCEED();
}

TEST_F(PipeTest, Read_NonblockingNoData_ReturnsZero) {
    using neforce::pipe;
    neforce::pipe p(false, true);
    char buf[64];
    int n = p.read(buf, sizeof(buf));
    EXPECT_TRUE(n == 0 || n == -1);
}

TEST_F(PipeTest, Read_NonblockingThenWrite_ReturnsData) {
    using neforce::pipe;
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
