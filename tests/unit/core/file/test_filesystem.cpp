#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class FilesystemTest : public ::testing::Test {
protected:
    void SetUp() override {
        test_dir_ = path::temp_directory_path() / path("neforce_fs_test");
        if (test_dir_.exists()) {
            filesystem::remove_all(test_dir_);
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

TEST_F(FilesystemTest, CreateDirectories) {
    auto p = get_test_path("a/b/c");
    EXPECT_TRUE(filesystem::create_directories(p));
    EXPECT_TRUE(p.exists());
    EXPECT_TRUE(p.is_directory());
}

TEST_F(FilesystemTest, CreateDirectoriesAlreadyExists) {
    auto p = get_test_path("already");
    filesystem::create_directories(p);
    EXPECT_TRUE(filesystem::create_directories(p));
}

TEST_F(FilesystemTest, CreateDirectoriesEmptyPath) { EXPECT_FALSE(filesystem::create_directories(path{})); }

TEST_F(FilesystemTest, RemoveFile) {
    auto p = get_test_path("remove_me.txt");
    filesystem::create_and_write(p, "data");
    EXPECT_TRUE(p.exists());

    EXPECT_TRUE(filesystem::remove(p));
    EXPECT_FALSE(p.exists());
}

TEST_F(FilesystemTest, RemoveNonExistent) {
    auto p = get_test_path("no_such_file.txt");
    EXPECT_FALSE(filesystem::remove(p));
}

TEST_F(FilesystemTest, RemoveDirectoryFails) {
    auto p = get_test_path("dir_not_file");
    filesystem::create_directories(p);
    EXPECT_FALSE(filesystem::remove(p));
}

TEST_F(FilesystemTest, RemoveDirectory) {
    auto p = get_test_path("empty_dir");
    filesystem::create_directories(p);
    EXPECT_TRUE(filesystem::remove_directory(p));
    EXPECT_FALSE(p.exists());
}

TEST_F(FilesystemTest, RemoveDirectoryNonExistent) {
    auto p = get_test_path("no_such_dir");
    EXPECT_FALSE(filesystem::remove_directory(p));
}

TEST_F(FilesystemTest, RemoveDirectoryFileInstead) {
    auto p = get_test_path("file_not_dir.txt");
    filesystem::create_and_write(p, "data");
    EXPECT_FALSE(filesystem::remove_directory(p));
}

TEST_F(FilesystemTest, RemoveAllInDirectoryRecursive) {
    auto dir = get_test_path("rm_all_rec");
    filesystem::create_directories(dir / path("sub"));
    filesystem::create_and_write(dir / path("file1.txt"), "1");
    filesystem::create_and_write(dir / path("sub") / path("file2.txt"), "2");

    EXPECT_TRUE(filesystem::remove_all_in_directory(dir, true));
    EXPECT_TRUE(dir.exists());
    EXPECT_FALSE((dir / path("file1.txt")).exists());
    EXPECT_FALSE((dir / path("sub")).exists());
}

TEST_F(FilesystemTest, RemoveAllInDirectoryNonRecursive) {
    auto dir = get_test_path("rm_all_nonrec");
    filesystem::create_directories(dir / path("sub"));
    filesystem::create_and_write(dir / path("file1.txt"), "1");
    filesystem::create_and_write(dir / path("sub") / path("file2.txt"), "2");

    EXPECT_TRUE(filesystem::remove_all_in_directory(dir, false));
    EXPECT_TRUE(dir.exists());
    EXPECT_FALSE((dir / path("file1.txt")).exists());
    EXPECT_TRUE((dir / path("sub")).exists());
    EXPECT_TRUE((dir / path("sub") / path("file2.txt")).exists());
}

TEST_F(FilesystemTest, RemoveAllInDirectoryNotDirectory) {
    auto p = get_test_path("not_a_dir.txt");
    filesystem::create_and_write(p, "data");
    EXPECT_FALSE(filesystem::remove_all_in_directory(p));
}

TEST_F(FilesystemTest, RemoveAllFile) {
    auto p = get_test_path("remove_all_file.txt");
    filesystem::create_and_write(p, "data");
    EXPECT_TRUE(filesystem::remove_all(p));
    EXPECT_FALSE(p.exists());
}

TEST_F(FilesystemTest, RemoveAllDirectory) {
    auto p = get_test_path("remove_all_dir");
    filesystem::create_directories(p / path("sub"));
    filesystem::create_and_write(p / path("file.txt"), "data");

    EXPECT_TRUE(filesystem::remove_all(p));
    EXPECT_FALSE(p.exists());
}

TEST_F(FilesystemTest, RemoveAllNonExistent) {
    auto p = get_test_path("no_such");
    EXPECT_FALSE(filesystem::remove_all(p));
}

TEST_F(FilesystemTest, CopyFile) {
    auto src = get_test_path("copy_src.txt");
    auto dst = get_test_path("copy_dst.txt");
    filesystem::create_and_write(src, "copy data");

    EXPECT_TRUE(filesystem::copy(src, dst));
    EXPECT_TRUE(dst.exists());
    EXPECT_EQ(filesystem::size(dst), filesystem::size(src));
}

TEST_F(FilesystemTest, CopyFileOverwrite) {
    auto src = get_test_path("copy_over_src.txt");
    auto dst = get_test_path("copy_over_dst.txt");
    filesystem::create_and_write(src, "new data");
    filesystem::create_and_write(dst, "old data");

    EXPECT_TRUE(filesystem::copy(src, dst, true));
    file f(dst);
    EXPECT_EQ(f.read(), "new data");
}

TEST_F(FilesystemTest, CopyFileNoOverwrite) {
    auto src = get_test_path("copy_noovr_src.txt");
    auto dst = get_test_path("copy_noovr_dst.txt");
    filesystem::create_and_write(src, "new data");
    filesystem::create_and_write(dst, "old data");

    EXPECT_FALSE(filesystem::copy(src, dst, false));
}

TEST_F(FilesystemTest, CopyFileToDirectory) {
    auto src = get_test_path("copy_to_dir_src.txt");
    auto dst_dir = get_test_path("target_dir");
    filesystem::create_and_write(src, "data");
    filesystem::create_directories(dst_dir);

    EXPECT_TRUE(filesystem::copy(src, dst_dir));
    EXPECT_TRUE((dst_dir / path(src.filename())).exists());
}

TEST_F(FilesystemTest, CopyNonExistentSource) {
    auto src = get_test_path("no_copy_src.txt");
    auto dst = get_test_path("no_copy_dst.txt");
    EXPECT_FALSE(filesystem::copy(src, dst));
}

TEST_F(FilesystemTest, CopyDirectory) {
    auto src = get_test_path("copydir_src");
    auto dst = get_test_path("copydir_dst");
    filesystem::create_directories(src / path("sub"));
    filesystem::create_and_write(src / path("f1.txt"), "one");
    filesystem::create_and_write(src / path("sub") / path("f2.txt"), "two");

    EXPECT_TRUE(filesystem::copy_directory(src, dst));
    EXPECT_TRUE(dst.exists());
    EXPECT_TRUE((dst / path("f1.txt")).exists());
    EXPECT_TRUE((dst / path("sub") / path("f2.txt")).exists());
}

TEST_F(FilesystemTest, CopyDirectoryNonExistentSource) {
    auto src = get_test_path("no_copydir_src");
    auto dst = get_test_path("no_copydir_dst");
    EXPECT_FALSE(filesystem::copy_directory(src, dst));
}

TEST_F(FilesystemTest, MoveFile) {
    auto src = get_test_path("move_src.txt");
    auto dst = get_test_path("move_dst.txt");
    filesystem::create_and_write(src, "move me");

    EXPECT_TRUE(filesystem::move(src, dst));
    EXPECT_FALSE(src.exists());
    EXPECT_TRUE(dst.exists());
    file f(dst);
    EXPECT_EQ(f.read(), "move me");
}

TEST_F(FilesystemTest, MoveFileOverwrite) {
    auto src = get_test_path("move_ovr_src.txt");
    auto dst = get_test_path("move_ovr_dst.txt");
    filesystem::create_and_write(src, "new");
    filesystem::create_and_write(dst, "old");

    EXPECT_TRUE(filesystem::move(src, dst, true));
    EXPECT_FALSE(src.exists());
    file f(dst);
    EXPECT_EQ(f.read(), "new");
}

TEST_F(FilesystemTest, MoveNonExistent) {
    auto src = get_test_path("no_move_src.txt");
    auto dst = get_test_path("no_move_dst.txt");
    EXPECT_FALSE(filesystem::move(src, dst));
}

TEST_F(FilesystemTest, Rename) {
    auto src = get_test_path("rename_src.txt");
    auto dst = get_test_path("rename_dst.txt");
    filesystem::create_and_write(src, "rename data");

    EXPECT_TRUE(filesystem::rename(src, dst));
    EXPECT_FALSE(src.exists());
    EXPECT_TRUE(dst.exists());
}

TEST_F(FilesystemTest, RenameOverwriteByDefault) {
    auto src = get_test_path("rename_ovr_src.txt");
    auto dst = get_test_path("rename_ovr_dst.txt");
    filesystem::create_and_write(src, "new name");
    filesystem::create_and_write(dst, "old name");

    EXPECT_TRUE(filesystem::rename(src, dst));
    EXPECT_FALSE(src.exists());
    file f(dst);
    EXPECT_EQ(f.read(), "new name");
}

TEST_F(FilesystemTest, CreateAndWrite) {
    auto p = get_test_path("create_write.txt");
    EXPECT_TRUE(filesystem::create_and_write(p, "hello world"));
    EXPECT_TRUE(p.exists());
    file f(p);
    EXPECT_EQ(f.read(), "hello world");
}

TEST_F(FilesystemTest, CreateAndWriteCreatesDirectories) {
    auto p = get_test_path("subdir") / path("nested.txt");
    EXPECT_TRUE(filesystem::create_and_write(p, "nested content"));
    EXPECT_TRUE(p.exists());
}

TEST_F(FilesystemTest, CreateAndWriteAppend) {
    auto p = get_test_path("create_append.txt");
    filesystem::create_and_write(p, "first\n");
    EXPECT_TRUE(filesystem::create_and_write(p, "second\n", true));
    file f(p);
    EXPECT_EQ(f.read(), "first\nsecond\n");
}

TEST_F(FilesystemTest, Size) {
    auto p = get_test_path("fs_size.txt");
    filesystem::create_and_write(p, "12345");
    auto sz = filesystem::size(p);
    EXPECT_EQ(sz, byte_size(5));
}

TEST_F(FilesystemTest, SizeNonExistent) {
    auto p = get_test_path("no_size.txt");
    auto sz = filesystem::size(p);
    EXPECT_EQ(sz, byte_size(0));
}

TEST_F(FilesystemTest, SizeDirectory) {
    auto p = get_test_path("size_dir");
    filesystem::create_directories(p);
    auto sz = filesystem::size(p);
    EXPECT_EQ(sz, byte_size(0));
}

TEST_F(FilesystemTest, MoveWithoutOverwriteKeepsExistingTarget) {
    const auto src = get_test_path("mv_src.txt");
    const auto dst = get_test_path("mv_dst.txt");
    filesystem::create_and_write(src, "src-data");
    filesystem::create_and_write(dst, "dst-data");

    EXPECT_FALSE(filesystem::move(src, dst, false));
    EXPECT_TRUE(src.exists());
    EXPECT_TRUE(dst.exists());
    file r(dst);
    EXPECT_EQ(r.read(), "dst-data");
}

TEST_F(FilesystemTest, MoveOverwriteReplacesFile) {
    const auto src = get_test_path("mv_src2.txt");
    const auto dst = get_test_path("mv_dst2.txt");
    filesystem::create_and_write(src, "src-data");
    filesystem::create_and_write(dst, "dst-data");

    EXPECT_TRUE(filesystem::move(src, dst, true));
    EXPECT_FALSE(src.exists());
    file r(dst);
    EXPECT_EQ(r.read(), "src-data");
}

TEST_F(FilesystemTest, MoveDirectoryOntoNonEmptyDirectoryWithOverwrite) {
    const auto src_dir = get_test_path("mv_srcdir");
    const auto dst_dir = get_test_path("mv_dstdir");
    filesystem::create_directories(src_dir / path("inner"));
    filesystem::create_and_write(src_dir / path("inner") / path("a.txt"), "A");
    filesystem::create_directories(dst_dir);
    filesystem::create_and_write(dst_dir / path("old.txt"), "OLD");

    EXPECT_TRUE(filesystem::move(src_dir, dst_dir, true));
    EXPECT_FALSE(src_dir.exists());
    EXPECT_TRUE(dst_dir.exists());
    EXPECT_FALSE((dst_dir / path("old.txt")).exists());
    file r(dst_dir / path("inner") / path("a.txt"));
    EXPECT_EQ(r.read(), "A");
}

TEST_F(FilesystemTest, MoveDirectoryWithoutOverwriteFailsWhenTargetExists) {
    const auto src_dir = get_test_path("mv_srcdir2");
    const auto dst_dir = get_test_path("mv_dstdir2");
    filesystem::create_directories(src_dir);
    filesystem::create_and_write(src_dir / path("a.txt"), "A");
    filesystem::create_directories(dst_dir);
    filesystem::create_and_write(dst_dir / path("old.txt"), "OLD");

    EXPECT_FALSE(filesystem::move(src_dir, dst_dir, false));
    EXPECT_TRUE(src_dir.exists());
    EXPECT_TRUE((src_dir / path("a.txt")).exists());
    EXPECT_TRUE(dst_dir.exists());
    file r(dst_dir / path("old.txt"));
    EXPECT_EQ(r.read(), "OLD");
}

TEST_F(FilesystemTest, CopyFileOntoItselfIsNoop) {
    const auto src = get_test_path("self_copy.txt");
    filesystem::create_and_write(src, "self-data");

    EXPECT_FALSE(filesystem::copy(src, src, false));
    EXPECT_TRUE(filesystem::copy(src, src, true));
    file r(src);
    EXPECT_EQ(r.read(), "self-data");
}

TEST_F(FilesystemTest, CopyDirectoryIntoOwnSubtreeRejected) {
    const auto src = get_test_path("cd_self");
    const auto child = src / path("a.txt");
    filesystem::create_directories(src);
    filesystem::create_and_write(child, "A");

    EXPECT_FALSE(filesystem::copy_directory(src, src, true));
    const auto inside = src / path("nested_dest");
    EXPECT_FALSE(filesystem::copy_directory(src, inside, true));
    EXPECT_FALSE(inside.exists());

    const auto out = get_test_path("cd_out");
    EXPECT_TRUE(filesystem::copy_directory(src, out, false));
    file r(out / path("a.txt"));
    EXPECT_EQ(r.read(), "A");
}

TEST_F(FilesystemTest, ResizeFile) {
    const path resized = test_dir_ / path("resize.txt");
    ASSERT_TRUE(filesystem::create_and_write(resized, string{"0123456789"}));
    EXPECT_TRUE(filesystem::resize(resized, 4));
    EXPECT_EQ(filesystem::size(resized).bytes(), 4u);
    file input{resized, false, file_access::read};
    ASSERT_TRUE(input.is_opened());
    EXPECT_EQ(input.read(), string{"0123"});
    EXPECT_TRUE(filesystem::resize(resized, 8));
    EXPECT_EQ(filesystem::size(resized).bytes(), 8u);
    EXPECT_FALSE(filesystem::resize(test_dir_ / path("missing.txt"), 1));
}
