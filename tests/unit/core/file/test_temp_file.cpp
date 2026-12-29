#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/file/temp_file.hpp>
#include <NeForce/core/system/process.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class TempFileTest : public ::testing::Test {
protected:
    void SetUp() override {
        test_dir_ = path::temp_directory_path() / path("neforce_tempfile_test_" + to_string(process::current_id()));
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

    path test_dir_;
};

TEST_F(TempFileTest, DefaultConstructor) {
    path created_path;
    {
        temp_file tf;
        EXPECT_TRUE(tf.file().is_opened());
        EXPECT_EQ(tf.policy(), temp_file::delete_policy::auto_delete);
        created_path = tf.file().file_path();
        EXPECT_TRUE(created_path.exists());
        EXPECT_TRUE(created_path.is_file());
    }
    EXPECT_FALSE(created_path.exists());
}

TEST_F(TempFileTest, ConstructorWithPrefixAndSuffix) {
    path created_path;
    {
        temp_file tf("myprefix", ".dat");
        EXPECT_TRUE(tf.file().is_opened());
        created_path = tf.file().file_path();
        auto fname = created_path.filename();
        EXPECT_NE(fname.find("myprefix"), string_view::npos);
        EXPECT_NE(fname.rfind(".dat"), string_view::npos);
    }
    EXPECT_FALSE(created_path.exists());
}

TEST_F(TempFileTest, ConstructorWithCreationMode) {
    path created_path;
    {
        temp_file tf("test", ".txt", file_creation::create_force);
        EXPECT_TRUE(tf.file().is_opened());
        created_path = tf.file().file_path();
        EXPECT_TRUE(created_path.exists());
    }
    EXPECT_FALSE(created_path.exists());
}

TEST_F(TempFileTest, ConstructorWithExistingPath) {
    auto existing = test_dir_ / path("existing_temp.txt");
    filesystem::create_and_write(existing, "hello world");

    {
        temp_file tf(existing);
        EXPECT_TRUE(tf.file().is_opened());
        EXPECT_EQ(tf.file().file_path(), existing);
        EXPECT_EQ(tf.file().read(), "hello world");
    }
    EXPECT_FALSE(existing.exists());
}

TEST_F(TempFileTest, ConstructorWithExistingPathManualDelete) {
    auto existing = test_dir_ / path("manual_existing.txt");
    filesystem::create_and_write(existing, "keep me");

    {
        temp_file tf(existing, temp_file::delete_policy::manual_delete);
        EXPECT_TRUE(tf.file().is_opened());
    }
    EXPECT_TRUE(existing.exists());
    filesystem::remove(existing);
}

TEST_F(TempFileTest, ConstructorWithExistingPathKeepOnExit) {
    auto existing = test_dir_ / path("keep_existing.txt");
    filesystem::create_and_write(existing, "keep forever");

    {
        temp_file tf(existing, temp_file::delete_policy::keep_on_exit);
        EXPECT_TRUE(tf.file().is_opened());
    }
    EXPECT_TRUE(existing.exists());
    filesystem::remove(existing);
}

TEST_F(TempFileTest, AutoDeletePolicy) {
    path tf_path;
    {
        temp_file tf("auto_del", ".tmp", file_creation::create_force, temp_file::delete_policy::auto_delete);
        tf_path = tf.file().file_path();
        EXPECT_TRUE(tf_path.exists());
    }
    EXPECT_FALSE(tf_path.exists());
}

TEST_F(TempFileTest, ManualDeletePolicy) {
    path tf_path;
    {
        temp_file tf("manual_del", ".tmp", file_creation::create_force, temp_file::delete_policy::manual_delete);
        tf_path = tf.file().file_path();
        EXPECT_TRUE(tf_path.exists());
    }
    EXPECT_TRUE(tf_path.exists());
    filesystem::remove(tf_path);
}

TEST_F(TempFileTest, KeepOnExitPolicy) {
    path tf_path;
    {
        temp_file tf("keep_exit", ".tmp", file_creation::create_force, temp_file::delete_policy::keep_on_exit);
        tf_path = tf.file().file_path();
        EXPECT_TRUE(tf_path.exists());
    }
    EXPECT_TRUE(tf_path.exists());
    filesystem::remove(tf_path);
}

TEST_F(TempFileTest, MoveConstructor) {
    path original_path;
    temp_file tf1;
    original_path = tf1.file().file_path();
    EXPECT_TRUE(original_path.exists());
    EXPECT_TRUE(tf1.file().is_opened());

    temp_file tf2(move(tf1));
    EXPECT_TRUE(tf2.file().is_opened());
    EXPECT_EQ(tf2.file().file_path(), original_path);
    EXPECT_EQ(tf2.policy(), temp_file::delete_policy::auto_delete);
    EXPECT_EQ(tf1.policy(), temp_file::delete_policy::keep_on_exit);
    EXPECT_FALSE(tf1.file().is_opened());

    tf2.cleanup();
    EXPECT_FALSE(original_path.exists());
}

TEST_F(TempFileTest, MoveAssignment) {
    path path1;
    path path2;
    {
        temp_file tf1("first", ".tmp");
        path1 = tf1.file().file_path();

        temp_file tf2("second", ".tmp");
        path2 = tf2.file().file_path();

        EXPECT_TRUE(path1.exists());
        EXPECT_TRUE(path2.exists());

        tf1 = move(tf2);

        EXPECT_FALSE(path1.exists());
        EXPECT_TRUE(path2.exists());
        EXPECT_EQ(tf1.file().file_path(), path2);
        EXPECT_EQ(tf1.policy(), temp_file::delete_policy::auto_delete);
        EXPECT_EQ(tf2.policy(), temp_file::delete_policy::keep_on_exit);
    }
}

TEST_F(TempFileTest, MoveAssignmentSelf) {
    path tf_path;
    {
        temp_file tf("self_assign", ".tmp");
        tf_path = tf.file().file_path();

        tf = move(tf);

        EXPECT_TRUE(tf.file().is_opened());
        EXPECT_EQ(tf.file().file_path(), tf_path);
        EXPECT_EQ(tf.policy(), temp_file::delete_policy::auto_delete);
    }
}

TEST_F(TempFileTest, FileAccess) {
    path p;
    {
        temp_file tf("access", ".txt", file_creation::create_force, temp_file::delete_policy::keep_on_exit);
        auto& f = tf.file();
        f.write("test content");
        f.flush();
        p = tf.file().file_path();
    }
    {
        file reader(p);
        EXPECT_EQ(reader.read(), "test content");
    }
    filesystem::remove(p);
    EXPECT_FALSE(p.exists());
}

TEST_F(TempFileTest, ConstFileAccess) {
    const temp_file tf("const_access", ".txt");
    const auto& f = tf.file();
    EXPECT_TRUE(f.is_opened());
}

TEST_F(TempFileTest, FileAccessWritable) {
    path p;
    {
        temp_file tf("writable", ".txt", file_creation::create_force, temp_file::delete_policy::keep_on_exit);
        tf.file().write("data");
        tf.file().flush();
        p = tf.file().file_path();
    }
    {
        file reader(p);
        EXPECT_EQ(reader.read(), "data");
    }
}

TEST_F(TempFileTest, FileAccessKeep) {
    path p;
    {
        temp_file tf("keep", ".txt", file_creation::create_force, temp_file::delete_policy::keep_on_exit);
        auto& f = tf.file();
        f.write("keep content");
        f.flush();
        p = tf.file().file_path();
    }
    EXPECT_TRUE(p.exists());
    {
        file reader(p);
        EXPECT_EQ(reader.read(), "keep content");
    }
    filesystem::remove(p);
}

TEST_F(TempFileTest, SetDeletePolicy) {
    temp_file tf("change_policy", ".tmp");
    EXPECT_EQ(tf.policy(), temp_file::delete_policy::auto_delete);

    tf.set_delete_policy(temp_file::delete_policy::manual_delete);
    EXPECT_EQ(tf.policy(), temp_file::delete_policy::manual_delete);

    tf.set_delete_policy(temp_file::delete_policy::keep_on_exit);
    EXPECT_EQ(tf.policy(), temp_file::delete_policy::keep_on_exit);

    tf.set_delete_policy(temp_file::delete_policy::auto_delete);
    EXPECT_EQ(tf.policy(), temp_file::delete_policy::auto_delete);
}

TEST_F(TempFileTest, PolicyGetter) {
    temp_file tf1("policy_auto", ".tmp", file_creation::create_force, temp_file::delete_policy::auto_delete);
    EXPECT_EQ(tf1.policy(), temp_file::delete_policy::auto_delete);

    temp_file tf2("policy_manual", ".tmp", file_creation::create_force, temp_file::delete_policy::manual_delete);
    EXPECT_EQ(tf2.policy(), temp_file::delete_policy::manual_delete);

    temp_file tf3("policy_keep", ".tmp", file_creation::create_force, temp_file::delete_policy::keep_on_exit);
    EXPECT_EQ(tf3.policy(), temp_file::delete_policy::keep_on_exit);
}

TEST_F(TempFileTest, CleanupAutoDelete) {
    path tf_path;
    {
        temp_file tf("cleanup_auto", ".tmp", file_creation::create_force, temp_file::delete_policy::auto_delete);
        tf_path = tf.file().file_path();
        EXPECT_TRUE(tf_path.exists());

        tf.cleanup();
        EXPECT_FALSE(tf_path.exists());
        EXPECT_FALSE(tf.file().is_opened());
    }
}

TEST_F(TempFileTest, CleanupManualDelete) {
    path tf_path;
    {
        temp_file tf("cleanup_manual", ".tmp", file_creation::create_force, temp_file::delete_policy::manual_delete);
        tf_path = tf.file().file_path();
        EXPECT_TRUE(tf_path.exists());

        tf.cleanup();
        EXPECT_TRUE(tf_path.exists());
        EXPECT_FALSE(tf.file().is_opened());
    }
    filesystem::remove(tf_path);
}

TEST_F(TempFileTest, CleanupKeepOnExit) {
    path tf_path;
    {
        temp_file tf("cleanup_keep", ".tmp", file_creation::create_force, temp_file::delete_policy::keep_on_exit);
        tf_path = tf.file().file_path();
        EXPECT_TRUE(tf_path.exists());

        tf.cleanup();
        EXPECT_TRUE(tf_path.exists());
        EXPECT_FALSE(tf.file().is_opened());
    }
    filesystem::remove(tf_path);
}

TEST_F(TempFileTest, CleanupAfterKeep) {
    path tf_path;
    {
        temp_file tf("keep_then_cleanup", ".tmp");
        tf_path = tf.file().file_path();
        tf.keep();

        tf.cleanup();
        EXPECT_TRUE(tf_path.exists());
    }
    filesystem::remove(tf_path);
}

TEST_F(TempFileTest, Release) {
    path tf_path;
    {
        temp_file tf("release_me", ".tmp");
        tf_path = tf.file().file_path();
        EXPECT_TRUE(tf_path.exists());

        tf.release();
        EXPECT_EQ(tf.policy(), temp_file::delete_policy::manual_delete);
        EXPECT_TRUE(tf.file().is_opened());
    }
    EXPECT_TRUE(tf_path.exists());
    filesystem::remove(tf_path);
}

TEST_F(TempFileTest, ReleaseThenModifyPolicy) {
    path tf_path;
    {
        temp_file tf("release_policy", ".tmp");
        tf_path = tf.file().file_path();

        tf.release();
        EXPECT_EQ(tf.policy(), temp_file::delete_policy::manual_delete);

        tf.set_delete_policy(temp_file::delete_policy::auto_delete);
        EXPECT_EQ(tf.policy(), temp_file::delete_policy::auto_delete);
    }
    EXPECT_FALSE(tf_path.exists());
}

TEST_F(TempFileTest, CreateTempFileFactory) {
    path created_path;
    {
        auto tf = temp_file::create("factory", ".dat");
        EXPECT_TRUE(tf.file().is_opened());
        EXPECT_EQ(tf.policy(), temp_file::delete_policy::auto_delete);
        created_path = tf.file().file_path();
        auto fname = created_path.filename();
        EXPECT_NE(fname.find("factory"), string_view::npos);
        EXPECT_NE(fname.rfind(".dat"), string_view::npos);
    }
    EXPECT_FALSE(created_path.exists());
}

TEST_F(TempFileTest, CreateTempFileFactoryDefaultArgs) {
    path created_path;
    {
        auto tf = temp_file::create();
        EXPECT_TRUE(tf.file().is_opened());
        EXPECT_EQ(tf.policy(), temp_file::delete_policy::auto_delete);
        created_path = tf.file().file_path();
    }
    EXPECT_FALSE(created_path.exists());
}

TEST_F(TempFileTest, CleanupAllTempFiles) {
    path path1;
    path path2;
    path path3;
    {
        temp_file tf1("all_cleanup_1", ".tmp", file_creation::create_force, temp_file::delete_policy::auto_delete);
        temp_file tf2("all_cleanup_2", ".tmp", file_creation::create_force, temp_file::delete_policy::auto_delete);
        temp_file tf3("all_cleanup_3", ".tmp", file_creation::create_force, temp_file::delete_policy::keep_on_exit);

        path1 = tf1.file().file_path();
        path2 = tf2.file().file_path();
        path3 = tf3.file().file_path();

        EXPECT_TRUE(path1.exists());
        EXPECT_TRUE(path2.exists());
        EXPECT_TRUE(path3.exists());

        tf1.file().close();
        tf2.file().close();
        temp_file::cleanup_all();

        EXPECT_FALSE(path1.exists());
        EXPECT_FALSE(path2.exists());
        EXPECT_TRUE(path3.exists());
    }
    filesystem::remove(path3);
}

TEST_F(TempFileTest, CleanupAllTempFilesRegistryCleared) {
    path tf_path;
    {
        temp_file tf("registry_clear", ".tmp");
        tf_path = tf.file().file_path();
        EXPECT_TRUE(tf_path.exists());
    }
    EXPECT_FALSE(tf_path.exists());

    path second_path;
    {
        temp_file tf("registry_clear_2", ".tmp");
        second_path = tf.file().file_path();
        EXPECT_TRUE(second_path.exists());
    }
    EXPECT_FALSE(second_path.exists());
}

TEST_F(TempFileTest, RegisterForCleanup) {
    auto custom_path = test_dir_ / path("custom_cleanup.txt");
    filesystem::create_and_write(custom_path, "custom");

    temp_file::register_for_cleanup(custom_path);
    EXPECT_TRUE(custom_path.exists());

    temp_file::cleanup_all();
    EXPECT_FALSE(custom_path.exists());
}

TEST_F(TempFileTest, RegisterForCleanupDuplicate) {
    auto custom_path = test_dir_ / path("dup_cleanup.txt");
    filesystem::create_and_write(custom_path, "duplicate");

    temp_file::register_for_cleanup(custom_path);
    temp_file::register_for_cleanup(custom_path);

    temp_file::cleanup_all();
    EXPECT_FALSE(custom_path.exists());
}

TEST_F(TempFileTest, UniqueFileNames) {
    path path1;
    path path2;
    path path3;
    {
        temp_file tf1("unique", ".tmp");
        temp_file tf2("unique", ".tmp");
        temp_file tf3("unique", ".tmp");

        path1 = tf1.file().file_path();
        path2 = tf2.file().file_path();
        path3 = tf3.file().file_path();

        EXPECT_NE(path1, path2);
        EXPECT_NE(path2, path3);
        EXPECT_NE(path1, path3);
    }
}

TEST_F(TempFileTest, FileOperationsOnTempFile) {
    path p;
    {
        temp_file tf("fileops", ".txt", file_creation::create_force, temp_file::delete_policy::keep_on_exit);
        tf.file().write("line1\n");
        tf.file().write("line2\n");
        tf.file().write("line3");
        tf.file().flush();
        p = tf.file().file_path();
    }
    {
        file reader(p, false, file_access::read, file_shared::share_read);
        auto lines = reader.read_lines();
        ASSERT_EQ(lines.size(), 3);
        EXPECT_EQ(lines[0], "line1");
        EXPECT_EQ(lines[1], "line2");
        EXPECT_EQ(lines[2], "line3");
    }
}

TEST_F(TempFileTest, TempFileAppend) {
    path tf_path;
    {
        temp_file tf("append_test", ".txt");
        tf_path = tf.file().file_path();
        tf.file().write("first part", 10);
    }
    EXPECT_FALSE(tf_path.exists());
}

TEST_F(TempFileTest, TempFileSeekAndWrite) {
    path p;
    {
        temp_file tf("seek_write", ".txt", file_creation::create_force, temp_file::delete_policy::keep_on_exit);
        tf.file().write("0123456789");
        ignore = tf.file().seek(5, file_pointer::begin);
        tf.file().write("ABCDE");
        tf.file().flush();
        p = tf.file().file_path();
    }
    {
        file reader(p);
        EXPECT_EQ(reader.read(), "01234ABCDE");
    }
}

TEST_F(TempFileTest, MoveConstructorPreservesContent) {
    path tf_path;
    {
        temp_file tf1("move_content", ".txt");
        tf1.file().write("preserved content", 17);
        tf1.file().flush();
        tf_path = tf1.file().file_path();

        temp_file tf2(move(tf1));
        tf2.file().seek(0, file_pointer::begin);
        EXPECT_EQ(tf2.file().read(), "preserved content");
    }
    EXPECT_FALSE(tf_path.exists());
}

TEST_F(TempFileTest, CleanupOnAlreadyDeletedFile) {
    path tf_path;
    {
        temp_file tf("early_delete", ".tmp");
        tf_path = tf.file().file_path();
    }
    {
        filesystem::remove(tf_path);
        EXPECT_FALSE(tf_path.exists());
    }
}

TEST_F(TempFileTest, CleanupOnAlreadyDeletedFileManual) {
    path tf_path;
    {
        temp_file tf("early_delete_manual", ".tmp", file_creation::create_force,
                     temp_file::delete_policy::manual_delete);
        tf_path = tf.file().file_path();
        filesystem::remove(tf_path);
    }
}

TEST_F(TempFileTest, CleanupAllTempFilesAfterManualDelete) {
    path tf_path;
    {
        temp_file tf("pre_deleted", ".tmp");
        tf_path = tf.file().file_path();
        filesystem::remove(tf_path);
    }

    temp_file::cleanup_all();
}

TEST_F(TempFileTest, TempFileInSubdirectory) {
    auto subdir = test_dir_ / path("subdir_for_temp");
    filesystem::create_directories(subdir);

    auto existing = subdir / path("nested_temp.txt");
    filesystem::create_and_write(existing, "nested");

    {
        temp_file tf(existing);
        EXPECT_TRUE(tf.file().is_opened());
        EXPECT_TRUE(existing.exists());
    }
    EXPECT_FALSE(existing.exists());
}

TEST_F(TempFileTest, NoOrphanedTempFilesLeftInTempDirectory) {
    const string_view prefix = "nf_leak_probe_";
    const path temp_dir = path::temp_directory_path();
    for (const auto& f: temp_dir.child_files()) {
        if (f.filename().find(prefix) != string_view::npos) {
            filesystem::remove(f);
        }
    }

    path last;
    for (int i = 0; i < 3; ++i) {
        {
            temp_file tf(prefix, ".tmp");
            last = tf.file().file_path();
            EXPECT_TRUE(last.exists());
        }
        EXPECT_FALSE(last.exists());
    }

    size_t leftovers = 0;
    for (const auto& f: temp_dir.child_files()) {
        if (f.filename().find(prefix) != string_view::npos) {
            ++leftovers;
        }
    }
    EXPECT_EQ(leftovers, 0u);
}

TEST_F(TempFileTest, ExistingPathMissingThrows) {
    const path missing = test_dir_ / path("does_not_exist.tmp");
    EXPECT_THROW(temp_file invalid(missing), system_exception);
}

TEST_F(TempFileTest, ConstructorThrowsWhenAllAttemptsFail) {
    EXPECT_THROW(temp_file failed("never_created", ".tmp", file_creation::open_exist), system_exception);
}

TEST_F(TempFileTest, CleanupAllRemovesRegisteredDirectories) {
    const path directory = test_dir_ / path("registered_dir");
    ASSERT_TRUE(filesystem::create_directories(directory / path("child")));
    ASSERT_TRUE(filesystem::create_and_write(directory / path("child") / path("file.txt"), "x"));
    temp_file::register_for_cleanup(directory);
    EXPECT_TRUE(directory.exists());
    temp_file::cleanup_all();
    EXPECT_FALSE(directory.exists());
}

TEST_F(TempFileTest, ReplacedPathWithDirectoryIsRemovedRecursively) {
    const path target = test_dir_ / path("replaced_dir");
    ASSERT_TRUE(filesystem::create_and_write(target, "file"));
    {
        temp_file tf(target);
        ASSERT_TRUE(filesystem::remove(target));
        ASSERT_TRUE(filesystem::create_directories(target / path("child")));
        ASSERT_TRUE(filesystem::create_and_write(target / path("child") / path("f.txt"), "x"));
    }
    EXPECT_FALSE(target.exists());
}

TEST_F(TempFileTest, ExternalRemovalBeforeDestructionIsTolerated) {
    path target;
    {
        temp_file tf("external_remove", ".tmp");
        target = tf.file().file_path();
        ASSERT_TRUE(filesystem::remove(target));
        EXPECT_FALSE(target.exists());
    }
    EXPECT_FALSE(target.exists());
}

TEST_F(TempFileTest, ReleaseWithoutRegistrationAndManualPolicyCleanup) {
    const path target = test_dir_ / path("manual_release.tmp");
    ASSERT_TRUE(filesystem::create_and_write(target, "x"));
    {
        temp_file tf(target, temp_file::delete_policy::manual_delete);
        tf.release();
        EXPECT_EQ(tf.policy(), temp_file::delete_policy::manual_delete);
        EXPECT_TRUE(tf.file().is_opened());
    }
    EXPECT_TRUE(target.exists());
    ASSERT_TRUE(filesystem::remove(target));
}
