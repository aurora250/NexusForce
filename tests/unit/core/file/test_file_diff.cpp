#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/system/process.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class FileDiffTest : public ::testing::Test {
protected:
    void SetUp() override {
        test_dir_ = path::temp_directory_path() / path("neforce_filediff_test_" + to_string(process::current_id()));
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

    void create_file(const path& p, const string& content) { filesystem::create_and_write(p, content); }

    path test_dir_;
};

TEST_F(FileDiffTest, CompareBinaryIdentical) {
    auto f1 = get_path("binary_a.bin");
    auto f2 = get_path("binary_b.bin");

    byte_t data[] = {0x00, 0x01, 0x02, 0xFF, 0xAA, 0x55};
    {
        file w1(f1, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w1.write(data, sizeof(data));
    }
    {
        file w2(f2, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w2.write(data, sizeof(data));
    }

    EXPECT_TRUE(file_diff::compare_binary(f1, f2));
    EXPECT_TRUE(file_diff::compare(f1, f2, true));
}

TEST_F(FileDiffTest, CompareBinaryDifferentContent) {
    auto f1 = get_path("diff_a.bin");
    auto f2 = get_path("diff_b.bin");

    byte_t data1[] = {0x00, 0x01, 0x02};
    byte_t data2[] = {0x00, 0x01, 0xFF};

    {
        file w1(f1, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w1.write(data1, sizeof(data1));
    }
    {
        file w2(f2, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w2.write(data2, sizeof(data2));
    }

    EXPECT_FALSE(file_diff::compare_binary(f1, f2));
}

TEST_F(FileDiffTest, CompareBinaryDifferentSize) {
    auto f1 = get_path("size_a.bin");
    auto f2 = get_path("size_b.bin");

    {
        file w1(f1, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w1.write("short", 5);
    }
    {
        file w2(f2, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w2.write("longer", 6);
    }

    EXPECT_FALSE(file_diff::compare_binary(f1, f2));
}

TEST_F(FileDiffTest, CompareBinaryEmptyFiles) {
    auto f1 = get_path("empty_a.bin");
    auto f2 = get_path("empty_b.bin");

    create_file(f1, "");
    create_file(f2, "");

    EXPECT_TRUE(file_diff::compare_binary(f1, f2));
}

TEST_F(FileDiffTest, CompareBinaryNonExistentFile) {
    auto f1 = get_path("exists.bin");
    auto f2 = get_path("no_such.bin");

    create_file(f1, "data");

    EXPECT_FALSE(file_diff::compare_binary(f1, f2));
    EXPECT_FALSE(file_diff::compare_binary(f2, f1));
}

TEST_F(FileDiffTest, CompareBinaryLargeFile) {
    auto f1 = get_path("large_a.bin");
    auto f2 = get_path("large_b.bin");

    string large_content(20000, 'X');
    large_content[19999] = 'Y';

    {
        file w1(f1, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w1.write(large_content);
    }
    {
        file w2(f2, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w2.write(large_content);
    }

    EXPECT_TRUE(file_diff::compare_binary(f1, f2));

    string different_content(20000, 'X');
    different_content[10000] = 'Z';
    {
        file w3(f2, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w3.write(different_content);
    }

    EXPECT_FALSE(file_diff::compare_binary(f1, f2));
}

TEST_F(FileDiffTest, CompareTextIdentical) {
    auto f1 = get_path("text_a.txt");
    auto f2 = get_path("text_b.txt");

    create_file(f1, "hello\nworld\n");
    create_file(f2, "hello\nworld\n");

    EXPECT_TRUE(file_diff::compare_text(f1, f2));
    EXPECT_TRUE(file_diff::compare(f1, f2, false));
}

TEST_F(FileDiffTest, CompareTextDifferent) {
    auto f1 = get_path("text_diff_a.txt");
    auto f2 = get_path("text_diff_b.txt");

    create_file(f1, "hello\nworld\n");
    create_file(f2, "hello\nthere\n");

    EXPECT_FALSE(file_diff::compare_text(f1, f2));
}

TEST_F(FileDiffTest, CompareTextDifferentLineCount) {
    auto f1 = get_path("text_lines_a.txt");
    auto f2 = get_path("text_lines_b.txt");

    create_file(f1, "line1\nline2\n");
    create_file(f2, "line1\nline2\nline3\n");

    EXPECT_FALSE(file_diff::compare_text(f1, f2));
}

TEST_F(FileDiffTest, CompareTextIgnoreCase) {
    auto f1 = get_path("case_a.txt");
    auto f2 = get_path("case_b.txt");

    create_file(f1, "Hello\nWorld\n");
    create_file(f2, "hello\nworld\n");

    EXPECT_FALSE(file_diff::compare_text(f1, f2, false, false));
    EXPECT_TRUE(file_diff::compare_text(f1, f2, true, false));
}

TEST_F(FileDiffTest, CompareTextIgnoreWhitespace) {
    auto f1 = get_path("ws_a.txt");
    auto f2 = get_path("ws_b.txt");

    create_file(f1, "hello  world\n  test  \n");
    create_file(f2, "hello world\ntest\n");

    EXPECT_FALSE(file_diff::compare_text(f1, f2, false, false));
    EXPECT_TRUE(file_diff::compare_text(f1, f2, false, true));
}

TEST_F(FileDiffTest, CompareTextIgnoreWhitespaceTabsAndSpaces) {
    auto f1 = get_path("ws_tabs_a.txt");
    auto f2 = get_path("ws_tabs_b.txt");

    create_file(f1, "hello\t\tworld\n");
    create_file(f2, "hello world\n");

    EXPECT_TRUE(file_diff::compare_text(f1, f2, false, true));
}

TEST_F(FileDiffTest, CompareTextIgnoreCaseAndWhitespace) {
    auto f1 = get_path("case_ws_a.txt");
    auto f2 = get_path("case_ws_b.txt");

    create_file(f1, "  HELLO  WORLD  \n");
    create_file(f2, "hello world\n");

    EXPECT_TRUE(file_diff::compare_text(f1, f2, true, true));
}

TEST_F(FileDiffTest, CompareTextIgnoreWhitespaceMultipleSpaces) {
    auto f1 = get_path("multi_ws_a.txt");
    auto f2 = get_path("multi_ws_b.txt");

    create_file(f1, "a   b    c\n");
    create_file(f2, "a b c\n");

    EXPECT_TRUE(file_diff::compare_text(f1, f2, false, true));
}

TEST_F(FileDiffTest, CompareTextCRLFvsLF) {
    auto f1 = get_path("crlf.txt");
    auto f2 = get_path("lf.txt");

    {
        file w1(f1, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w1.write("line1\r\nline2\r\n", 14);
    }
    create_file(f2, "line1\nline2\n");

    EXPECT_TRUE(file_diff::compare_text(f1, f2, false, false));
}

TEST_F(FileDiffTest, CompareTextEmptyFiles) {
    auto f1 = get_path("empty_text_a.txt");
    auto f2 = get_path("empty_text_b.txt");

    create_file(f1, "");
    create_file(f2, "");

    EXPECT_TRUE(file_diff::compare_text(f1, f2));
}

TEST_F(FileDiffTest, CompareTextOneEmpty) {
    auto f1 = get_path("empty_one_a.txt");
    auto f2 = get_path("empty_one_b.txt");

    create_file(f1, "");
    create_file(f2, "not empty\n");

    EXPECT_FALSE(file_diff::compare_text(f1, f2));
}

TEST_F(FileDiffTest, CompareTextNonExistentFile) {
    auto f1 = get_path("text_exists.txt");
    auto f2 = get_path("text_no_such.txt");

    create_file(f1, "data\n");

    EXPECT_FALSE(file_diff::compare_text(f1, f2));
    EXPECT_FALSE(file_diff::compare_text(f2, f1));
}

TEST_F(FileDiffTest, CompareDefaultBinary) {
    auto f1 = get_path("default_a.bin");
    auto f2 = get_path("default_b.bin");

    create_file(f1, "same");
    create_file(f2, "same");

    EXPECT_TRUE(file_diff::compare(f1, f2));
}

TEST_F(FileDiffTest, CompareDefaultText) {
    auto f1 = get_path("default_text_a.txt");
    auto f2 = get_path("default_text_b.txt");

    create_file(f1, "different");
    create_file(f2, "DIFFERENT");

    EXPECT_FALSE(file_diff::compare(f1, f2, false));
}

TEST_F(FileDiffTest, BinaryDiffIdentical) {
    auto f1 = get_path("bdiff_a.bin");
    auto f2 = get_path("bdiff_b.bin");

    byte_t data[] = {0x41, 0x42, 0x43};
    {
        file w1(f1, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w1.write(data, sizeof(data));
    }
    {
        file w2(f2, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w2.write(data, sizeof(data));
    }

    auto diffs = file_diff::binary_diff(f1, f2);
    EXPECT_TRUE(diffs.empty());
}

TEST_F(FileDiffTest, BinaryDiffDifferentContent) {
    auto f1 = get_path("bdiff_content_a.bin");
    auto f2 = get_path("bdiff_content_b.bin");

    byte_t data1[] = {0x00, 0x01, 0x02, 0x03};
    byte_t data2[] = {0x00, 0xFF, 0x02, 0xFE};

    {
        file w1(f1, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w1.write(data1, sizeof(data1));
    }
    {
        file w2(f2, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w2.write(data2, sizeof(data2));
    }

    auto diffs = file_diff::binary_diff(f1, f2);
    ASSERT_EQ(diffs.size(), 2);

    EXPECT_EQ(diffs[0].offset, 1);
    EXPECT_EQ(diffs[0].byte1, 0x01);
    EXPECT_EQ(diffs[0].byte2, 0xFF);
    EXPECT_FALSE(diffs[0].is_size_diff);

    EXPECT_EQ(diffs[1].offset, 3);
    EXPECT_EQ(diffs[1].byte1, 0x03);
    EXPECT_EQ(diffs[1].byte2, 0xFE);
    EXPECT_FALSE(diffs[1].is_size_diff);
}

TEST_F(FileDiffTest, BinaryDiffSizeDifference) {
    auto f1 = get_path("bdiff_size_a.bin");
    auto f2 = get_path("bdiff_size_b.bin");

    {
        file w1(f1, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w1.write("abcdef", 6);
    }
    {
        file w2(f2, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w2.write("abcd", 4);
    }

    auto diffs = file_diff::binary_diff(f1, f2);
    ASSERT_GE(diffs.size(), 1);

    bool found_size_diff = false;
    for (const auto& d: diffs) {
        if (d.is_size_diff) {
            found_size_diff = true;
            EXPECT_EQ(d.offset, 4);
            EXPECT_EQ(d.size_diff, 2);
        }
    }
    EXPECT_TRUE(found_size_diff);
}

TEST_F(FileDiffTest, BinaryDiffSizeDifferenceLargerFirst) {
    auto f1 = get_path("bdiff_larger_a.bin");
    auto f2 = get_path("bdiff_larger_b.bin");

    {
        file w1(f1, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w1.write("xyz", 3);
    }
    {
        file w2(f2, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w2.write("xyz123", 6);
    }

    auto diffs = file_diff::binary_diff(f1, f2);
    ASSERT_GE(diffs.size(), 1);

    bool found_size_diff = false;
    for (const auto& d: diffs) {
        if (d.is_size_diff) {
            found_size_diff = true;
            EXPECT_EQ(d.size_diff, -3);
        }
    }
    EXPECT_TRUE(found_size_diff);
}

TEST_F(FileDiffTest, BinaryDiffMaxDiffs) {
    auto f1 = get_path("bdiff_max_a.bin");
    auto f2 = get_path("bdiff_max_b.bin");

    string data1(1000, 'A');
    string data2(1000, 'B');

    {
        file w1(f1, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w1.write(data1);
    }
    {
        file w2(f2, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w2.write(data2);
    }

    auto diffs = file_diff::binary_diff(f1, f2, 10);
    EXPECT_EQ(diffs.size(), 10);
}

TEST_F(FileDiffTest, BinaryDiffMaxDiffsZero) {
    auto f1 = get_path("bdiff_zero_a.bin");
    auto f2 = get_path("bdiff_zero_b.bin");

    {
        file w1(f1, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w1.write("AAA", 3);
    }
    {
        file w2(f2, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w2.write("BBB", 3);
    }

    auto diffs = file_diff::binary_diff(f1, f2, 0);
    EXPECT_TRUE(diffs.empty());
}

TEST_F(FileDiffTest, BinaryDiffEmptyFiles) {
    auto f1 = get_path("bdiff_empty_a.bin");
    auto f2 = get_path("bdiff_empty_b.bin");

    create_file(f1, "");
    create_file(f2, "");

    auto diffs = file_diff::binary_diff(f1, f2);
    EXPECT_TRUE(diffs.empty());
}

TEST_F(FileDiffTest, BinaryDiffOneEmpty) {
    auto f1 = get_path("bdiff_one_empty_a.bin");
    auto f2 = get_path("bdiff_one_empty_b.bin");

    create_file(f1, "");
    {
        file w2(f2, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w2.write("data", 4);
    }

    auto diffs = file_diff::binary_diff(f1, f2);
    ASSERT_GE(diffs.size(), 1);

    bool found_size_diff = false;
    for (const auto& d: diffs) {
        if (d.is_size_diff) {
            found_size_diff = true;
            EXPECT_EQ(d.offset, 0);
        }
    }
    EXPECT_TRUE(found_size_diff);
}

TEST_F(FileDiffTest, BinaryDiffNonExistentFile) {
    auto f1 = get_path("bdiff_exists.bin");
    auto f2 = get_path("bdiff_nosuch.bin");

    create_file(f1, "data");

    auto diffs = file_diff::binary_diff(f1, f2);
    EXPECT_TRUE(diffs.empty());

    diffs = file_diff::binary_diff(f2, f1);
    EXPECT_TRUE(diffs.empty());
}

TEST_F(FileDiffTest, BinaryDiffSizeTypeValue) {
    auto f1 = get_path("bdiff_sizetype_a.bin");
    auto f2 = get_path("bdiff_sizetype_b.bin");

    {
        file w1(f1, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w1.write("0123456789", 10);
    }
    {
        file w2(f2, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w2.write("01234ABCDE", 10);
    }

    auto diffs = file_diff::binary_diff(f1, f2);
    EXPECT_EQ(diffs.size(), 5);

    for (const auto& entry: diffs) {
        EXPECT_FALSE(entry.is_size_diff);
        EXPECT_GE(entry.offset, 5);
        EXPECT_LT(entry.offset, 10);
    }
}

TEST_F(FileDiffTest, BinaryDiffLargeFileLimitDiffs) {
    auto f1 = get_path("bdiff_large_a.bin");
    auto f2 = get_path("bdiff_large_b.bin");

    string data1(50000, 'A');
    string data2(50000, 'B');

    {
        file w1(f1, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w1.write(data1);
    }
    {
        file w2(f2, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w2.write(data2);
    }

    auto diffs = file_diff::binary_diff(f1, f2, 50);
    EXPECT_EQ(diffs.size(), 50);
}

TEST_F(FileDiffTest, CompareBinaryBothFilesMissing) {
    EXPECT_FALSE(file_diff::compare_binary(get_path("missing_a.bin"), get_path("missing_b.bin")));
}

TEST_F(FileDiffTest, CompareTextBothFilesMissing) {
    EXPECT_FALSE(file_diff::compare_text(get_path("missing_a.txt"), get_path("missing_b.txt")));
}

TEST_F(FileDiffTest, BinaryDiffBothFilesMissing) {
    EXPECT_TRUE(file_diff::binary_diff(get_path("missing_a.bin"), get_path("missing_b.bin")).empty());
}

TEST_F(FileDiffTest, CompareTextWhitespaceOnlyLines) {
    auto f1 = get_path("blank_a.txt");
    auto f2 = get_path("blank_b.txt");

    create_file(f1, "   \n\t\n");
    create_file(f2, " \n \n");

    EXPECT_TRUE(file_diff::compare_text(f1, f2, false, true));
}

TEST_F(FileDiffTest, BinaryDiffLimitExactBoundary) {
    auto f1 = get_path("exact_limit_a.bin");
    auto f2 = get_path("exact_limit_b.bin");

    {
        file w1(f1, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w1.write("AAAAA", 5);
    }
    {
        file w2(f2, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w2.write("BBBBB", 5);
    }

    auto limited = file_diff::binary_diff(f1, f2, 4);
    ASSERT_EQ(limited.size(), 4u);
    EXPECT_EQ(limited.back().offset, 3);

    auto complete = file_diff::binary_diff(f1, f2, 5);
    ASSERT_EQ(complete.size(), 5u);
    EXPECT_EQ(complete.back().offset, 4);
}

TEST_F(FileDiffTest, BinaryDiffReserveCappedAt256) {
    auto f1 = get_path("reserve_cap_a.bin");
    auto f2 = get_path("reserve_cap_b.bin");

    string data1(400, 'A');
    string data2(400, 'B');
    {
        file w1(f1, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w1.write(data1);
    }
    {
        file w2(f2, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w2.write(data2);
    }

    auto diffs = file_diff::binary_diff(f1, f2, 400);
    ASSERT_EQ(diffs.size(), 400u);
    EXPECT_EQ(diffs.front().offset, 0);
    EXPECT_EQ(diffs.front().byte1, static_cast<byte_t>('A'));
    EXPECT_EQ(diffs.front().byte2, static_cast<byte_t>('B'));
    EXPECT_EQ(diffs.back().offset, 399);
    EXPECT_FALSE(diffs.back().is_size_diff);
}

TEST_F(FileDiffTest, BinaryDiffSizeDifferenceWithZeroLimit) {
    auto f1 = get_path("size_zero_limit_a.bin");
    auto f2 = get_path("size_zero_limit_b.bin");

    {
        file w1(f1, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w1.write("abcdef", 6);
    }
    {
        file w2(f2, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w2.write("abcd", 4);
    }

    EXPECT_TRUE(file_diff::binary_diff(f1, f2, 0).empty());
}

TEST_F(FileDiffTest, BinaryDiffStopsAtLimitAfterFirstDifference) {
    auto f1 = get_path("size_limit_a.bin");
    auto f2 = get_path("size_limit_b.bin");

    {
        file w1(f1, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w1.write("abcdef", 6);
    }
    {
        file w2(f2, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w2.write("abXYef", 6);
    }

    auto diffs = file_diff::binary_diff(f1, f2, 1);
    ASSERT_EQ(diffs.size(), 1u);
    EXPECT_FALSE(diffs[0].is_size_diff);
    EXPECT_EQ(diffs[0].offset, 2);
    EXPECT_EQ(diffs[0].byte1, static_cast<byte_t>('c'));
    EXPECT_EQ(diffs[0].byte2, static_cast<byte_t>('X'));
}

TEST_F(FileDiffTest, BinaryDiffSizeDifferenceWithSingleLimit) {
    auto f1 = get_path("size_single_limit_a.bin");
    auto f2 = get_path("size_single_limit_b.bin");

    {
        file w1(f1, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w1.write("abcdef", 6);
    }
    {
        file w2(f2, false, file_access::write, file_shared::share_read, file_creation::open_force);
        w2.write("abcd", 4);
    }

    auto diffs = file_diff::binary_diff(f1, f2, 1);
    ASSERT_EQ(diffs.size(), 1u);
    EXPECT_TRUE(diffs[0].is_size_diff);
    EXPECT_EQ(diffs[0].offset, 4);
    EXPECT_EQ(diffs[0].size_diff, 2);
}

TEST_F(FileDiffTest, CompareBinaryDirectoryReadFailure) {
#ifdef NEFORCE_PLATFORM_POSIX
    auto dir = get_path("compare_dir_bin");
    filesystem::create_directories(dir);
    file probe;
    ASSERT_TRUE(probe.open(dir, false, file_access::read, file_shared::share_read));
    const auto dir_size = probe.size64();
    probe.close();
    ASSERT_GT(dir_size, 0u);
    auto regular = get_path("compare_dir_bin_peer.bin");
    create_file(regular, string(static_cast<size_t>(dir_size), 'D'));

    EXPECT_FALSE(file_diff::compare_binary(dir, dir));
    EXPECT_FALSE(file_diff::compare_binary(dir, regular));
    EXPECT_FALSE(file_diff::compare_binary(regular, dir));
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(FileDiffTest, CompareTextDirectoryReadFailure) {
#ifdef NEFORCE_PLATFORM_POSIX
    auto dir = get_path("compare_dir_text");
    filesystem::create_directories(dir);
    file probe;
    ASSERT_TRUE(probe.open(dir, false, file_access::read, file_shared::share_read));
    const auto dir_size = probe.size64();
    probe.close();
    ASSERT_GT(dir_size, 0u);
    auto regular = get_path("compare_dir_text_peer.txt");
    create_file(regular, string(static_cast<size_t>(dir_size), 'T'));

    EXPECT_FALSE(file_diff::compare_text(dir, regular));
    EXPECT_FALSE(file_diff::compare_text(regular, dir));
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(FileDiffTest, BinaryDiffDirectoryReadFailure) {
#ifdef NEFORCE_PLATFORM_POSIX
    auto dir = get_path("compare_dir_diff");
    filesystem::create_directories(dir);
    file probe;
    ASSERT_TRUE(probe.open(dir, false, file_access::read, file_shared::share_read));
    const auto dir_size = probe.size64();
    probe.close();
    ASSERT_GT(dir_size, 0u);
    auto regular = get_path("compare_dir_diff_peer.bin");
    create_file(regular, string(static_cast<size_t>(dir_size), 'B'));

    EXPECT_TRUE(file_diff::binary_diff(dir, regular).empty());
    EXPECT_TRUE(file_diff::binary_diff(regular, dir).empty());
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}
