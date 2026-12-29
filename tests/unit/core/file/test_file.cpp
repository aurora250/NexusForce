#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/file/path_tree.hpp>
#include <NeForce/core/exception/errc.hpp>
#include <NeForce/core/numeric/numeric_traits.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/system/process.hpp>
#include <gtest/gtest.h>
#ifndef NEFORCE_PLATFORM_WINDOWS
#    include <unistd.h>
#endif
#ifdef NEFORCE_PLATFORM_LINUX
#    include <sys/mman.h>
#    include <sys/stat.h>
#endif
using namespace neforce;

namespace {
    const file::native_handle_type invalid_handle =
#ifdef NEFORCE_PLATFORM_WINDOWS
            INVALID_HANDLE_VALUE;
#else
            -1;
#endif
} // namespace


class FileTest : public ::testing::Test {
protected:
    void SetUp() override {
        test_dir_ = path::temp_directory_path() / path("neforce_file_test_" + to_string(process::current_id()));
        if (!test_dir_.exists()) {
            filesystem::create_directories(test_dir_);
        }
    }

    void TearDown() override {
        if (test_dir_.exists()) {
            filesystem::remove_all(test_dir_);
        }
    }

    path get_test_path(const string& name) const { return test_dir_ / path(name); }

    path test_dir_;
};

TEST_F(FileTest, DefaultConstructor) {
    file f;
    EXPECT_FALSE(f.is_opened());
    EXPECT_TRUE(f.file_path().empty());
}

TEST_F(FileTest, ConstructorOpenFile) {
    auto p = get_test_path("constructor_test.txt");
    filesystem::create_and_write(p, "hello");

    file f(p);
    EXPECT_TRUE(f.is_opened());
    EXPECT_FALSE(f.is_append());
    EXPECT_EQ(f.read(5), "hello");
}

TEST_F(FileTest, ConstructorOpenFileAppend) {
    auto p = get_test_path("append_test.txt");
    filesystem::create_and_write(p, "hello");

    file f(p, true);
    EXPECT_TRUE(f.is_opened());
    EXPECT_TRUE(f.is_append());
}

TEST_F(FileTest, ConstructorOpenNonExistentFile) {
    auto p = get_test_path("nonexistent.txt");
    file f(p);
    EXPECT_FALSE(f.is_opened());
}

TEST_F(FileTest, MoveConstructor) {
    auto p = get_test_path("move_ctor.txt");
    filesystem::create_and_write(p, "test data");

    file f1(p);
    EXPECT_TRUE(f1.is_opened());

    file f2(move(f1));
    EXPECT_TRUE(f2.is_opened());
    EXPECT_FALSE(f1.is_opened());
    EXPECT_EQ(f2.read(9), "test data");
}

TEST_F(FileTest, MoveAssignment) {
    auto p1 = get_test_path("move_assign1.txt");
    auto p2 = get_test_path("move_assign2.txt");
    filesystem::create_and_write(p1, "first");
    filesystem::create_and_write(p2, "second");

    file f1(p1);
    file f2(p2);

    f1 = move(f2);
    EXPECT_TRUE(f1.is_opened());
    EXPECT_FALSE(f2.is_opened());
    EXPECT_EQ(f1.read(6), "second");
}

TEST_F(FileTest, MoveAssignmentSelf) {
    auto p = get_test_path("move_self.txt");
    filesystem::create_and_write(p, "data");

    file f(p);
    f = move(f);
    EXPECT_TRUE(f.is_opened());
    EXPECT_EQ(f.read(4), "data");
}

TEST_F(FileTest, DestructorClosesFile) {
    auto p = get_test_path("destructor_test.txt");
    {
        file f;
        f.open(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_force,
               file_attri::normal);
        f.write("content", 7);
    }
    file f2(p);
    EXPECT_TRUE(f2.is_opened());
    EXPECT_EQ(f2.read(7), "content");
}

TEST_F(FileTest, OpenCreatesNewFile) {
    auto p = get_test_path("open_create.txt");
    file f;
    bool result = f.open(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_force,
                         file_attri::normal);
    EXPECT_TRUE(result);
    EXPECT_TRUE(f.is_opened());
    EXPECT_TRUE(p.exists());
}

TEST_F(FileTest, OpenExistingFile) {
    auto p = get_test_path("open_existing.txt");
    filesystem::create_and_write(p, "existing");

    file f;
    bool result = f.open(p);
    EXPECT_TRUE(result);
    EXPECT_TRUE(f.is_opened());
    EXPECT_EQ(f.read(8), "existing");
}

TEST_F(FileTest, OpenAppendMode) {
    auto p = get_test_path("open_append.txt");
    filesystem::create_and_write(p, "initial\n");

    file f;
    f.open(p, true);
    f.write("appended\n", 9);
    f.close();

    file f2(p);
    EXPECT_EQ(f2.read(), "initial\nappended\n");
}

TEST_F(FileTest, OpenDefaultParameters) {
    auto p = get_test_path("open_default.txt");
    filesystem::create_and_write(p, "default");

    file f;
    bool result = f.open();
    EXPECT_FALSE(result);
}

TEST_F(FileTest, ReopenWithPath) {
    auto p = get_test_path("reopen_path.txt");
    filesystem::create_and_write(p, "first");

    file f(p);
    f.close();

    bool result = f.open(p);
    EXPECT_TRUE(result);
    EXPECT_TRUE(f.is_opened());
}

TEST_F(FileTest, Close) {
    auto p = get_test_path("close_test.txt");
    filesystem::create_and_write(p, "test");

    file f(p);
    EXPECT_TRUE(f.is_opened());

    f.close();
    EXPECT_FALSE(f.is_opened());
}

TEST_F(FileTest, CloseNotOpened) {
    file f;
    f.close();
    EXPECT_FALSE(f.is_opened());
}

TEST_F(FileTest, CloseFlushesBuffer) {
    auto p = get_test_path("close_flush.txt");
    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_force,
           file_attri::normal);
    f.write("buffered", 8);
    f.close();

    file f2(p);
    EXPECT_EQ(f2.read(8), "buffered");
}

TEST_F(FileTest, Flush) {
    auto p = get_test_path("flush_test.txt");
    {
        file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_force,
               file_attri::normal);
        EXPECT_EQ(f.write("before_flush"), 12);
        EXPECT_TRUE(f.flush());
    }
    {
        file f2(p);
        EXPECT_EQ(f2.read(12), "before_flush");
    }
}

TEST_F(FileTest, FlushNotOpened) {
    file f;
    EXPECT_FALSE(f.flush());
}

TEST_F(FileTest, WriteStringWithSize) {
    auto p = get_test_path("write_str_size.txt");
    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_force,
           file_attri::normal);

    file::size_type written = f.write(string("hello world"), 5);
    EXPECT_EQ(written, 5);
    f.close();

    file f2(p);
    EXPECT_EQ(f2.read(5), "hello");
}

TEST_F(FileTest, WriteFullString) {
    auto p = get_test_path("write_full_str.txt");
    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_force,
           file_attri::normal);

    file::size_type written = f.write(string("complete"));
    EXPECT_EQ(written, 8);
    f.close();

    file f2(p);
    EXPECT_EQ(f2.read(8), "complete");
}

TEST_F(FileTest, WriteVoidPointer) {
    auto p = get_test_path("write_void.txt");
    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_force,
           file_attri::normal);

    const char data[] = "raw data";
    file::size_type written = f.write(static_cast<const void*>(data), 8);
    EXPECT_EQ(written, 8);
    f.close();

    file f2(p);
    EXPECT_EQ(f2.read(8), "raw data");
}

TEST_F(FileTest, WriteNullData) {
    auto p = get_test_path("write_null.txt");
    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_force,
           file_attri::normal);

    file::size_type written = f.write(static_cast<const void*>(nullptr), 10);
    EXPECT_EQ(written, 0);
}

TEST_F(FileTest, WriteZeroSize) {
    auto p = get_test_path("write_zero.txt");
    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_force,
           file_attri::normal);

    file::size_type written = f.write(string("data"), 0);
    EXPECT_EQ(written, 0);
}

TEST_F(FileTest, WriteNotOpened) {
    file f;
    file::size_type written = f.write(string("test"), 4);
    EXPECT_EQ(written, 0);
}

TEST_F(FileTest, WriteLargeData) {
    auto p = get_test_path("write_large.txt");
    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_force,
           file_attri::normal);

    string large_data(10000, 'A');
    file::size_type written = f.write(large_data);
    EXPECT_EQ(written, 10000);
    f.close();

    file f2(p);
    EXPECT_EQ(f2.size(), 10000);
}

TEST_F(FileTest, WriteAppendMode) {
    auto p = get_test_path("write_append.txt");
    filesystem::create_and_write(p, "first");

    file f(p, true);
    f.write("second", 6);
    f.close();

    file f2(p);
    EXPECT_EQ(f2.read(), "firstsecond");
}

TEST_F(FileTest, ReadToBuffer) {
    auto p = get_test_path("read_buffer.txt");
    filesystem::create_and_write(p, "buffer test data");

    file f(p);
    char buf[12] = {};
    file::size_type read = f.read(static_cast<void*>(buf), 11);
    EXPECT_EQ(read, 11);
    EXPECT_STREQ(buf, "buffer test");
}

TEST_F(FileTest, ReadToStringWithSize) {
    auto p = get_test_path("read_str_size.txt");
    filesystem::create_and_write(p, "string data here");

    file f(p);
    string out;
    file::size_type read = f.read(out, 6);
    EXPECT_EQ(read, 6);
    EXPECT_EQ(out, "string");
}

#ifdef NEFORCE_PLATFORM_LINUX

TEST_F(FileTest, ReadPseudoFileWithZeroSize) {
    file f(path("/proc/self/status"), false, file_access::read, file_shared::share_read_write,
           file_creation::open_exist);
    ASSERT_TRUE(f.is_opened());
    const string content = f.read();
    EXPECT_FALSE(content.empty());
    EXPECT_NE(content.find("Name:"), string::npos);
}

#endif

TEST_F(FileTest, ReadWholeFile) {
    auto p = get_test_path("read_all.txt");
    filesystem::create_and_write(p, "entire content");

    file f(p);
    string content = f.read();
    EXPECT_EQ(content, "entire content");
}

TEST_F(FileTest, ReadAutoSizedString) {
    auto p = get_test_path("read_auto.txt");
    filesystem::create_and_write(p, "hello");

    file f(p);
    string out;
    file::size_type read = f.read(out);
    string error = f.last_error_code().message();
    EXPECT_EQ(read, 5);
    EXPECT_EQ(out, "hello");
}

TEST_F(FileTest, ReadEmptyFile) {
    auto p = get_test_path("read_empty.txt");
    filesystem::create_and_write(p, "");

    file f(p);
    string content = f.read();
    EXPECT_TRUE(content.empty());
}

TEST_F(FileTest, ReadNotOpened) {
    file f;
    char buf[10];
    file::size_type read = f.read(static_cast<void*>(buf), 10);
    EXPECT_EQ(read, 0);
}

TEST_F(FileTest, ReadBinaryToVoid) {
    auto p = get_test_path("read_bin_void.bin");
    {
        file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_force,
               file_attri::normal);
        byte_t data[] = {0x00, 0x01, 0x02, 0xFF};
        f.write(data, 4);
    }

    file f(p);
    byte_t buf[4] = {};
    file::size_type read = f.read_binary(buf, 4);
    EXPECT_EQ(read, 4);
    EXPECT_EQ(buf[0], 0x00);
    EXPECT_EQ(buf[1], 0x01);
    EXPECT_EQ(buf[2], 0x02);
    EXPECT_EQ(buf[3], 0xFF);
}

TEST_F(FileTest, ReadBinaryToString) {
    auto p = get_test_path("read_bin_str.bin");
    {
        file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_force,
               file_attri::normal);
        const char data[] = {0x41, 0x00, 0x42, 0x00};
        f.write(data, 4);
    }

    file f(p);
    string out;
    file::size_type read = f.read_binary(out, 4);
    EXPECT_EQ(read, 4);
    EXPECT_EQ(out.size(), 4);
    EXPECT_EQ(out[0], 'A');
    EXPECT_EQ(out[1], '\0');
    EXPECT_EQ(out[2], 'B');
}

TEST_F(FileTest, ReadBinaryAutoSized) {
    auto p = get_test_path("read_bin_auto.bin");
    {
        file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_force,
               file_attri::normal);
        f.write("binary", 6);
    }

    file f(p);
    string out;
    file::size_type read = f.read_binary(out);
    EXPECT_EQ(read, 6);
    EXPECT_EQ(out, "binary");
}

TEST_F(FileTest, ReadBinaryWholeFile) {
    auto p = get_test_path("read_bin_all.bin");
    {
        file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_force,
               file_attri::normal);
        byte_t data[] = {0xDE, 0xAD, 0xBE, 0xEF};
        f.write(data, 4);
    }

    file f(p);
    string content = f.read_binary();
    EXPECT_EQ(content.size(), 4);
    EXPECT_EQ(static_cast<byte_t>(content[0]), 0xDE);
    EXPECT_EQ(static_cast<byte_t>(content[1]), 0xAD);
    EXPECT_EQ(static_cast<byte_t>(content[2]), 0xBE);
    EXPECT_EQ(static_cast<byte_t>(content[3]), 0xEF);
}

TEST_F(FileTest, ReadBinaryNotOpened) {
    file f;
    byte_t buf[4];
    file::size_type read = f.read_binary(buf, 4);
    EXPECT_EQ(read, 0);
}

TEST_F(FileTest, ReadLine) {
    auto p = get_test_path("readline.txt");
    filesystem::create_and_write(p, "line1\nline2\nline3");

    file f(p);
    string line;
    EXPECT_TRUE(f.read_line(line));
    EXPECT_EQ(line, "line1");
    EXPECT_TRUE(f.read_line(line));
    EXPECT_EQ(line, "line2");
    EXPECT_TRUE(f.read_line(line));
    EXPECT_EQ(line, "line3");
    EXPECT_FALSE(f.read_line(line));
}

TEST_F(FileTest, ReadLineCRLF) {
    auto p = get_test_path("readline_crlf.txt");
    {
        file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_force,
               file_attri::normal);
        f.write("first\r\nsecond\r\n", 15);
    }

    file f(p);
    string line;
    EXPECT_TRUE(f.read_line(line));
    EXPECT_EQ(line, "first");
    EXPECT_TRUE(f.read_line(line));
    EXPECT_EQ(line, "second");
}

TEST_F(FileTest, ReadLineReturnsString) {
    auto p = get_test_path("readline_return.txt");
    filesystem::create_and_write(p, "single.line");

    file f(p);
    string line = f.read_line();
    EXPECT_EQ(line, "single.line");
}

TEST_F(FileTest, ReadLines) {
    auto p = get_test_path("readlines.txt");
    filesystem::create_and_write(p, "a\nb\nc\n");

    file f(p);
    auto lines = f.read_lines();
    ASSERT_EQ(lines.size(), 3);
    EXPECT_EQ(lines[0], "a");
    EXPECT_EQ(lines[1], "b");
    EXPECT_EQ(lines[2], "c");
}

TEST_F(FileTest, ReadLinesEmptyFile) {
    auto p = get_test_path("readlines_empty.txt");
    filesystem::create_and_write(p, "");

    file f(p);
    auto lines = f.read_lines();
    EXPECT_TRUE(lines.empty());
}

TEST_F(FileTest, ReadChunks) {
    auto p = get_test_path("read_chunks.txt");
    string content(500, 'X');
    content += string(500, 'Y');
    filesystem::create_and_write(p, content);

    file f(p);
    auto chunks = f.read_chunks(100);
    EXPECT_EQ(chunks.size(), 10);
    for (size_t i = 0; i < 5; ++i) {
        EXPECT_EQ(chunks[i], string(100, 'X'));
    }
    for (size_t i = 5; i < 10; ++i) {
        EXPECT_EQ(chunks[i], string(100, 'Y'));
    }
}

TEST_F(FileTest, ReadChunksLargeChunkSize) {
    auto p = get_test_path("read_chunks_large.txt");
    filesystem::create_and_write(p, "small");

    file f(p);
    auto chunks = f.read_chunks(1000);
    ASSERT_EQ(chunks.size(), 1);
    EXPECT_EQ(chunks[0], "small");
}

TEST_F(FileTest, ReadChunksNotOpened) {
    file f;
    auto chunks = f.read_chunks(100);
    EXPECT_TRUE(chunks.empty());
}

TEST_F(FileTest, WriteChunks) {
    auto p = get_test_path("write_chunks.txt");
    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_force,
           file_attri::normal);

    vector<string> chunks = {"chunk1", "chunk2", "chunk3"};
    EXPECT_TRUE(f.write_chunks(chunks));
    f.close();

    file f2(p);
    EXPECT_EQ(f2.read(), "chunk1chunk2chunk3");
}

TEST_F(FileTest, WriteChunksWithEmpty) {
    auto p = get_test_path("write_chunks_empty.txt");
    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_force,
           file_attri::normal);

    vector<string> chunks = {"", "data", ""};
    EXPECT_TRUE(f.write_chunks(chunks));
    f.close();

    file f2(p);
    EXPECT_EQ(f2.read(), "data");
}

TEST_F(FileTest, WriteChunksNotOpened) {
    file f;
    vector<string> chunks = {"test"};
    EXPECT_FALSE(f.write_chunks(chunks));
}

TEST_F(FileTest, ChunksInfo) {
    auto p = get_test_path("chunks_info.txt");
    filesystem::create_and_write(p, string(100, 'A'));

    file f(p);
    auto info = f.chunks_info(30);
    ASSERT_EQ(info.size(), 4);
    EXPECT_EQ(info[0].index, 0);
    EXPECT_EQ(info[0].offset, 0);
    EXPECT_EQ(info[0].size, 30);
    EXPECT_EQ(info[1].index, 1);
    EXPECT_EQ(info[1].offset, 30);
    EXPECT_EQ(info[1].size, 30);
    EXPECT_EQ(info[2].index, 2);
    EXPECT_EQ(info[2].offset, 60);
    EXPECT_EQ(info[2].size, 30);
    EXPECT_EQ(info[3].index, 3);
    EXPECT_EQ(info[3].offset, 90);
    EXPECT_EQ(info[3].size, 10);
}

TEST_F(FileTest, ChunksInfoDefaultChunkSize) {
    auto p = get_test_path("chunks_info_default.txt");
    filesystem::create_and_write(p, string(100, 'B'));

    file f(p);
    auto info = f.chunks_info(0);
    EXPECT_FALSE(info.empty());
}

TEST_F(FileTest, ChunksInfoEmptyFile) {
    auto p = get_test_path("chunks_info_empty.txt");
    filesystem::create_and_write(p, "");

    file f(p);
    auto info = f.chunks_info(100);
    EXPECT_TRUE(info.empty());
}

TEST_F(FileTest, ChunksInfoNotOpened) {
    file f;
    auto info = f.chunks_info(100);
    EXPECT_TRUE(info.empty());
}

TEST_F(FileTest, SeekBegin) {
    auto p = get_test_path("seek_begin.txt");
    filesystem::create_and_write(p, "0123456789");

    file f(p);
    EXPECT_TRUE(f.seek(5, file_pointer::begin));
    string out;
    f.read(out, 5);
    EXPECT_EQ(out, "56789");
}

TEST_F(FileTest, SeekEnd) {
    auto p = get_test_path("seek_end.txt");
    filesystem::create_and_write(p, "0123456789");

    file f(p);
    EXPECT_TRUE(f.seek(-5, file_pointer::end));
    string out;
    f.read(out, 5);
    EXPECT_EQ(out, "56789");
}

TEST_F(FileTest, SeekCurrent) {
    auto p = get_test_path("seek_current.txt");
    filesystem::create_and_write(p, "0123456789");

    file f(p);
    string out;
    f.read(out, 5);
    EXPECT_TRUE(f.seek(2, file_pointer::current));
    f.read(out, 3);
    EXPECT_EQ(out, "789");
}

TEST_F(FileTest, SeekAppendModeAllowsReadPositioning) {
    auto p = get_test_path("seek_append.txt");
    filesystem::create_and_write(p, "data");

    file f(p, true);
    EXPECT_TRUE(f.seek(0, file_pointer::begin));
    string out;
    f.read(out, 4);
    EXPECT_EQ(out, "data");
    EXPECT_TRUE(f.seek(0, file_pointer::end));
    EXPECT_EQ(f.write("-more", 5), 5u);
    EXPECT_TRUE(f.flush());
    EXPECT_EQ(f.size64(), 9u);
    f.close();

    file check(p, false, file_access::read, file_shared::share_read);
    EXPECT_TRUE(check.is_opened());
    EXPECT_EQ(check.read(), "data-more");
}

TEST_F(FileTest, WholeFileReadOnAppendHandle) {
    auto p = get_test_path("append_whole_read.txt");
    filesystem::create_and_write(p, "hello world");

    file f(p, true, file_access::read_write, file_shared::share_read_write, file_creation::open_exist);
    ASSERT_TRUE(f.is_opened());
    EXPECT_EQ(f.read(), "hello world");
    EXPECT_EQ(f.write("!", 1), 1u);
    EXPECT_TRUE(f.flush());
    EXPECT_EQ(f.size64(), 12u);
    f.close();

    file check(p, false, file_access::read, file_shared::share_read);
    EXPECT_TRUE(check.is_opened());
    EXPECT_EQ(check.read(), "hello world!");
}

TEST_F(FileTest, SeekNotOpened) {
    file f;
    EXPECT_FALSE(f.seek(10, file_pointer::begin));
}

TEST_F(FileTest, Tell) {
    auto p = get_test_path("tell_test.txt");
    filesystem::create_and_write(p, "0123456789");

    file f(p);
    EXPECT_EQ(f.tell(), 0);
    string out;
    f.read(out, 5);
    EXPECT_EQ(f.tell(), 5);
}

TEST_F(FileTest, TellNotOpened) {
    file f;
    EXPECT_EQ(f.tell(), -1);
}

TEST_F(FileTest, SystemTell) {
    auto p = get_test_path("system_tell.txt");
    filesystem::create_and_write(p, "0123456789");

    file f(p);
    EXPECT_EQ(f.system_tell(), 0);
    ignore = f.seek(5, file_pointer::begin);
    EXPECT_EQ(f.system_tell(), 5);
}

TEST_F(FileTest, Prefetch) {
    auto p = get_test_path("prefetch.txt");
    filesystem::create_and_write(p, string(10000, 'P'));

    file f(p);
    EXPECT_TRUE(f.prefetch(5000));
}

TEST_F(FileTest, PrefetchZeroHint) {
    auto p = get_test_path("prefetch_zero.txt");
    filesystem::create_and_write(p, "some data");

    file f(p);
    EXPECT_TRUE(f.prefetch(0));
}

TEST_F(FileTest, PrefetchNotOpened) {
    file f;
    EXPECT_FALSE(f.prefetch(100));
}

TEST_F(FileTest, Truncate) {
    auto p = get_test_path("truncate.txt");
    filesystem::create_and_write(p, "0123456789");

    file f(p);
    EXPECT_TRUE(f.truncate(5));
    f.close();

    file f2(p);
    EXPECT_EQ(f2.size(), 5);
}

TEST_F(FileTest, TruncateExtend) {
    auto p = get_test_path("truncate_extend.txt");
    filesystem::create_and_write(p, "01234");

    file f(p);
    EXPECT_TRUE(f.truncate(10));
    f.close();

    file f2(p);
    EXPECT_EQ(f2.size(), 10);
}

TEST_F(FileTest, TruncateNegative) {
    auto p = get_test_path("truncate_neg.txt");
    filesystem::create_and_write(p, "data");

    file f(p);
    EXPECT_FALSE(f.truncate(-1));
}

TEST_F(FileTest, TruncateAppendMode) {
    auto p = get_test_path("truncate_append.txt");
    filesystem::create_and_write(p, "data");

    file f(p, true);
    EXPECT_FALSE(f.truncate(2));
}

TEST_F(FileTest, TruncateNotOpened) {
    file f;
    EXPECT_FALSE(f.truncate(10));
}

TEST_F(FileTest, Size) {
    auto p = get_test_path("size_test.txt");
    filesystem::create_and_write(p, "12345");

    file f(p);
    EXPECT_EQ(f.size(), 5);
}

TEST_F(FileTest, SizeEmptyFile) {
    auto p = get_test_path("size_empty.txt");
    filesystem::create_and_write(p, "");

    file f(p);
    EXPECT_EQ(f.size(), 0);
}

TEST_F(FileTest, SizeNotOpened) {
    file f;
    EXPECT_EQ(f.size(), 0);
}

TEST_F(FileTest, SizeByRef) {
    auto p = get_test_path("size_ref.txt");
    filesystem::create_and_write(p, "1234567890");

    file f(p);
    file::size_type s = 0;
    EXPECT_TRUE(f.size(s));
    EXPECT_EQ(s, 10);
}

TEST_F(FileTest, SizeByRefNotOpened) {
    file f;
    file::size_type s = 42;
    EXPECT_FALSE(f.size(s));
    EXPECT_EQ(s, 0);
}

TEST_F(FileTest, Size64) {
    auto p = get_test_path("size64.txt");
    filesystem::create_and_write(p, "hello world");

    file f(p);
    EXPECT_EQ(f.size64(), 11);
}

TEST_F(FileTest, Size64NotOpened) {
    file f;
    EXPECT_EQ(f.size64(), 0);
}

TEST_F(FileTest, NativeHandle) {
    auto p = get_test_path("native_handle.txt");
    filesystem::create_and_write(p, "test");

    file f(p);
    EXPECT_NE(f.native_handle(), invalid_handle);
}

TEST_F(FileTest, FilePath) {
    auto p = get_test_path("filepath.txt");
    filesystem::create_and_write(p, "data");

    file f(p);
    EXPECT_EQ(f.file_path().str(), p.str());
}

TEST_F(FileTest, IsOpened) {
    auto p = get_test_path("is_opened.txt");
    filesystem::create_and_write(p, "test");

    file f;
    EXPECT_FALSE(f.is_opened());
    f.open(p);
    EXPECT_TRUE(f.is_opened());
    f.close();
    EXPECT_FALSE(f.is_opened());
}

TEST_F(FileTest, IsAppend) {
    auto p = get_test_path("is_append.txt");
    filesystem::create_and_write(p, "data");
    {
        file f1(p);
        EXPECT_TRUE(f1.is_opened());
        EXPECT_FALSE(f1.is_append());
    }
    {
        file f2(p, true);
        EXPECT_TRUE(f2.is_opened());
        EXPECT_TRUE(f2.is_append());
    }
}

TEST_F(FileTest, LastErrorCode) {
    auto p = get_test_path("error_code.txt");

    file f;
    f.open("nonexistent/path/to/file.txt");
    EXPECT_NE(f.last_error_code().value(), 0);
}

TEST_F(FileTest, ClearError) {
    auto p = get_test_path("clear_error.txt");

    file f;
    f.open("nonexistent/path/file.txt");
    f.clear_error();
    EXPECT_EQ(f.last_error_code().value(), 0);
}

TEST_F(FileTest, LineIteratorRangeFor) {
    auto p = get_test_path("line_iterator.txt");
    filesystem::create_and_write(p, "line1\nline2\nline3\n");

    file f(p);
    vector<string> lines;
    for (auto it = f.begin_lines(); it != f.end_lines(); ++it) {
        lines.push_back(*it);
    }
    ASSERT_EQ(lines.size(), 3);
    EXPECT_EQ(lines[0], "line1");
    EXPECT_EQ(lines[1], "line2");
    EXPECT_EQ(lines[2], "line3");
}

TEST_F(FileTest, LineIteratorEquality) {
    auto p = get_test_path("line_iter_eq.txt");
    filesystem::create_and_write(p, "a\nb\n");

    file f(p);
    auto begin = f.begin_lines();
    auto end = f.end_lines();
    EXPECT_NE(begin, end);
    ++begin;
    ++begin;
    EXPECT_EQ(begin, end);
}

TEST_F(FileTest, LineIteratorPostIncrement) {
    auto p = get_test_path("line_iter_post.txt");
    filesystem::create_and_write(p, "first\nsecond\n");

    file f(p);
    auto it = f.begin_lines();
    auto old = it++;
    EXPECT_EQ(*old, "first");
    EXPECT_EQ(*it, "second");
}

TEST_F(FileTest, LineIteratorEmptyFile) {
    auto p = get_test_path("line_iter_empty.txt");
    filesystem::create_and_write(p, "");

    file f(p);
    auto it = f.begin_lines();
    EXPECT_EQ(it, f.end_lines());
}

TEST_F(FileTest, LineIteratorDefaultConstructor) {
    file::line_iterator it;
    EXPECT_EQ(it, file::line_iterator{});
}

TEST_F(FileTest, FlushAfterReadDoesNotTruncateFile) {
    const auto p = get_test_path("flush_after_read.bin");
    const string content(10000, 'a');
    filesystem::create_and_write(p, content);
    {
        file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_exist);
        ASSERT_TRUE(f.is_opened());
        EXPECT_EQ(f.read(1000).size(), 1000u);
        EXPECT_TRUE(f.flush());
        EXPECT_EQ(f.size64(), 10000u);
    }
    file check(p, false, file_access::read, file_shared::share_read);
    EXPECT_EQ(check.size64(), 10000u);
    EXPECT_EQ(check.read(1000).size(), 1000u);
}

TEST_F(FileTest, FlushAfterMidFileWriteDoesNotTruncate) {
    const auto p = get_test_path("flush_mid_write.bin");
    const string content(10000, 'a');
    filesystem::create_and_write(p, content);
    {
        file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_exist);
        ASSERT_TRUE(f.is_opened());
        EXPECT_TRUE(f.seek(4000, file_pointer::begin));
        EXPECT_EQ(f.write("XXXX", 4), 4u);
        EXPECT_TRUE(f.flush());
        EXPECT_EQ(f.size64(), 10000u);
    }
    file check(p, false, file_access::read, file_shared::share_read);
    const string all = check.read();
    EXPECT_EQ(all.size(), 10000u);
    EXPECT_EQ(all.substr(4000, 4), "XXXX");
}

TEST_F(FileTest, ReadThenWriteWithoutSeekWritesAtLogicalPosition) {
    const auto p = get_test_path("interleave_rw.bin");
    filesystem::create_and_write(p, "0123456789");
    {
        file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_exist);
        EXPECT_EQ(f.read(4), "0123");
        EXPECT_EQ(f.write("XY", 2), 2u);
        EXPECT_TRUE(f.flush());
        EXPECT_EQ(f.size64(), 10u);
    }
    file check(p);
    EXPECT_EQ(check.read(), "0123XY6789");
}

TEST_F(FileTest, WriteThenReadWithoutSeekFlushesFirst) {
    const auto p = get_test_path("interleave_wr.bin");
    {
        file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::create_force);
        ASSERT_TRUE(f.is_opened());
        EXPECT_EQ(f.write("hello", 5), 5u);
        EXPECT_EQ(f.tell(), 5);
        EXPECT_EQ(f.read(5), "");
        EXPECT_TRUE(f.seek(0, file_pointer::begin));
        EXPECT_EQ(f.read(5), "hello");
    }
}

TEST_F(FileTest, ReadLineCRLFSplitAcrossBufferBoundary) {
    const auto p = get_test_path("crlf_boundary.bin");
    const string content = string(8191, 'x') + "\r\nrest-of-line\nend";
    filesystem::create_and_write(p, content);

    file f(p);
    vector<string> lines;
    string line;
    while (f.read_line(line)) {
        lines.push_back(line);
    }
    ASSERT_EQ(lines.size(), 3u);
    EXPECT_EQ(lines[0], string(8191, 'x'));
    EXPECT_EQ(lines[1], "rest-of-line");
    EXPECT_EQ(lines[2], "end");
}

TEST_F(FileTest, SparseFileBeyond4GiB) {
    const auto p = get_test_path("sparse_4g.bin");
    constexpr uint64_t big = (uint64_t{1} << 32) + 4096;
    {
        file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::create_force);
        ASSERT_TRUE(f.is_opened());
        EXPECT_EQ(f.write("HEAD", 4), 4u);
        EXPECT_TRUE(f.flush());
        EXPECT_TRUE(f.truncate(static_cast<file::difference_type>(big)));
        EXPECT_EQ(f.size64(), big);
    }
    file f(p, false, file_access::read, file_shared::share_read);
    string head;
    EXPECT_EQ(f.read_binary(head, 4), 4u);
    EXPECT_EQ(head, "HEAD");
    string tail;
    EXPECT_TRUE(f.seek(static_cast<file::difference_type>(big - 4), file_pointer::begin));
    EXPECT_EQ(f.read_binary(tail, 4), 4u);
}

TEST_F(FileTest, WholeReadLargeFileDirectPath) {
    const auto p = get_test_path("direct_read.bin");
    const string content(1u << 20, 'd');
    filesystem::create_and_write(p, content);

    file f(p);
    const string all = f.read();
    EXPECT_EQ(all.size(), content.size());
    EXPECT_EQ(all, content);
}

#ifdef NEFORCE_PLATFORM_WINDOWS

TEST_F(FileTest, SizeBeyond4GiBReportsZero) {
    const auto p = get_test_path("size_4g.bin");
    constexpr uint64_t big = (uint64_t{1} << 32) + 4096;
    {
        file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::create_force);
        ASSERT_TRUE(f.is_opened());
        EXPECT_TRUE(f.truncate(static_cast<file::difference_type>(big)));
        EXPECT_EQ(f.size64(), big);
        EXPECT_EQ(f.size(), 0u);
        file::size_type out = 0;
        EXPECT_FALSE(f.size(out));
    }
}

#else

TEST_F(FileTest, ScanFollowsSymlinkCycleWithoutInfiniteRecursion) {
    const auto a = get_test_path("cycle_a");
    const auto b = get_test_path("cycle_b");
    filesystem::create_directories(a);
    filesystem::create_directories(b);
    filesystem::create_and_write(a / path("f.txt"), "x");
    EXPECT_EQ(::symlink("../cycle_b", (a / path("to_b")).data()), 0);
    EXPECT_EQ(::symlink("../cycle_a", (b / path("to_a")).data()), 0);

    path_tree::scan_options opts;
    opts.follow_symlinks = true;
    const path_tree tree = path_tree::scan(test_dir_, opts);
    EXPECT_GT(tree.size(), 0u);
    EXPECT_LT(tree.size(), 100u);
}

#endif

TEST_F(FileTest, ReadOverloadsNotOpened) {
    file f;
    string out = "keep";
    EXPECT_EQ(f.read(out, 4), 0u);
    EXPECT_EQ(out, "keep");
    EXPECT_EQ(f.read(out), 0u);
    EXPECT_EQ(f.read(), string{});
    EXPECT_TRUE(f.read(4).empty());
    EXPECT_EQ(f.read_binary(out, 4), 0u);
    EXPECT_EQ(out, "keep");
    out = "keep";
    EXPECT_EQ(f.read_binary(out), 0u);
    EXPECT_TRUE(out.empty());
    EXPECT_TRUE(f.read_binary().empty());
    string line = "keep";
    EXPECT_FALSE(f.read_line(line));
    EXPECT_EQ(line, "keep");
    EXPECT_TRUE(f.read_line().empty());
    EXPECT_TRUE(f.read_lines().empty());
    EXPECT_EQ(f.system_tell(), -1);
    const char data[] = "x";
    EXPECT_EQ(f.write(static_cast<const void*>(data), 1), 0u);
    EXPECT_EQ(f.write(string("x")), 0u);
}

TEST_F(FileTest, ReadZeroSizes) {
    const auto p = get_test_path("read_zero_sizes.bin");
    filesystem::create_and_write(p, "abcdef");

    file f(p);
    string out = "keep";
    EXPECT_EQ(f.read(out, 0), 0u);
    EXPECT_EQ(out, "keep");
    char buf[4] = {};
    EXPECT_EQ(f.read(static_cast<void*>(buf), 0), 0u);
    EXPECT_TRUE(f.read(0).empty());
    out = "keep";
    EXPECT_EQ(f.read_binary(out, 0), 0u);
    EXPECT_TRUE(out.empty());
    EXPECT_EQ(f.tell(), 0);
}

TEST_F(FileTest, ReadNullBufferReturnsZero) {
    const auto p = get_test_path("read_null_buffer.bin");
    filesystem::create_and_write(p, "data");

    file f(p);
    EXPECT_EQ(f.read(static_cast<void*>(nullptr), 4), 0u);
}

TEST_F(FileTest, ReadBinaryEmptyFile) {
    const auto p = get_test_path("read_binary_empty.bin");
    filesystem::create_and_write(p, "");

    file f(p);
    string out = "keep";
    EXPECT_EQ(f.read_binary(out), 0u);
    EXPECT_TRUE(out.empty());
    EXPECT_TRUE(f.read_binary().empty());
    EXPECT_EQ(f.read_binary(out, 4), 0u);
    EXPECT_TRUE(out.empty());
}

TEST_F(FileTest, ReadBinaryRequestBeyondEnd) {
    const auto p = get_test_path("read_binary_beyond.bin");
    filesystem::create_and_write(p, "ab");

    file f(p);
    string out;
    EXPECT_EQ(f.read_binary(out, 10), 2u);
    EXPECT_EQ(out, "ab");
}

TEST_F(FileTest, ReadAutoSizedBeyondEndReportsInvalidSeek) {
    const auto p = get_test_path("read_beyond.bin");
    filesystem::create_and_write(p, "abc");

    file f(p);
    ASSERT_TRUE(f.seek(100, file_pointer::begin));
    string out = "keep";
    EXPECT_EQ(f.read(out), 0u);
    EXPECT_EQ(out, "keep");
    EXPECT_EQ(f.last_error_code().value(), static_cast<int>(errc::invalid_seek));
}

TEST_F(FileTest, ReadLinesCRLFAndEmptyLines) {
    const auto p = get_test_path("readlines_crlf.txt");
    filesystem::create_and_write(p, "a\r\n\nb\r\n\r\nc");

    file f(p);
    const auto lines = f.read_lines();
    ASSERT_EQ(lines.size(), 5u);
    EXPECT_EQ(lines[0], "a");
    EXPECT_EQ(lines[1], "");
    EXPECT_EQ(lines[2], "b");
    EXPECT_EQ(lines[3], "");
    EXPECT_EQ(lines[4], "c");
}

TEST_F(FileTest, ReadLineCarriageReturnAtEndOfFile) {
    const auto p = get_test_path("readline_cr_eof.txt");
    filesystem::create_and_write(p, "abc\r");

    file f(p);
    string line;
    EXPECT_TRUE(f.read_line(line));
    EXPECT_EQ(line, "abc");
    EXPECT_FALSE(f.read_line(line));
    EXPECT_TRUE(line.empty());
}

TEST_F(FileTest, ReadLineCarriageReturnWithoutLineFeed) {
    const auto p = get_test_path("readline_cr_only.txt");
    filesystem::create_and_write(p, "a\rb\nc");

    file f(p);
    string line;
    EXPECT_TRUE(f.read_line(line));
    EXPECT_EQ(line, "a");
    EXPECT_TRUE(f.read_line(line));
    EXPECT_EQ(line, "b");
    EXPECT_TRUE(f.read_line(line));
    EXPECT_EQ(line, "c");
    EXPECT_FALSE(f.read_line(line));
}

TEST_F(FileTest, ReadLineStringAtEofReturnsEmpty) {
    const auto p = get_test_path("readline_eof.txt");
    filesystem::create_and_write(p, "only");

    file f(p);
    EXPECT_EQ(f.read_line(), "only");
    EXPECT_EQ(f.read_line(), string{});
}

TEST_F(FileTest, LineIteratorNullFileAndUnopened) {
    file::line_iterator null_iter(static_cast<const file*>(nullptr));
    EXPECT_EQ(null_iter, file::line_iterator{});
    ++null_iter;
    EXPECT_EQ(null_iter, file::line_iterator{});

    file closed;
    auto it = closed.begin_lines();
    ++it;
    EXPECT_EQ(it, closed.end_lines());
}

TEST_F(FileTest, ReadChunksEmptyFile) {
    const auto p = get_test_path("read_chunks_empty.txt");
    filesystem::create_and_write(p, "");

    file f(p);
    EXPECT_TRUE(f.read_chunks(100).empty());
}

TEST_F(FileTest, ReadChunksHugeChunkSizeUsesDirectPath) {
    const auto p = get_test_path("read_chunks_huge.txt");
    filesystem::create_and_write(p, "0123456789");

    file f(p);
    const file::size_type huge = numeric_traits<file::size_type>::max() / 2 + 1;
    const auto chunks = f.read_chunks(huge);
    ASSERT_EQ(chunks.size(), 1u);
    EXPECT_EQ(chunks[0], "0123456789");
    EXPECT_EQ(f.tell(), 0);
}

TEST_F(FileTest, OpenReadAccessWithCreateAddsWriteAccess) {
    const auto p = get_test_path("create_read_access.txt");
    file f;
    EXPECT_TRUE(f.open(p, false, file_access::read, file_shared::share_read_write, file_creation::open_force,
                       file_attri::normal));
    EXPECT_TRUE(f.is_opened());
    EXPECT_TRUE(p.exists());
}

TEST_F(FileTest, OpenCreateWithReadOnlyAttributes) {
    const auto p = get_test_path("attrs_readonly.txt");
    file f;
    EXPECT_TRUE(f.open(p, false, file_access::write, file_shared::share_read_write, file_creation::open_force,
                       file_attri::readonly));
    EXPECT_TRUE(f.is_opened());
    EXPECT_TRUE(p.exists());
}

TEST_F(FileTest, OpenCreateWithOthersAttributes) {
    const auto p = get_test_path("attrs_others.txt");
    file f;
    EXPECT_TRUE(f.open(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_force,
                       file_attri::others));
    EXPECT_TRUE(f.is_opened());
    EXPECT_TRUE(p.exists());
}

TEST_F(FileTest, OpenAppendWithForcedCreateKeepsContent) {
#ifdef NEFORCE_PLATFORM_POSIX
    const auto p = get_test_path("append_force_create.txt");
    filesystem::create_and_write(p, "first");

    file f(p, true, file_access::read_write, file_shared::share_read_write, file_creation::create_force);
    ASSERT_TRUE(f.is_opened());
    EXPECT_EQ(f.write("second", 6), 6u);
    f.close();

    file check(p, false, file_access::read, file_shared::share_read);
    EXPECT_EQ(check.read(), "firstsecond");
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(FileTest, WriteStringSizeGreaterThanData) {
    const auto p = get_test_path("write_size_gt_data.txt");
    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::create_force);
    ASSERT_TRUE(f.is_opened());
    EXPECT_EQ(f.write(string("hi"), 100), 2u);
    f.close();

    file check(p, false, file_access::read, file_shared::share_read);
    EXPECT_EQ(check.read(), "hi");
}

TEST_F(FileTest, WriteLargeDirectPathSucceeds) {
    const auto p = get_test_path("write_large_direct.bin");
    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::create_force);
    ASSERT_TRUE(f.is_opened());
    const string data(40000, 'L');
    EXPECT_EQ(f.write(data), 40000u);
    f.close();

    file check(p, false, file_access::read, file_shared::share_read);
    EXPECT_EQ(check.size64(), 40000u);
    EXPECT_EQ(check.read(), data);
}

TEST_F(FileTest, WriteLargeToReadOnlyFails) {
    const auto p = get_test_path("write_large_ro.bin");
    filesystem::create_and_write(p, "seed");

    file f(p, false, file_access::read, file_shared::share_read_write, file_creation::open_exist);
    ASSERT_TRUE(f.is_opened());
    const string data(40000, 'L');
    EXPECT_EQ(f.write(data), 0u);
    EXPECT_NE(f.last_error_code().value(), 0);
}

TEST_F(FileTest, WriteBufferFlushFailureOnBufferFull) {
    const auto p = get_test_path("write_buffer_full_ro.bin");
    filesystem::create_and_write(p, "seed");

    file f(p, false, file_access::read, file_shared::share_read_write, file_creation::open_exist);
    ASSERT_TRUE(f.is_opened());
    const string data(8192, 'B');
    EXPECT_EQ(f.write(data), 8192u);
    EXPECT_NE(f.last_error_code().value(), 0);
}

TEST_F(FileTest, ReadOnlyFlushFailurePaths) {
    const auto p = get_test_path("read_only_flush.bin");
    filesystem::create_and_write(p, "seed");

    file f(p, false, file_access::read, file_shared::share_read_write, file_creation::open_exist);
    ASSERT_TRUE(f.is_opened());
    EXPECT_EQ(f.write("x", 1), 1u);
    EXPECT_FALSE(f.flush());
    EXPECT_EQ(f.write(string(40000, 'L')), 0u);
    char buf[40000] = {};
    EXPECT_EQ(f.read(static_cast<void*>(buf), 40000), 0u);
    string out = "keep";
    EXPECT_EQ(f.read(out, 4), 0u);
    EXPECT_TRUE(out.empty());
    EXPECT_FALSE(f.seek(0, file_pointer::begin));
    EXPECT_NE(f.last_error_code().value(), 0);
}

TEST_F(FileTest, TruncateFlushesBufferedWriteWithinRange) {
    const auto p = get_test_path("truncate_flush_range.bin");
    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::create_force);
    ASSERT_TRUE(f.is_opened());
    EXPECT_EQ(f.write("0123456789", 10), 10u);
    EXPECT_TRUE(f.truncate(15));
    EXPECT_EQ(f.size64(), 15u);
}

TEST_F(FileTest, TruncateDropsBufferedWriteBeforeCurrentPosition) {
    const auto p = get_test_path("truncate_drop_buffer.bin");
    filesystem::create_and_write(p, "0123456789");

    file f(p);
    ASSERT_TRUE(f.seek(5, file_pointer::begin));
    EXPECT_EQ(f.write("ABCDE", 5), 5u);
    EXPECT_TRUE(f.truncate(7));
    EXPECT_EQ(f.size64(), 7u);
}

TEST_F(FileTest, TruncateExtendsBeyondBufferedWrite) {
    const auto p = get_test_path("truncate_extend_buffer.bin");
    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::create_force);
    ASSERT_TRUE(f.is_opened());
    EXPECT_EQ(f.write("hello", 5), 5u);
    EXPECT_TRUE(f.truncate(20));
    EXPECT_EQ(f.size64(), 20u);
}

TEST_F(FileTest, TruncateReportsUnflushableBuffer) {
    const auto p = get_test_path("truncate_unflushable.bin");
    filesystem::create_and_write(p, "0123456789");

    file f(p, false, file_access::read, file_shared::share_read_write, file_creation::open_exist);
    ASSERT_TRUE(f.is_opened());
    EXPECT_EQ(f.write("x", 1), 1u);
    EXPECT_FALSE(f.truncate(1));
}

TEST_F(FileTest, TruncateShrinksBelowCurrentPosition) {
    const auto p = get_test_path("truncate_shrink.bin");
    filesystem::create_and_write(p, string(20, 'a'));

    file f(p);
    ASSERT_TRUE(f.seek(15, file_pointer::begin));
    EXPECT_TRUE(f.truncate(5));
    EXPECT_EQ(f.size64(), 5u);
    EXPECT_EQ(f.tell(), 5);
}

TEST_F(FileTest, TruncateReadOnlyFails) {
    const auto p = get_test_path("truncate_ro.bin");
    filesystem::create_and_write(p, "data");

    file f(p, false, file_access::read, file_shared::share_read_write, file_creation::open_exist);
    ASSERT_TRUE(f.is_opened());
    EXPECT_FALSE(f.truncate(2));
    EXPECT_NE(f.last_error_code().value(), 0);
}

TEST_F(FileTest, SeekInvalidMethod) {
    const auto p = get_test_path("seek_invalid_method.bin");
    filesystem::create_and_write(p, "abc");

    file f(p);
    EXPECT_FALSE(f.seek(0, static_cast<file_pointer>(99)));
    EXPECT_EQ(f.last_error_code().value(), static_cast<int>(errc::invalid_argument));
}

TEST_F(FileTest, SeekNegativePosition) {
    const auto p = get_test_path("seek_negative.bin");
    filesystem::create_and_write(p, "abc");

    file f(p);
    EXPECT_FALSE(f.seek(-1, file_pointer::begin));
    EXPECT_EQ(f.last_error_code().value(), static_cast<int>(errc::invalid_seek));
}

TEST_F(FileTest, PrefetchCachedDataReturnsTrue) {
    const auto p = get_test_path("prefetch_cached.bin");
    filesystem::create_and_write(p, string(10000, 'p'));

    file f(p);
    EXPECT_TRUE(f.prefetch(64));
    EXPECT_TRUE(f.prefetch(64));
}

TEST_F(FileTest, PrefetchSmallHint) {
    const auto p = get_test_path("prefetch_small.bin");
    filesystem::create_and_write(p, "some data");

    file f(p);
    EXPECT_TRUE(f.prefetch(64));
}

TEST_F(FileTest, PrefetchHugeHintReportsAdviceError) {
#ifdef NEFORCE_PLATFORM_LINUX
    const auto p = get_test_path("prefetch_huge.bin");
    filesystem::create_and_write(p, "some data");

    file f(p);
    EXPECT_TRUE(f.prefetch(numeric_traits<file::size_type>::max()));
    EXPECT_NE(f.last_error_code().value(), 0);
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST_F(FileTest, ReadLargeWithBufferedDataUsesBufferedPath) {
    const auto p = get_test_path("read_large_buffered.bin");
    filesystem::create_and_write(p, string(50000, 'a'));

    file f(p);
    string head;
    EXPECT_EQ(f.read(head, 10), 10u);
    EXPECT_EQ(head, string(10, 'a'));
    char buf[40000] = {};
    EXPECT_EQ(f.read(static_cast<void*>(buf), 40000), 40000u);
    EXPECT_EQ(buf[0], 'a');
    EXPECT_EQ(buf[39999], 'a');
}

TEST_F(FileTest, DirectReadFlushesBufferedWrite) {
    const auto p = get_test_path("direct_read_flush_write.bin");
    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::create_force);
    ASSERT_TRUE(f.is_opened());
    EXPECT_EQ(f.write("abc", 3), 3u);
    char buf[40000] = {};
    EXPECT_EQ(f.read(static_cast<void*>(buf), 40000), 0u);
    EXPECT_EQ(f.size64(), 3u);
}

TEST_F(FileTest, SeekFlushesBufferedWrite) {
    const auto p = get_test_path("seek_flush_write.bin");
    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::create_force);
    ASSERT_TRUE(f.is_opened());
    EXPECT_EQ(f.write("abc", 3), 3u);
    EXPECT_TRUE(f.seek(0, file_pointer::begin));
    string out;
    EXPECT_EQ(f.read(out, 3), 3u);
    EXPECT_EQ(out, "abc");
}

TEST_F(FileTest, ReadDirectoryPathsReportFailure) {
#ifdef NEFORCE_PLATFORM_POSIX
    const auto dir = test_dir_ / path("read_dir");
    filesystem::create_directories(dir);
    file f(dir, false, file_access::read, file_shared::share_read_write, file_creation::open_exist);
    ASSERT_TRUE(f.is_opened());
    if (f.size64() == 0) {
        GTEST_SKIP();
    }

    char buf[16] = {};
    EXPECT_EQ(f.read(static_cast<void*>(buf), 16), 0u);
    string out;
    EXPECT_EQ(f.read(out, 40000), 0u);
    EXPECT_NE(f.last_error_code().value(), 0);
    EXPECT_TRUE(out.empty());
    EXPECT_TRUE(f.read().empty());
    EXPECT_TRUE(f.read_binary().empty());
    out = "keep";
    EXPECT_EQ(f.read_binary(out), 0u);
    EXPECT_TRUE(out.empty());
    EXPECT_EQ(f.read_binary(out, 8), 0u);
    EXPECT_TRUE(out.empty());
    out = "keep";
    EXPECT_EQ(f.read(out), 0u);
    EXPECT_TRUE(out.empty());
    string line;
    EXPECT_FALSE(f.read_line(line));
    const file::size_type huge = numeric_traits<file::size_type>::max() / 2 + 1;
    EXPECT_TRUE(f.read_chunks(huge).empty());
    EXPECT_FALSE(f.truncate(0));
    EXPECT_NE(f.last_error_code().value(), 0);
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(FileTest, ReadSysfsShorterThanReportedSize) {
#ifdef NEFORCE_PLATFORM_LINUX
    const path candidates[] = {path("/sys/kernel/uevent_seqnum"), path("/sys/devices/system/cpu/online"),
                               path("/sys/kernel/mm/transparent_hugepage/enabled")};
    bool verified = false;
    for (const auto& candidate: candidates) {
        if (!candidate.exists()) {
            continue;
        }
        file f(candidate, false, file_access::read, file_shared::share_read_write, file_creation::open_exist);
        if (!f.is_opened()) {
            continue;
        }
        const uint64_t declared = f.size64();
        if (declared == 0) {
            continue;
        }
        const string content = f.read();
        if (content.empty() || content.size() >= declared) {
            continue;
        }
        EXPECT_TRUE(f.seek(0, file_pointer::begin));
        string out;
        EXPECT_EQ(f.read(out), content.size());
        EXPECT_EQ(out, content);
        EXPECT_TRUE(f.seek(0, file_pointer::begin));
        string bin;
        EXPECT_EQ(f.read_binary(bin), content.size());
        EXPECT_EQ(bin, content);
        EXPECT_TRUE(f.seek(0, file_pointer::begin));
        EXPECT_EQ(f.read_binary(), content);
        EXPECT_TRUE(f.seek(0, file_pointer::begin));
        string limited;
        EXPECT_EQ(f.read_binary(limited, declared), content.size());
        EXPECT_EQ(limited, content);
        const file::size_type huge = numeric_traits<file::size_type>::max() / 2 + 1;
        const auto chunks = f.read_chunks(huge);
        ASSERT_EQ(chunks.size(), 1u);
        EXPECT_EQ(chunks[0], content);
        verified = true;
        break;
    }
    if (!verified) {
        GTEST_SKIP();
    }
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST_F(FileTest, WriteChunksAppend) {
    const auto p = get_test_path("write_chunks_append.txt");
    filesystem::create_and_write(p, "abc");

    file f(p, true);
    vector<string> chunks;
    chunks.push_back("def");
    chunks.push_back("ghi");
    EXPECT_TRUE(f.write_chunks(chunks));
    f.close();

    file check(p, false, file_access::read, file_shared::share_read);
    EXPECT_EQ(check.read(), "abcdefghi");
}

TEST_F(FileTest, WriteChunksLargeChunk) {
    const auto p = get_test_path("write_chunks_large.bin");
    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::create_force);
    ASSERT_TRUE(f.is_opened());
    const string big(40000, 'q');
    vector<string> chunks;
    chunks.push_back(big);
    EXPECT_TRUE(f.write_chunks(chunks));
    f.close();

    file check(p, false, file_access::read, file_shared::share_read);
    EXPECT_EQ(check.size64(), 40000u);
    EXPECT_EQ(check.read(), big);
}

TEST_F(FileTest, WriteChunksFlushDirtyBeforeWriteFails) {
    const auto p = get_test_path("write_chunks_dirty_ro.bin");
    filesystem::create_and_write(p, "seed");

    file f(p, false, file_access::read, file_shared::share_read_write, file_creation::open_exist);
    ASSERT_TRUE(f.is_opened());
    EXPECT_EQ(f.write("x", 1), 1u);
    vector<string> chunks;
    chunks.push_back("ab");
    EXPECT_FALSE(f.write_chunks(chunks));
}

TEST_F(FileTest, WriteChunksFlushFailsBetweenChunks) {
    const auto p = get_test_path("write_chunks_between_ro.bin");
    filesystem::create_and_write(p, "seed");

    file f(p, false, file_access::read, file_shared::share_read_write, file_creation::open_exist);
    ASSERT_TRUE(f.is_opened());
    vector<string> chunks;
    chunks.push_back("ab");
    chunks.push_back(string(40000, 'z'));
    EXPECT_FALSE(f.write_chunks(chunks));
}

TEST_F(FileTest, WriteChunksZeroWriteFromFullBuffer) {
    const auto p = get_test_path("write_chunks_full_ro.bin");
    filesystem::create_and_write(p, "seed");

    file f(p, false, file_access::read, file_shared::share_read_write, file_creation::open_exist);
    ASSERT_TRUE(f.is_opened());
    vector<string> chunks;
    chunks.push_back(string(8192, 'z'));
    chunks.push_back("x");
    EXPECT_FALSE(f.write_chunks(chunks));
}

TEST_F(FileTest, WriteChunksReadOnlyFails) {
    const auto p = get_test_path("write_chunks_ro.bin");
    filesystem::create_and_write(p, "seed");

    file f(p, false, file_access::read, file_shared::share_read_write, file_creation::open_exist);
    ASSERT_TRUE(f.is_opened());
    vector<string> chunks;
    chunks.push_back("ab");
    EXPECT_FALSE(f.write_chunks(chunks));
}

TEST_F(FileTest, WriteChunksDirectWriteFails) {
    const auto p = get_test_path("write_chunks_direct_ro.bin");
    filesystem::create_and_write(p, "seed");

    file f(p, false, file_access::read, file_shared::share_read_write, file_creation::open_exist);
    ASSERT_TRUE(f.is_opened());
    vector<string> chunks;
    chunks.push_back(string(40000, 'z'));
    EXPECT_FALSE(f.write_chunks(chunks));
}

TEST_F(FileTest, FifoOperationsReportSeekableErrors) {
#ifdef NEFORCE_PLATFORM_LINUX
    const auto fifo = get_test_path("ops_fifo");
    ASSERT_EQ(::mkfifo(fifo.data(), 0600), 0);
    file f;
    ASSERT_TRUE(f.open(fifo, false, file_access::read_write, file_shared::share_read_write, file_creation::open_exist));
    EXPECT_EQ(f.tell(), -1);
    EXPECT_EQ(f.last_error_code().value(), static_cast<int>(errc::invalid_seek));
    EXPECT_EQ(f.system_tell(), -1);
    EXPECT_FALSE(f.seek(0, file_pointer::begin));
    EXPECT_FALSE(f.truncate(0));
    string out = "keep";
    EXPECT_EQ(f.read(out), 0u);
    EXPECT_EQ(out, "keep");
    EXPECT_TRUE(f.read().empty());
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST_F(FileTest, WriteAfterBufferedReadOnFifoFails) {
#ifdef NEFORCE_PLATFORM_LINUX
    const auto fifo = get_test_path("rw_fifo");
    ASSERT_EQ(::mkfifo(fifo.data(), 0600), 0);
    file f;
    ASSERT_TRUE(f.open(fifo, false, file_access::read_write, file_shared::share_read_write, file_creation::open_exist));
    ASSERT_EQ(static_cast<long>(::write(f.native_handle(), "hello", 5)), 5L);
    string head;
    EXPECT_EQ(f.read(head, 2), 2u);
    EXPECT_EQ(head, "he");
    EXPECT_EQ(f.write("x", 1), 0u);
    EXPECT_EQ(f.last_error_code().value(), static_cast<int>(errc::invalid_seek));
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST_F(FileTest, PrefetchOnFifoSkipsAdvice) {
#ifdef NEFORCE_PLATFORM_LINUX
    const auto fifo = get_test_path("prefetch_fifo");
    ASSERT_EQ(::mkfifo(fifo.data(), 0600), 0);
    file f;
    ASSERT_TRUE(f.open(fifo, false, file_access::read_write, file_shared::share_read_write, file_creation::open_exist));
    ASSERT_EQ(static_cast<long>(::write(f.native_handle(), "abcd", 4)), 4L);
    EXPECT_TRUE(f.prefetch(16));
    EXPECT_TRUE(f.prefetch(16));
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST_F(FileTest, WriteChunksFifoPositionUnavailable) {
#ifdef NEFORCE_PLATFORM_LINUX
    const auto fifo = get_test_path("write_chunks_fifo");
    ASSERT_EQ(::mkfifo(fifo.data(), 0600), 0);
    file f;
    ASSERT_TRUE(f.open(fifo, false, file_access::read_write, file_shared::share_read_write, file_creation::open_exist));
    vector<string> chunks;
    chunks.push_back("ab");
    EXPECT_FALSE(f.write_chunks(chunks));
    EXPECT_EQ(f.last_error_code().value(), static_cast<int>(errc::invalid_seek));
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST_F(FileTest, OpenAppendOnFifoFails) {
#ifdef NEFORCE_PLATFORM_LINUX
    const auto fifo = get_test_path("append_fifo");
    ASSERT_EQ(::mkfifo(fifo.data(), 0600), 0);
    file f;
    EXPECT_FALSE(f.open(fifo, true, file_access::read_write, file_shared::share_read_write, file_creation::open_exist));
    EXPECT_NE(f.last_error_code().value(), 0);
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST_F(FileTest, WriteChunksAppendFifoSeekFails) {
#ifdef NEFORCE_PLATFORM_LINUX
    const auto fifo = get_test_path("append_chunks_fifo");
    ASSERT_EQ(::mkfifo(fifo.data(), 0600), 0);
    file f;
    ASSERT_FALSE(f.open(fifo, true, file_access::read_write, file_shared::share_read_write, file_creation::open_exist));
    vector<string> chunks;
    chunks.push_back("ab");
    EXPECT_FALSE(f.write_chunks(chunks));
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST_F(FileTest, ReadMemoryPseudoFileStreamsFullChunks) {
#ifdef NEFORCE_PLATFORM_LINUX
    constexpr size_t chunk = 65536;
    void* region = ::mmap(nullptr, chunk * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    ASSERT_NE(region, MAP_FAILED);
    byte_t* bytes = static_cast<byte_t*>(region);
    for (size_t i = 0; i < chunk; ++i) {
        bytes[i] = static_cast<byte_t>('z');
    }
    ASSERT_EQ(::munmap(bytes + chunk, chunk), 0);

    file f(path("/proc/self/mem"), false, file_access::read, file_shared::share_read_write, file_creation::open_exist);
    if (!f.is_opened()) {
        ::munmap(bytes, chunk);
        GTEST_SKIP();
    }
    const auto address = reinterpret_cast<file::difference_type>(bytes);
    if (!f.seek(address, file_pointer::begin)) {
        ::munmap(bytes, chunk);
        GTEST_SKIP();
    }
    char probe = 0;
    if (f.read(static_cast<void*>(&probe), 1) != 1 || probe != 'z') {
        ::munmap(bytes, chunk);
        GTEST_SKIP();
    }
    ASSERT_TRUE(f.seek(address, file_pointer::begin));
    const string content = f.read();
    ::munmap(bytes, chunk);
    ASSERT_GE(content.size(), chunk);
    EXPECT_EQ(content.substr(0, chunk), string(chunk, 'z'));
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST_F(FileTest, WriteChunksRestoresPositionAtStart) {
    const auto p = get_test_path("write_chunks_position.bin");
    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_force,
           file_attri::normal);
    ASSERT_TRUE(f.is_opened());
    ASSERT_EQ(f.tell(), 0);

    vector<string> chunks;
    chunks.push_back("abc");
    ASSERT_TRUE(f.write_chunks(chunks));
    EXPECT_EQ(f.tell(), 0);

    string out;
    ASSERT_EQ(f.read(out), 3u);
    EXPECT_EQ(out, "abc");
}

TEST_F(FileTest, BufferTierBoundaryAtHundredKeepsDefaultSize) {
    const auto p = get_test_path("buffer_tier_hundred.bin");
    constexpr file::size_type boundary = file::buffer_size * 100;
    {
        file setup(p, false, file_access::read_write, file_shared::share_read_write, file_creation::create_force);
        ASSERT_TRUE(setup.is_opened());
        ASSERT_TRUE(setup.truncate(static_cast<file::difference_type>(boundary)));
    }

    file reader(p);
    ASSERT_TRUE(reader.is_opened());
    string head;
    ASSERT_EQ(reader.read(head, 100), 100u);

    constexpr file::size_type changed_offset = 20000;
    {
        file writer(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_exist);
        ASSERT_TRUE(writer.is_opened());
        ASSERT_TRUE(writer.seek(static_cast<file::difference_type>(changed_offset), file_pointer::begin));
        ASSERT_EQ(writer.write("Z", 1), 1u);
        ASSERT_TRUE(writer.flush());
    }

    string middle;
    ASSERT_EQ(reader.read(middle, changed_offset - 100), changed_offset - 100);
    char probe = 0;
    ASSERT_EQ(reader.read(static_cast<void*>(&probe), 1), 1u);
    EXPECT_EQ(probe, 'Z');
}

TEST_F(FileTest, BufferTierBoundaryAtThousandQuadruplesBuffer) {
    const auto p = get_test_path("buffer_tier_thousand.bin");
    constexpr file::size_type boundary = file::buffer_size * 1000;
    {
        file setup(p, false, file_access::read_write, file_shared::share_read_write, file_creation::create_force);
        ASSERT_TRUE(setup.is_opened());
        ASSERT_TRUE(setup.truncate(static_cast<file::difference_type>(boundary)));
    }

    file reader(p);
    ASSERT_TRUE(reader.is_opened());
    string head;
    ASSERT_EQ(reader.read(head, 100), 100u);

    constexpr file::size_type changed_offset = 40000;
    {
        file writer(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_exist);
        ASSERT_TRUE(writer.is_opened());
        ASSERT_TRUE(writer.seek(static_cast<file::difference_type>(changed_offset), file_pointer::begin));
        ASSERT_EQ(writer.write("Z", 1), 1u);
        ASSERT_TRUE(writer.flush());
    }

    string middle;
    ASSERT_EQ(reader.read(middle, changed_offset - 100), changed_offset - 100);
    char probe = 0;
    ASSERT_EQ(reader.read(static_cast<void*>(&probe), 1), 1u);
    EXPECT_EQ(probe, 'Z');
}

TEST_F(FileTest, PrefetchHalfMaxHintDoesNotReportAdviceError) {
#ifdef NEFORCE_PLATFORM_LINUX
    const auto p = get_test_path("prefetch_half_max.bin");
    filesystem::create_and_write(p, "some data");

    file f(p);
    EXPECT_TRUE(f.prefetch(numeric_traits<file::size_type>::max() / 2));
    EXPECT_EQ(f.last_error_code().value(), 0);
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST_F(FileTest, PrefetchEmptyFileReturnsFalse) {
    const auto p = get_test_path("prefetch_empty.bin");
    filesystem::create_and_write(p, string{});

    file f(p);
    EXPECT_FALSE(f.prefetch());
}

TEST_F(FileTest, WriteAfterPrefetchSeeksToLogicalZero) {
    const auto p = get_test_path("write_after_prefetch.bin");
    filesystem::create_and_write(p, "abcdefghij");

    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_exist);
    ASSERT_TRUE(f.prefetch());
    ASSERT_EQ(f.tell(), 0);
    ASSERT_EQ(f.write("Z", 1), 1u);
    ASSERT_TRUE(f.flush());

    file reader(p);
    EXPECT_EQ(reader.read(), "Zbcdefghij");
}

TEST_F(FileTest, WriteAtDirectThresholdBuffersTail) {
    const auto p = get_test_path("write_threshold.bin");
    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::create_force);
    ASSERT_TRUE(f.is_opened());
    ASSERT_EQ(f.write("ab", 2), 2u);

    const string payload(file::buffer_size * 4, 'z');
    ASSERT_EQ(f.write(payload.data(), payload.size()), payload.size());
    EXPECT_EQ(filesystem::size(p), static_cast<uint64_t>(file::buffer_size * 4));
}

TEST_F(FileTest, TruncateToZeroSucceeds) {
    const auto p = get_test_path("truncate_zero.bin");
    filesystem::create_and_write(p, "content");

    file f(p, false, file_access::read_write, file_shared::share_read_write, file_creation::open_exist);
    ASSERT_TRUE(f.is_opened());
    EXPECT_TRUE(f.truncate(0));
    EXPECT_EQ(f.size64(), 0u);
    EXPECT_EQ(f.tell(), 0);
}

TEST_F(FileTest, StreamingReadStopsAtLimitAndFullChunk) {
#ifdef NEFORCE_PLATFORM_LINUX
    file f(path("/dev/zero"), false, file_access::read, file_shared::share_read_write, file_creation::open_exist);
    if (!f.is_opened()) {
        GTEST_SKIP();
        return;
    }
    constexpr size_t stream_limit = static_cast<size_t>(64UL) * 1024UL * 1024UL;
    const string content = f.read();
    EXPECT_EQ(content.size(), stream_limit);
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}
