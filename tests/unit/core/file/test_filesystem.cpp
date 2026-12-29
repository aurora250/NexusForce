#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/system/environment.hpp>
#include <NeForce/core/system/process.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_PLATFORM_POSIX
#    include <signal.h>
#    include <sys/resource.h>
#    include <sys/stat.h>
#    include <unistd.h>
#endif
using namespace neforce;

namespace {
#ifdef NEFORCE_PLATFORM_LINUX
    bool different_devices(const path& lhs, const path& rhs) {
        struct ::stat lhs_stat{};
        struct ::stat rhs_stat{};
        return ::stat(lhs.str().data(), &lhs_stat) == 0 && ::stat(rhs.str().data(), &rhs_stat) == 0 &&
               lhs_stat.st_dev != rhs_stat.st_dev;
    }
#endif

    struct path_cleanup {
        path target;
        ~path_cleanup() { static_cast<void>(filesystem::remove_all(target)); }
    };
} // namespace


class FilesystemTest : public ::testing::Test {
protected:
    void SetUp() override {
        test_dir_ = path::temp_directory_path() / path("neforce_fs_test_" + to_string(process::current_id()));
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

TEST_F(FilesystemTest, CreateDirectoriesThroughBlockedOrTooLongComponent) {
    const auto blocker = get_test_path("blocker_file.txt");
    ASSERT_TRUE(filesystem::create_and_write(blocker, "x"));
    EXPECT_FALSE(filesystem::create_directories(blocker / path("child")));
    EXPECT_TRUE(filesystem::create_and_write(blocker, "y", true));

    const string long_name(300, 'a');
    EXPECT_FALSE(filesystem::create_directories(get_test_path(long_name) / path("child")));
    EXPECT_FALSE(filesystem::create_directories(get_test_path("missing_parent") / path(long_name)));
}

TEST_F(FilesystemTest, CreateAndWriteFailurePaths) {
    const auto directory = get_test_path("write_dir");
    ASSERT_TRUE(filesystem::create_directories(directory));
    EXPECT_FALSE(filesystem::create_and_write(directory, "data"));

    const auto nested = get_test_path("blocked") / path("child") / path("file.txt");
    ASSERT_TRUE(filesystem::create_and_write(get_test_path("blocked"), "file"));
    EXPECT_FALSE(filesystem::create_and_write(nested, "data"));
    EXPECT_FALSE(nested.exists());
}

TEST_F(FilesystemTest, CopyEdgePathsAndNestedParents) {
    const auto src = get_test_path("copy_edge_src.txt");
    ASSERT_TRUE(filesystem::create_and_write(src, "payload"));
    const auto directory = get_test_path("copy_dir_src");
    ASSERT_TRUE(filesystem::create_directories(directory));

    EXPECT_FALSE(filesystem::copy(directory, get_test_path("copy_dir_dst_out")));
    EXPECT_FALSE(filesystem::copy(get_test_path("missing_src"), get_test_path("dst.txt")));

    const auto nested = get_test_path("nested/a/b/copied.txt");
    ASSERT_TRUE(filesystem::copy(src, nested, false));
    EXPECT_TRUE(nested.exists());
    file copied(nested);
    EXPECT_EQ(copied.read(), "payload");

    ASSERT_TRUE(filesystem::create_and_write(get_test_path("copy_blocked_file"), "x"));
    EXPECT_FALSE(filesystem::copy(src, get_test_path("copy_blocked_file") / path("out.txt")));

    const auto target_dir = get_test_path("copy_target_dir");
    ASSERT_TRUE(filesystem::create_directories(target_dir));
    const auto existing = target_dir / path("copy_edge_src.txt");
    ASSERT_TRUE(filesystem::create_and_write(existing, "old"));
    EXPECT_FALSE(filesystem::copy(src, target_dir, false));
    EXPECT_TRUE(filesystem::copy(src, target_dir, true));
    file replaced(existing);
    EXPECT_EQ(replaced.read(), "payload");
}

TEST_F(FilesystemTest, MoveDirectoryAndFileExoticFailures) {
    const auto src_dir = get_test_path("mv_exotic_dir");
    ASSERT_TRUE(filesystem::create_directories(src_dir));
    ASSERT_TRUE(filesystem::create_and_write(src_dir / path("a.txt"), "A"));
    const auto dst_file = get_test_path("mv_exotic_file.txt");
    ASSERT_TRUE(filesystem::create_and_write(dst_file, "F"));
    EXPECT_FALSE(filesystem::move(src_dir, dst_file, true));
    EXPECT_TRUE(src_dir.exists());
    EXPECT_TRUE(dst_file.exists());

    const auto src_file = get_test_path("mv_exotic_src.txt");
    ASSERT_TRUE(filesystem::create_and_write(src_file, "S"));
    const auto dst_dir = get_test_path("mv_exotic_target_dir");
    ASSERT_TRUE(filesystem::create_directories(dst_dir));
    ASSERT_TRUE(filesystem::create_and_write(dst_dir / path("old.txt"), "O"));
    EXPECT_FALSE(filesystem::move(src_file, dst_dir, true));
    EXPECT_TRUE(src_file.exists());

    EXPECT_TRUE(filesystem::move(src_dir, dst_dir, true));
    EXPECT_FALSE(src_dir.exists());
    EXPECT_FALSE((dst_dir / path("old.txt")).exists());
    file moved_a(dst_dir / path("a.txt"));
    EXPECT_EQ(moved_a.read(), "A");

    const auto moved = get_test_path("mv_exotic_moved.txt");
    EXPECT_TRUE(filesystem::move(src_file, moved, true));
    EXPECT_TRUE(moved.exists());
    EXPECT_FALSE(src_file.exists());
}

TEST_F(FilesystemTest, CopyDirectoryMergesAndHandlesExistingFiles) {
    const auto src = get_test_path("cd_src");
    const auto dest = get_test_path("cd_dest");
    ASSERT_TRUE(filesystem::create_directories(src / path("nested")));
    ASSERT_TRUE(filesystem::create_and_write(src / path("top.txt"), "top"));
    ASSERT_TRUE(filesystem::create_and_write(src / path("nested") / path("deep.txt"), "deep"));
    ASSERT_TRUE(filesystem::create_directories(dest));
    ASSERT_TRUE(filesystem::create_and_write(dest / path("top.txt"), "old-top"));

    EXPECT_FALSE(filesystem::copy_directory(src, dest, false));
    EXPECT_TRUE(filesystem::copy_directory(src, dest, true));
    file top(dest / path("top.txt"));
    file deep(dest / path("nested") / path("deep.txt"));
    EXPECT_EQ(top.read(), "top");
    EXPECT_EQ(deep.read(), "deep");

    const auto src_file = get_test_path("cd_not_dir.txt");
    ASSERT_TRUE(filesystem::create_and_write(src_file, "x"));
    EXPECT_FALSE(filesystem::copy_directory(src_file, get_test_path("cd_out2"), true));
}

TEST_F(FilesystemTest, RemoveAllTwiceAndSpecialDirectories) {
    const auto dir = get_test_path("rm_twice");
    ASSERT_TRUE(filesystem::create_directories(dir / path("a/b")));
    ASSERT_TRUE(filesystem::create_and_write(dir / path("a/b/file.txt"), "x"));
    EXPECT_TRUE(filesystem::remove_all(dir));
    EXPECT_FALSE(dir.exists());
    EXPECT_FALSE(filesystem::remove_all(dir));

    EXPECT_TRUE(filesystem::temp_directory().is_directory());
    EXPECT_FALSE(filesystem::temp_directory().empty());
    EXPECT_FALSE(filesystem::home_directory().empty());
    EXPECT_FALSE(filesystem::app_data_directory().empty());
    EXPECT_FALSE(filesystem::config_directory().empty());
}

TEST_F(FilesystemTest, CopyDirectoryPathWithinChecks) {
    const auto src = get_test_path("cd_within");
    ASSERT_TRUE(filesystem::create_directories(src / path("nested")));
    ASSERT_TRUE(filesystem::create_and_write(src / path("top.txt"), "top"));

    EXPECT_FALSE(filesystem::copy_directory(path(src.str() + "/"), src, true));
    EXPECT_FALSE(filesystem::copy_directory(src, path(src.str() + "/"), true));
    EXPECT_FALSE(filesystem::copy_directory(src, path(src.str() + "\\"), true));
    EXPECT_FALSE(filesystem::copy_directory(src, path(src.str() + "\\nested_out"), true));
    EXPECT_FALSE(filesystem::copy_directory(src, src / path("nested_out"), true));
    EXPECT_FALSE(filesystem::copy_directory(src, path{}, true));

#ifdef NEFORCE_PLATFORM_POSIX
    const auto backslash_dir = get_test_path("cd_backslash\\");
    ASSERT_TRUE(filesystem::create_directories(backslash_dir));
    EXPECT_FALSE(filesystem::copy_directory(path(backslash_dir.str() + "/"), backslash_dir, true));
#endif

    const auto sibling = get_test_path("cd_within_out");
    EXPECT_TRUE(filesystem::copy_directory(src, sibling, true));
    EXPECT_TRUE((sibling / path("nested")).is_directory());
    file sibling_top(sibling / path("top.txt"));
    EXPECT_EQ(sibling_top.read(), "top");

    const auto nested = src / path("nested");
    EXPECT_TRUE(filesystem::copy_directory(nested, src, true));
}

TEST_F(FilesystemTest, CreateDirectoriesOnExistingFile) {
    const auto file_path = get_test_path("create_dirs_existing_file.txt");
    ASSERT_TRUE(filesystem::create_and_write(file_path, "data"));

    EXPECT_TRUE(filesystem::create_directories(file_path));
    EXPECT_TRUE(file_path.is_file());
    EXPECT_FALSE(file_path.is_directory());
    file existing(file_path);
    EXPECT_EQ(existing.read(), "data");
}

TEST_F(FilesystemTest, CopyDirectoryDestinationCreationFailures) {
    const auto src = get_test_path("cd_create_src");
    ASSERT_TRUE(filesystem::create_directories(src));
    ASSERT_TRUE(filesystem::create_and_write(src / path("a.txt"), "a"));

    const string long_name(300, 'a');
    EXPECT_FALSE(filesystem::copy_directory(src, get_test_path(long_name), true));
    EXPECT_FALSE(get_test_path(long_name).exists());

    const auto blocker = get_test_path("cd_create_blocker.txt");
    ASSERT_TRUE(filesystem::create_and_write(blocker, "x"));
    EXPECT_FALSE(filesystem::copy_directory(src, blocker / path("child"), true));
    EXPECT_FALSE((blocker / path("child")).exists());
}

TEST_F(FilesystemTest, CopyFileParentDirectoryCreationFailure) {
    const auto src = get_test_path("copy_parent_src.txt");
    ASSERT_TRUE(filesystem::create_and_write(src, "data"));

    const string long_name(300, 'a');
    const auto dst = get_test_path(long_name) / path("out.txt");
    EXPECT_FALSE(filesystem::copy(src, dst, true));
    EXPECT_FALSE(dst.exists());
}

TEST_F(FilesystemTest, RelativePathsSkipParentCreation) {
#ifdef NEFORCE_PLATFORM_POSIX
    ASSERT_TRUE(filesystem::create_directories(test_dir_));
    const string original = environment::current_directory();
    ASSERT_EQ(::chdir(test_dir_.str().data()), 0);

    const bool written = filesystem::create_and_write(path("relative.txt"), "relative");
    const bool copied = filesystem::copy(path("relative.txt"), path("relative_copy.txt"), true);
    const bool appended = filesystem::create_and_write(path("relative.txt"), "!", true);

    const int restored = ::chdir(original.data());
    ASSERT_EQ(restored, 0);

    EXPECT_TRUE(written);
    EXPECT_TRUE(copied);
    EXPECT_TRUE(appended);
    file source(test_dir_ / path("relative.txt"));
    file copied_file(test_dir_ / path("relative_copy.txt"));
    EXPECT_EQ(source.read(), "relative!");
    EXPECT_EQ(copied_file.read(), "relative");
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(FilesystemTest, CopyRejectsNonRegularSource) {
#ifdef NEFORCE_PLATFORM_POSIX
    const path dev_null("/dev/null");
    if (!dev_null.exists()) {
        GTEST_SKIP() << "/dev/null is not available";
        return;
    }

    ASSERT_TRUE(filesystem::create_directories(test_dir_));
    const auto link = get_test_path("dev_null_link");
    ASSERT_EQ(::symlink("/dev/null", link.str().data()), 0);
    const auto dst = get_test_path("dev_null_copy.txt");
    EXPECT_FALSE(filesystem::copy(link, dst, true));
    EXPECT_FALSE(dst.exists());
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(FilesystemTest, CopyToHardLinkAliasLeavesSourceIntact) {
#ifdef NEFORCE_PLATFORM_POSIX
    const auto src = get_test_path("hardlink_src.txt");
    const auto alias = get_test_path("hardlink_alias.txt");
    ASSERT_TRUE(filesystem::create_and_write(src, "alias data"));
    ASSERT_EQ(::link(src.str().data(), alias.str().data()), 0);

    EXPECT_TRUE(filesystem::copy(src, alias, true));
    file source(src);
    file linked(alias);
    EXPECT_EQ(source.read(), "alias data");
    EXPECT_EQ(linked.read(), "alias data");
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(FilesystemTest, CopyUnreadableSourceFails) {
#ifdef NEFORCE_PLATFORM_POSIX
    if (::geteuid() == 0) {
        GTEST_SKIP() << "permission checks are bypassed for root";
        return;
    }
    const auto src = get_test_path("unreadable_src.txt");
    const auto dst = get_test_path("unreadable_dst.txt");
    ASSERT_TRUE(filesystem::create_and_write(src, "secret"));

    ASSERT_EQ(::chmod(src.str().data(), 0000), 0);
    const bool copied = filesystem::copy(src, dst, true);
    ASSERT_EQ(::chmod(src.str().data(), 0644), 0);

    EXPECT_FALSE(copied);
    EXPECT_FALSE(dst.exists());
    file source(src);
    EXPECT_EQ(source.read(), "secret");
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(FilesystemTest, RemoveAllInDirectoryRejectsUnreadableDirectory) {
#ifdef NEFORCE_PLATFORM_POSIX
    if (::geteuid() == 0) {
        GTEST_SKIP() << "permission checks are bypassed for root";
        return;
    }
    const auto dir = get_test_path("rm_opendir_denied");
    ASSERT_TRUE(filesystem::create_directories(dir));

    ASSERT_EQ(::chmod(dir.str().data(), 0000), 0);
    const bool removed = filesystem::remove_all_in_directory(dir, false);
    ASSERT_EQ(::chmod(dir.str().data(), 0755), 0);

    EXPECT_FALSE(removed);
    EXPECT_TRUE(dir.is_directory());
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(FilesystemTest, RemoveAllInDirectoryUnreadableChildReportsFailure) {
#ifdef NEFORCE_PLATFORM_POSIX
    if (::geteuid() == 0) {
        GTEST_SKIP() << "permission checks are bypassed for root";
        return;
    }
    const auto dir = get_test_path("rm_perm_child");
    const auto sub = dir / path("sub");
    ASSERT_TRUE(filesystem::create_directories(sub));
    ASSERT_TRUE(filesystem::create_and_write(sub / path("file.txt"), "x"));

    ASSERT_EQ(::chmod(sub.str().data(), 0555), 0);
    const bool removed = filesystem::remove_all_in_directory(dir, true);
    ASSERT_EQ(::chmod(sub.str().data(), 0755), 0);

    EXPECT_FALSE(removed);
    EXPECT_TRUE(dir.is_directory());
    EXPECT_TRUE(sub.is_directory());
    EXPECT_TRUE((sub / path("file.txt")).exists());
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(FilesystemTest, RemoveAllInDirectoryNonWritableParentReportsFailure) {
#ifdef NEFORCE_PLATFORM_POSIX
    if (::geteuid() == 0) {
        GTEST_SKIP() << "permission checks are bypassed for root";
        return;
    }
    const auto dir = get_test_path("rm_perm_parent");
    const auto sub = dir / path("sub");
    ASSERT_TRUE(filesystem::create_directories(sub));

    ASSERT_EQ(::chmod(dir.str().data(), 0555), 0);
    const bool removed = filesystem::remove_all_in_directory(dir, true);
    ASSERT_EQ(::chmod(dir.str().data(), 0755), 0);

    EXPECT_FALSE(removed);
    EXPECT_TRUE(sub.is_directory());
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(FilesystemTest, RemoveAllReportsRemainingContentFailure) {
#ifdef NEFORCE_PLATFORM_POSIX
    if (::geteuid() == 0) {
        GTEST_SKIP() << "permission checks are bypassed for root";
        return;
    }
    const auto dir = get_test_path("rm_all_perm");
    const auto sub = dir / path("sub");
    ASSERT_TRUE(filesystem::create_directories(sub));
    ASSERT_TRUE(filesystem::create_and_write(sub / path("file.txt"), "x"));

    ASSERT_EQ(::chmod(sub.str().data(), 0555), 0);
    const bool removed = filesystem::remove_all(dir);
    ASSERT_EQ(::chmod(sub.str().data(), 0755), 0);

    EXPECT_FALSE(removed);
    EXPECT_TRUE(dir.is_directory());
    EXPECT_TRUE((sub / path("file.txt")).exists());
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(FilesystemTest, CopyDirectoryUnreadableEntriesReportFailure) {
#ifdef NEFORCE_PLATFORM_POSIX
    if (::geteuid() == 0) {
        GTEST_SKIP() << "permission checks are bypassed for root";
        return;
    }
    const auto src = get_test_path("cd_perm_src");
    const auto sub = src / path("sub");
    ASSERT_TRUE(filesystem::create_directories(sub));
    ASSERT_TRUE(filesystem::create_and_write(src / path("top.txt"), "top"));
    ASSERT_TRUE(filesystem::create_and_write(sub / path("inner.txt"), "inner"));
    const auto dst = get_test_path("cd_perm_dst");

    ASSERT_EQ(::chmod(sub.str().data(), 0000), 0);
    const bool copied = filesystem::copy_directory(src, dst, true);
    ASSERT_EQ(::chmod(sub.str().data(), 0755), 0);

    EXPECT_FALSE(copied);
    EXPECT_TRUE(dst.is_directory());
    file top(dst / path("top.txt"));
    EXPECT_EQ(top.read(), "top");
    EXPECT_FALSE((dst / path("sub") / path("inner.txt")).exists());

    const auto blocked = get_test_path("cd_perm_blocked");
    ASSERT_TRUE(filesystem::create_directories(blocked));
    ASSERT_EQ(::chmod(blocked.str().data(), 0000), 0);
    const bool blocked_copied = filesystem::copy_directory(blocked, get_test_path("cd_perm_blocked_dst"), true);
    ASSERT_EQ(::chmod(blocked.str().data(), 0755), 0);
    EXPECT_FALSE(blocked_copied);
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(FilesystemTest, MoveOverNonEmptyUnreadableDirectoryFails) {
#ifdef NEFORCE_PLATFORM_POSIX
    if (::geteuid() == 0) {
        GTEST_SKIP() << "permission checks are bypassed for root";
        return;
    }
    const auto src_dir = get_test_path("mv_perm_src");
    const auto dst_dir = get_test_path("mv_perm_dst");
    ASSERT_TRUE(filesystem::create_directories(src_dir));
    ASSERT_TRUE(filesystem::create_and_write(src_dir / path("a.txt"), "A"));
    ASSERT_TRUE(filesystem::create_directories(dst_dir));
    ASSERT_TRUE(filesystem::create_and_write(dst_dir / path("old.txt"), "OLD"));

    ASSERT_EQ(::chmod(dst_dir.str().data(), 0555), 0);
    const bool moved = filesystem::move(src_dir, dst_dir, true);
    ASSERT_EQ(::chmod(dst_dir.str().data(), 0755), 0);

    EXPECT_FALSE(moved);
    EXPECT_TRUE(src_dir.is_directory());
    EXPECT_TRUE((src_dir / path("a.txt")).exists());
    EXPECT_TRUE(dst_dir.is_directory());
    EXPECT_TRUE((dst_dir / path("old.txt")).exists());
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(FilesystemTest, CrossDeviceCopyAndMoveUseFallback) {
#ifdef NEFORCE_PLATFORM_LINUX
    const path shm_root("/dev/shm");
    ASSERT_TRUE(filesystem::create_directories(test_dir_));
    if (!shm_root.is_directory() || !different_devices(test_dir_, shm_root)) {
        GTEST_SKIP() << "requires two distinct filesystems";
        return;
    }
    string shm_name = "neforce_fs_cross_";
    shm_name += to_string(static_cast<int>(::getpid()));
    const path shm_dir = shm_root / path(shm_name);
    path_cleanup cleanup{shm_dir};
    ASSERT_TRUE(filesystem::create_directories(shm_dir));

    const auto copy_src = get_test_path("cross_copy_src.txt");
    ASSERT_TRUE(filesystem::create_and_write(copy_src, "cross-device payload"));
    const auto copy_dst = shm_dir / path("cross_copy_dst.txt");
    EXPECT_TRUE(filesystem::copy(copy_src, copy_dst, true));
    file copied(copy_dst);
    EXPECT_EQ(copied.read(), "cross-device payload");
    EXPECT_EQ(filesystem::size(copy_dst), filesystem::size(copy_src));

    const auto move_src = get_test_path("cross_move_src.txt");
    ASSERT_TRUE(filesystem::create_and_write(move_src, "moved payload"));
    const auto move_dst = shm_dir / path("cross_move_dst.txt");
    EXPECT_TRUE(filesystem::move(move_src, move_dst, true));
    EXPECT_FALSE(move_src.exists());
    file moved(move_dst);
    EXPECT_EQ(moved.read(), "moved payload");

    const auto move_dir = get_test_path("cross_move_dir");
    ASSERT_TRUE(filesystem::create_directories(move_dir / path("inner")));
    ASSERT_TRUE(filesystem::create_and_write(move_dir / path("inner") / path("file.txt"), "inside"));
    const auto move_dir_dst = shm_dir / path("cross_move_dir_dst");
    EXPECT_TRUE(filesystem::move(move_dir, move_dir_dst, true));
    EXPECT_FALSE(move_dir.exists());
    file nested(move_dir_dst / path("inner") / path("file.txt"));
    EXPECT_EQ(nested.read(), "inside");
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST_F(FilesystemTest, CrossDeviceMoveFailurePaths) {
#ifdef NEFORCE_PLATFORM_LINUX
    if (::geteuid() == 0) {
        GTEST_SKIP() << "permission checks are bypassed for root";
        return;
    }
    const path shm_root("/dev/shm");
    ASSERT_TRUE(filesystem::create_directories(test_dir_));
    if (!shm_root.is_directory() || !different_devices(test_dir_, shm_root)) {
        GTEST_SKIP() << "requires two distinct filesystems";
        return;
    }
    string shm_name = "neforce_fs_cross_";
    shm_name += to_string(static_cast<int>(::getpid()));
    const path shm_dir = shm_root / path(shm_name);
    path_cleanup cleanup{shm_dir};
    ASSERT_TRUE(filesystem::create_directories(shm_dir));

    const path ro_dest = shm_dir / path("readonly_dst");
    ASSERT_TRUE(filesystem::create_directories(ro_dest));
    ASSERT_TRUE(filesystem::create_and_write(ro_dest / path("keep.txt"), "keep"));
    const auto file_src = get_test_path("cross_blocked_file.txt");
    ASSERT_TRUE(filesystem::create_and_write(file_src, "blocked"));
    const auto dir_src = get_test_path("cross_blocked_dir");
    ASSERT_TRUE(filesystem::create_directories(dir_src));
    ASSERT_TRUE(filesystem::create_and_write(dir_src / path("a.txt"), "a"));
    ASSERT_EQ(::chmod(ro_dest.str().data(), 0555), 0);
    const bool file_moved = filesystem::move(file_src, ro_dest / path("new_file.txt"), true);
    const bool dir_moved = filesystem::move(dir_src, ro_dest / path("new_dir"), true);
    ASSERT_EQ(::chmod(ro_dest.str().data(), 0755), 0);
    EXPECT_FALSE(file_moved);
    EXPECT_FALSE(dir_moved);
    EXPECT_TRUE(file_src.exists());
    EXPECT_TRUE(dir_src.exists());
    EXPECT_FALSE((ro_dest / path("new_file.txt")).exists());
    EXPECT_FALSE((ro_dest / path("new_dir")).exists());

    const path ro_parent = get_test_path("cross_ro_source");
    ASSERT_TRUE(filesystem::create_directories(ro_parent));
    ASSERT_TRUE(filesystem::create_and_write(ro_parent / path("file.txt"), "keep"));
    const path file_dst = shm_dir / path("ro_source_dst.txt");
    ASSERT_EQ(::chmod(ro_parent.str().data(), 0555), 0);
    const bool file_removal_failed = filesystem::move(ro_parent / path("file.txt"), file_dst, true);
    ASSERT_EQ(::chmod(ro_parent.str().data(), 0755), 0);
    EXPECT_FALSE(file_removal_failed);
    EXPECT_TRUE((ro_parent / path("file.txt")).exists());
    EXPECT_TRUE(file_dst.exists());
    file copied_source(file_dst);
    EXPECT_EQ(copied_source.read(), "keep");

    const path ro_tree = get_test_path("cross_ro_tree");
    ASSERT_TRUE(filesystem::create_directories(ro_tree));
    ASSERT_TRUE(filesystem::create_and_write(ro_tree / path("inner.txt"), "inner"));
    const path tree_dst = shm_dir / path("ro_tree_dst");
    ASSERT_EQ(::chmod(ro_tree.str().data(), 0555), 0);
    const bool tree_removal_failed = filesystem::move(ro_tree, tree_dst, true);
    ASSERT_EQ(::chmod(ro_tree.str().data(), 0755), 0);
    EXPECT_FALSE(tree_removal_failed);
    EXPECT_TRUE((ro_tree / path("inner.txt")).exists());
    EXPECT_TRUE((tree_dst / path("inner.txt")).exists());

    const path ro_holder = get_test_path("cross_ro_holder");
    const path empty_src = ro_holder / path("empty_src");
    ASSERT_TRUE(filesystem::create_directories(empty_src));
    const path empty_dst = shm_dir / path("empty_dst");
    ASSERT_EQ(::chmod(ro_holder.str().data(), 0555), 0);
    const bool directory_removal_failed = filesystem::move(empty_src, empty_dst, true);
    ASSERT_EQ(::chmod(ro_holder.str().data(), 0755), 0);
    EXPECT_FALSE(directory_removal_failed);
    EXPECT_TRUE(empty_src.exists());
    EXPECT_TRUE(empty_dst.is_directory());
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST_F(FilesystemTest, CopyToFullDeviceReportsWriteFailure) {
#ifdef NEFORCE_PLATFORM_LINUX
    const path full("/dev/full");
    if (!full.exists()) {
        GTEST_SKIP() << "/dev/full is not available";
        return;
    }
    const auto src = get_test_path("full_src.txt");
    ASSERT_TRUE(filesystem::create_and_write(src, "payload"));

    EXPECT_FALSE(filesystem::copy(src, full, true));
    file source(src);
    EXPECT_EQ(source.read(), "payload");
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST_F(FilesystemTest, CopyRemovesNewDestinationWhenWriteFails) {
#ifdef NEFORCE_PLATFORM_LINUX
    const path proc_file("/proc/self/status");
    if (!proc_file.is_file()) {
        GTEST_SKIP() << "/proc/self/status is not available";
        return;
    }

    struct ::sigaction ignore_action{};
    ignore_action.sa_handler = SIG_IGN;
    ::sigemptyset(&ignore_action.sa_mask);
    struct ::sigaction previous_action{};
    ASSERT_EQ(::sigaction(SIGXFSZ, &ignore_action, &previous_action), 0);

    struct ::rlimit original{};
    const int get_result = ::getrlimit(RLIMIT_FSIZE, &original);
    struct ::rlimit limited{};
    limited.rlim_cur = 0;
    limited.rlim_max = original.rlim_max;
    int limit_result = -1;
    bool copied = true;
    const auto dst = get_test_path("copy_rlimit_dst.txt");
    if (get_result == 0 && ::setrlimit(RLIMIT_FSIZE, &limited) == 0) {
        limit_result = 0;
        copied = filesystem::copy(proc_file, dst, true);
        limit_result = ::setrlimit(RLIMIT_FSIZE, &original);
    }
    const int restore_action = ::sigaction(SIGXFSZ, &previous_action, nullptr);

    ASSERT_EQ(get_result, 0);
    ASSERT_EQ(limit_result, 0);
    ASSERT_EQ(restore_action, 0);
    EXPECT_FALSE(copied);
    EXPECT_FALSE(dst.exists());
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST_F(FilesystemTest, RemoveAllInDirectoryFileInNonWritableParentFails) {
#ifdef NEFORCE_PLATFORM_LINUX
    if (::geteuid() == 0) {
        GTEST_SKIP() << "permission checks are bypassed for root";
        return;
    }
    const auto dir = get_test_path("rm_file_perm");
    ASSERT_TRUE(filesystem::create_directories(dir));
    const auto file_in_dir = dir / path("file.txt");
    ASSERT_TRUE(filesystem::create_and_write(file_in_dir, "x"));

    ASSERT_EQ(::chmod(dir.str().data(), 0555), 0);
    const bool removed = filesystem::remove_all_in_directory(dir, true);
    ASSERT_EQ(::chmod(dir.str().data(), 0755), 0);

    EXPECT_FALSE(removed);
    EXPECT_TRUE(file_in_dir.exists());
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}

TEST_F(FilesystemTest, CopyDirectorySourceWithTrailingBackslashName) {
#ifdef NEFORCE_PLATFORM_LINUX
    const auto src = get_test_path("trail\\");
    const auto dst = get_test_path("trail_copy");
    ASSERT_TRUE(filesystem::create_directories(src));

    EXPECT_TRUE(filesystem::copy_directory(src, dst, true));
    EXPECT_TRUE(dst.is_directory());
#else
    GTEST_SKIP() << "skip in non-LINUX platform";
#endif
}
