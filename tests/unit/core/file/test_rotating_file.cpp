#include <NeForce/core/atomic/atomic.hpp>
#include <NeForce/core/exception/system_exception.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/file/rotating_file.hpp>
#include <NeForce/core/system/process.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_PLATFORM_POSIX
#    include <sys/stat.h>
#    include <unistd.h>
#elif defined(NEFORCE_PLATFORM_WINDOWS)
#    include <direct.h>
#endif
using namespace neforce;

namespace {
    int change_directory(const path& target) {
#ifdef NEFORCE_PLATFORM_WINDOWS
        return ::_chdir(target.str().data());
#else
        return ::chdir(target.str().data());
#endif
    }

    class working_directory_scope {
    public:
        explicit working_directory_scope(const path& target) :
        previous_(path::current_path()) {
            static_cast<void>(change_directory(target));
        }
        ~working_directory_scope() { static_cast<void>(change_directory(previous_)); }
        working_directory_scope(const working_directory_scope&) = delete;
        working_directory_scope& operator=(const working_directory_scope&) = delete;

    private:
        path previous_;
    };
} // namespace


class RotatingFileTest : public ::testing::Test {
protected:
    void SetUp() override {
        directory_ =
                path::temp_directory_path() / path("neforce_rotating_file_test_" + to_string(process::current_id()));
        static_cast<void>(filesystem::remove_all(directory_));
        ASSERT_TRUE(filesystem::create_directories(directory_));
    }

    void TearDown() override { static_cast<void>(filesystem::remove_all(directory_)); }

    NEFORCE_NODISCARD path test_path(const string& name) const { return directory_ / path(name); }

    NEFORCE_NODISCARD string read(const path& target) const {
        file input(target);
        return input.is_opened() ? input.read() : string();
    }

    path directory_;
};

TEST_F(RotatingFileTest, RolloverRotation) {
    const path target = test_path("data.ndjson");
    rotating_file writer(target,
                         {.max_bytes = 10, .max_files = 3, .naming = rotating_file::naming::rollover, .append = false});

    EXPECT_TRUE(writer.write("12345"));
    EXPECT_TRUE(writer.write("67890"));
    EXPECT_EQ(writer.size(), 10ULL);
    EXPECT_TRUE(writer.write("abcde"));
    EXPECT_EQ(writer.size(), 5ULL);
    EXPECT_EQ(writer.current_path().str(), target.str());
    ASSERT_TRUE(writer.flush());

    EXPECT_EQ(read(target), "abcde");
    EXPECT_EQ(read(path(target.str() + ".1")), "1234567890");
}

TEST_F(RotatingFileTest, RolloverRetention) {
    const path target = test_path("retained.ndjson");
    rotating_file writer(target,
                         {.max_bytes = 4, .max_files = 2, .naming = rotating_file::naming::rollover, .append = false});

    for (int index = 1; index <= 5; ++index) {
        const string payload = to_string(index) + "111";
        EXPECT_TRUE(writer.write(payload.view()));
    }
    ASSERT_TRUE(writer.flush());

    EXPECT_EQ(read(target), "5111");
    EXPECT_EQ(read(path(target.str() + ".1")), "4111");
    EXPECT_EQ(read(path(target.str() + ".2")), "3111");
    EXPECT_FALSE(path(target.str() + ".3").exists());
}

TEST_F(RotatingFileTest, AppendExistingFile) {
    const path target = test_path("append.ndjson");
    {
        rotating_file writer(
                target, {.max_bytes = 1024, .max_files = 1, .naming = rotating_file::naming::rollover, .append = true});
        EXPECT_TRUE(writer.write("one"));
        ASSERT_TRUE(writer.flush());
    }
    {
        rotating_file writer(
                target, {.max_bytes = 1024, .max_files = 1, .naming = rotating_file::naming::rollover, .append = true});
        EXPECT_TRUE(writer.write("two"));
        EXPECT_EQ(writer.size(), 6ULL);
        ASSERT_TRUE(writer.flush());
    }
    EXPECT_EQ(read(target), "onetwo");
}

TEST_F(RotatingFileTest, IndexedRotation) {
    const path target = test_path("indexed.ndjson");
    rotating_file writer(target,
                         {.max_bytes = 4, .max_files = 2, .naming = rotating_file::naming::indexed, .append = false});

    EXPECT_TRUE(writer.write("aaaa"));
    EXPECT_TRUE(writer.write("bbbb"));
    EXPECT_EQ(writer.current_path().str(), target.str() + ".1");
    EXPECT_TRUE(writer.write("cccc"));
    EXPECT_EQ(writer.current_path().str(), target.str() + ".2");
    EXPECT_TRUE(writer.write("dddd"));
    EXPECT_EQ(writer.current_path().str(), target.str() + ".3");
    ASSERT_TRUE(writer.flush());

    EXPECT_FALSE(target.exists());
    EXPECT_EQ(read(path(target.str() + ".1")), "bbbb");
    EXPECT_EQ(read(path(target.str() + ".2")), "cccc");
    EXPECT_EQ(read(path(target.str() + ".3")), "dddd");
}

TEST_F(RotatingFileTest, ExplicitRotate) {
    const path target = test_path("explicit.ndjson");
    rotating_file writer(
            target, {.max_bytes = 1024, .max_files = 2, .naming = rotating_file::naming::indexed, .append = false});

    EXPECT_TRUE(writer.write("a"));
    EXPECT_TRUE(writer.rotate());
    EXPECT_EQ(writer.current_path().str(), target.str() + ".1");
    EXPECT_EQ(writer.size(), 0ULL);
    EXPECT_TRUE(writer.write("b"));
    ASSERT_TRUE(writer.flush());

    EXPECT_EQ(read(target), "a");
    EXPECT_EQ(read(path(target.str() + ".1")), "b");
}

TEST_F(RotatingFileTest, ConstructorThrowsWhenParentCannotBeCreated) {
    const path blocker = test_path("blocker");
    ASSERT_TRUE(filesystem::create_and_write(blocker, "x"));
    EXPECT_THROW(rotating_file invalid(blocker / path("data.log"), {}), file_exception);
}

TEST_F(RotatingFileTest, RotatedIndicesIgnoreInvalidNamesAndRetainHighest) {
    const path target = test_path("names.ndjson");
    ASSERT_TRUE(filesystem::create_and_write(test_path("names.ndjson.1"), "one"));
    ASSERT_TRUE(filesystem::create_and_write(test_path("names.ndjson.2"), "two"));
    ASSERT_TRUE(filesystem::create_and_write(test_path("names.ndjson.3"), "three"));
    ASSERT_TRUE(filesystem::create_and_write(test_path("names.ndjson.0"), "zero"));
    ASSERT_TRUE(filesystem::create_and_write(test_path("names.ndjson."), "empty"));
    ASSERT_TRUE(filesystem::create_and_write(test_path("names.ndjson.abc"), "alpha"));
    ASSERT_TRUE(filesystem::create_and_write(test_path("names.ndjson.1234567890123"), "big"));
    ASSERT_TRUE(filesystem::create_and_write(test_path("names.ndjsonX"), "suffix"));
    ASSERT_TRUE(filesystem::create_and_write(test_path("names.ndjsonXY"), "suffix2"));
    ASSERT_TRUE(filesystem::create_and_write(test_path("names.ndjson.-1"), "negative"));
    ASSERT_TRUE(filesystem::create_and_write(test_path("zzzzzzzzzzzzzzzzzzzzzz"), "unrelated"));

    rotating_file writer(
            target, {.max_bytes = 1024, .max_files = 1, .naming = rotating_file::naming::rollover, .append = false});
    EXPECT_FALSE(path(target.str() + ".1").exists());
    EXPECT_FALSE(path(target.str() + ".2").exists());
    EXPECT_TRUE(path(target.str() + ".3").exists());
    EXPECT_TRUE(path(target.str() + ".0").exists());
    EXPECT_TRUE(path(target.str() + ".").exists());
    EXPECT_TRUE(path(target.str() + ".abc").exists());
    EXPECT_TRUE(path(target.str() + ".1234567890123").exists());
    EXPECT_TRUE(test_path("names.ndjsonX").exists());
    EXPECT_TRUE(test_path("names.ndjsonXY").exists());
    EXPECT_TRUE(test_path("names.ndjson.-1").exists());
    EXPECT_TRUE(test_path("zzzzzzzzzzzzzzzzzzzzzz").exists());
    EXPECT_TRUE(writer.write("current"));
    EXPECT_TRUE(writer.flush());
    EXPECT_EQ(read(target), "current");
}

TEST_F(RotatingFileTest, UnlimitedRolloverRetainsEveryGeneration) {
    const path target = test_path("unlimited.ndjson");
    rotating_file writer(target,
                         {.max_bytes = 3, .max_files = 0, .naming = rotating_file::naming::rollover, .append = false});
    EXPECT_TRUE(writer.write("aaa"));
    EXPECT_TRUE(writer.write("bbb"));
    EXPECT_TRUE(writer.write("ccc"));
    EXPECT_TRUE(writer.write("ddd"));
    EXPECT_EQ(writer.size(), 3ULL);
    ASSERT_TRUE(writer.flush());
    EXPECT_EQ(read(target), "ddd");
    EXPECT_EQ(read(path(target.str() + ".1")), "ccc");
    EXPECT_EQ(read(path(target.str() + ".2")), "bbb");
    EXPECT_EQ(read(path(target.str() + ".3")), "aaa");
}

TEST_F(RotatingFileTest, RolloverDropsHighIndicesAndSkipsGaps) {
    const path target = test_path("high.ndjson");
    ASSERT_TRUE(filesystem::create_and_write(test_path("high.ndjson.2"), "two"));
    ASSERT_TRUE(filesystem::create_and_write(test_path("high.ndjson.5"), "five"));
    rotating_file writer(target,
                         {.max_bytes = 2, .max_files = 2, .naming = rotating_file::naming::rollover, .append = false});

    EXPECT_TRUE(writer.write("aa"));
    ASSERT_TRUE(writer.rotate());
    EXPECT_TRUE(writer.write("bb"));
    ASSERT_TRUE(writer.flush());
    EXPECT_FALSE(path(target.str() + ".5").exists());
    EXPECT_EQ(read(target), "bb");
    EXPECT_EQ(read(path(target.str() + ".1")), "aa");
}

TEST_F(RotatingFileTest, IndexedRotationStartsAfterHighestExistingIndex) {
    const path target = test_path("gap.ndjson");
    ASSERT_TRUE(filesystem::create_and_write(test_path("gap.ndjson.5"), "five"));
    rotating_file writer(target,
                         {.max_bytes = 4, .max_files = 1, .naming = rotating_file::naming::indexed, .append = false});

    EXPECT_TRUE(writer.write("aaaa"));
    EXPECT_TRUE(writer.write("bbbb"));
    EXPECT_EQ(writer.current_path().str(), target.str() + ".6");
    EXPECT_EQ(writer.size(), 4ULL);
    ASSERT_TRUE(writer.flush());
    EXPECT_EQ(read(path(target.str() + ".6")), "bbbb");
    EXPECT_EQ(read(path(target.str() + ".5")), "five");
    EXPECT_FALSE(path(target.str() + ".1").exists());
}

TEST_F(RotatingFileTest, IndexedOpenFailureReturnsFalseAndEmptyWriteSucceeds) {
    const path target = test_path("blocked_index.ndjson");
    rotating_file writer(target,
                         {.max_bytes = 1, .max_files = 0, .naming = rotating_file::naming::indexed, .append = false});
    ASSERT_TRUE(writer.write("a"));
    ASSERT_TRUE(filesystem::remove_all(directory_));
    ASSERT_TRUE(filesystem::create_and_write(directory_, "file-blocker"));
    EXPECT_FALSE(writer.write("b"));
    EXPECT_TRUE(writer.write(""));
    ASSERT_TRUE(filesystem::remove(directory_));
    ASSERT_TRUE(filesystem::create_directories(directory_));
    EXPECT_TRUE(writer.rotate());
    EXPECT_EQ(writer.current_path().str(), target.str() + ".1");
    EXPECT_TRUE(writer.write("c"));
    ASSERT_TRUE(writer.flush());
    EXPECT_EQ(read(path(target.str() + ".1")), "c");
}

TEST_F(RotatingFileTest, RotateRecreatesMissingParentDirectory) {
    const path target = test_path("sub/data.log");
    rotating_file writer(target, {.max_bytes = 10, .max_files = 2, .naming = rotating_file::naming::rollover});
    ASSERT_TRUE(writer.write("abc"));
    ASSERT_TRUE(filesystem::remove_all(test_path("sub")));
    EXPECT_TRUE(writer.rotate());
    EXPECT_TRUE(writer.write("def"));
    ASSERT_TRUE(writer.flush());
    EXPECT_EQ(read(target), "def");
}

TEST_F(RotatingFileTest, IndexedHistoryKeepsBaseWhenRotated) {
    const path target = test_path("hist.ndjson");
    rotating_file writer(target,
                         {.max_bytes = 2, .max_files = 1, .naming = rotating_file::naming::indexed, .append = false});
    EXPECT_TRUE(writer.write("aa"));
    EXPECT_TRUE(writer.write("bb"));
    EXPECT_EQ(writer.current_path().str(), target.str() + ".1");
    EXPECT_TRUE(writer.write("cc"));
    EXPECT_EQ(writer.current_path().str(), target.str() + ".2");
    EXPECT_FALSE(target.exists());
    EXPECT_TRUE(path(target.str() + ".1").exists());
    EXPECT_TRUE(path(target.str() + ".2").exists());
    ASSERT_TRUE(writer.flush());
    EXPECT_EQ(read(path(target.str() + ".1")), "bb");
    EXPECT_EQ(read(path(target.str() + ".2")), "cc");
}

TEST_F(RotatingFileTest, DatedNamingResetsIndexOnDateChange) {
    const path target = test_path("dated.ndjson");
    string date = "2026-01-01";
    rotating_file::options options;
    options.max_bytes = 4;
    options.naming = rotating_file::naming::dated;
    options.append = false;
    options.date_provider = [&date]() { return date; };

    rotating_file writer(target, options);
    EXPECT_TRUE(writer.write("aaaa"));
    EXPECT_TRUE(writer.write("bbbb"));
    EXPECT_EQ(writer.current_path().str(), target.str() + ".2026-01-01.1");

    date = "2026-01-02";
    EXPECT_TRUE(writer.rotate());
    EXPECT_EQ(writer.current_path().str(), target.str() + ".2026-01-02");
    EXPECT_TRUE(writer.write("cccc"));
    EXPECT_TRUE(writer.write("dddd"));
    EXPECT_EQ(writer.current_path().str(), target.str() + ".2026-01-02.1");
    ASSERT_TRUE(writer.flush());

    EXPECT_EQ(read(path(target.str() + ".2026-01-01")), "aaaa");
    EXPECT_EQ(read(path(target.str() + ".2026-01-01.1")), "bbbb");
    EXPECT_EQ(read(path(target.str() + ".2026-01-02")), "cccc");
    EXPECT_EQ(read(path(target.str() + ".2026-01-02.1")), "dddd");
}

TEST_F(RotatingFileTest, RotationPolicyCallbackTriggersRotation) {
    const path target = test_path("policy.ndjson");
    int calls = 0;
    bool rotate_next = false;
    rotating_file::options options;
    options.append = false;
    options.rotation_policy = [&](uint64_t, uint64_t) {
        ++calls;
        return rotate_next;
    };

    rotating_file writer(target, options);
    EXPECT_TRUE(writer.write("one"));
    EXPECT_EQ(calls, 1);
    rotate_next = true;
    EXPECT_TRUE(writer.write("two"));
    EXPECT_EQ(calls, 2);
    ASSERT_TRUE(writer.flush());
    EXPECT_EQ(read(path(target.str() + ".1")), "one");
    EXPECT_EQ(read(target), "two");
}

TEST_F(RotatingFileTest, AsyncCleanupRemovesStaleFiles) {
    const path target = test_path("async.ndjson");
    rotating_file::options options;
    options.max_bytes = 4;
    options.max_files = 1;
    options.naming = rotating_file::naming::indexed;
    options.append = false;
    options.async_cleanup = true;

    rotating_file writer(target, options);
    EXPECT_TRUE(writer.write("aaaa"));
    EXPECT_TRUE(writer.write("bbbb"));
    EXPECT_TRUE(writer.write("cccc"));
    for (int attempt = 0; attempt < 200 && target.exists(); ++attempt) {
        this_thread::sleep_for(5_ms);
    }
    EXPECT_FALSE(target.exists());
    EXPECT_TRUE(path(target.str() + ".1").exists());
    EXPECT_TRUE(path(target.str() + ".2").exists());
}

#ifdef NEFORCE_PLATFORM_POSIX
TEST_F(RotatingFileTest, CleanupErrorHandlerReceivesFailure) {
    if (::geteuid() == 0) {
        GTEST_SKIP() << "permission checks are bypassed for root";
        return;
    }
    const path target = test_path("cleanup_error.ndjson");
    const path old_file(target.str() + ".1");
    ASSERT_TRUE(filesystem::create_and_write(old_file, "old"));
    ASSERT_TRUE(filesystem::create_and_write(target, "current"));
    ASSERT_EQ(::chmod(directory_.str().data(), 0555), 0);

    bool called = false;
    bool async_flag = true;
    path failed;
    rotating_file::options options;
    options.max_files = 1;
    options.max_files_includes_current = true;
    options.cleanup_error_handler = [&](const path& target_path, bool async) {
        called = true;
        async_flag = async;
        failed = target_path;
    };
    {
        rotating_file writer(target, options);
    }
    ASSERT_EQ(::chmod(directory_.str().data(), 0755), 0);
    EXPECT_TRUE(called);
    EXPECT_FALSE(async_flag);
    EXPECT_EQ(failed.absolute().str(), old_file.absolute().str());
}
#endif

TEST_F(RotatingFileTest, DatedNamingWithoutDateUsesIndexedNames) {
    const path target = test_path("dated_empty.ndjson");
    rotating_file::options options;
    options.max_bytes = 4;
    options.naming = rotating_file::naming::dated;
    options.append = false;

    rotating_file writer(target, options);
    EXPECT_TRUE(writer.write("aaaa"));
    EXPECT_EQ(writer.current_path().str(), target.str());
    EXPECT_TRUE(writer.write("bbbb"));
    EXPECT_EQ(writer.current_path().str(), target.str() + ".1");
    EXPECT_TRUE(writer.write("cccc"));
    EXPECT_EQ(writer.current_path().str(), target.str() + ".2");
    ASSERT_TRUE(writer.flush());
    EXPECT_EQ(read(path(target.str() + ".1")), "bbbb");
    EXPECT_EQ(read(path(target.str() + ".2")), "cccc");
}

TEST_F(RotatingFileTest, DatedNamingMaxFilesIncludesCurrent) {
    const path target = test_path("dated_retention.ndjson");
    const string date = "2026-02-03";
    const path old_date(path(target.str() + ".2020-01-01"));
    const path old_date_index(path(target.str() + ".2020-01-01.1"));
    const path old_current(path(target.str() + "." + date));
    ASSERT_TRUE(filesystem::create_and_write(old_date, "old date"));
    ASSERT_TRUE(filesystem::create_and_write(old_date_index, "old date index"));
    ASSERT_TRUE(filesystem::create_and_write(old_current, "old current"));

    rotating_file::options options;
    options.naming = rotating_file::naming::dated;
    options.max_files = 1;
    options.max_files_includes_current = true;
    options.append = true;
    options.date_provider = [&date]() { return date; };
    rotating_file writer(target, options);
    ASSERT_TRUE(writer.write("new current"));
    ASSERT_TRUE(writer.flush());
    EXPECT_FALSE(old_date.exists());
    EXPECT_FALSE(old_date_index.exists());
    EXPECT_EQ(read(old_current), "old currentnew current");
}

TEST_F(RotatingFileTest, DatedNamingAppendRotatedFile) {
    const path target = test_path("dated_append.ndjson");
    const string date = "2026-02-03";
    const path rotated(path(target.str() + "." + date + ".1"));
    ASSERT_TRUE(filesystem::create_and_write(rotated, "old"));
    rotating_file::options options;
    options.max_bytes = 1;
    options.naming = rotating_file::naming::dated;
    options.append = true;
    options.append_rotated = true;
    options.date_provider = [&date]() { return date; };
    rotating_file writer(target, options);
    EXPECT_TRUE(writer.write("a"));
    EXPECT_TRUE(writer.write("b"));
    EXPECT_EQ(writer.current_path().str(), rotated.str());
    ASSERT_TRUE(writer.flush());
    EXPECT_EQ(read(rotated), "oldb");
}

TEST_F(RotatingFileTest, ReopenIfMissingRecreatesFile) {
    const path target = test_path("reopen.ndjson");
    rotating_file::options options;
    options.append = true;
    options.reopen_if_missing = true;
    rotating_file writer(target, options);
    EXPECT_TRUE(writer.write("first"));
    ASSERT_TRUE(writer.flush());
    ASSERT_TRUE(filesystem::remove(target));
    EXPECT_TRUE(writer.write("second"));
    ASSERT_TRUE(writer.flush());
    EXPECT_EQ(read(target), "second");
}

TEST_F(RotatingFileTest, RotationPolicyCallbackExceptionReturnsFalse) {
    const path target = test_path("policy_throw.ndjson");
    rotating_file::options options;
    options.append = false;
    options.rotation_policy = [](uint64_t, uint64_t) -> bool {
        NEFORCE_THROW_EXCEPTION(file_exception("policy failure"));
    };
    rotating_file writer(target, options);
    EXPECT_FALSE(writer.write("payload"));
}

#ifdef NEFORCE_PLATFORM_POSIX
TEST_F(RotatingFileTest, CleanupFailureThrowsByDefault) {
    if (::geteuid() == 0) {
        GTEST_SKIP() << "permission checks are bypassed for root";
        return;
    }
    const path target = test_path("cleanup_throw.ndjson");
    const path old_file(target.str() + ".1");
    ASSERT_TRUE(filesystem::create_and_write(old_file, "old"));
    ASSERT_TRUE(filesystem::create_and_write(target, "current"));
    ASSERT_EQ(::chmod(directory_.str().data(), 0555), 0);

    bool threw = false;
    try {
        rotating_file writer(target, {.max_files = 1, .max_files_includes_current = true});
    } catch (const file_exception&) {
        threw = true;
    }
    ASSERT_EQ(::chmod(directory_.str().data(), 0755), 0);
    EXPECT_TRUE(threw);
}
#endif

TEST_F(RotatingFileTest, RetentionIgnoresMalformedRotationNames) {
    const path target = test_path("malformed.ndjson");
    const path not_prefixed = test_path("malformedX.ndjson");
    const path dot_suffix = path(target.str() + ".2020x01-01");
    const path bad_date_separator = path(target.str() + ".2020-01-01x");
    const path bad_date_index = path(target.str() + ".2020-01-01.1x");
    const path trailing_date_dot = path(target.str() + ".2020-01-01.");
    const path wrong_prefix = path(target.str() + "X");
    const path valid_old = path(target.str() + ".2020-01-01.1");
    const path short_name = test_path("x");
    const path non_digit_high = path(target.str() + ".202a-01-01");
    const path non_digit_low = path(target.str() + ".202!-01-01");
    const path suffix_low = path(target.str() + ".2020-01-01.1-");
    ASSERT_TRUE(filesystem::create_and_write(not_prefixed, "x"));
    ASSERT_TRUE(filesystem::create_and_write(dot_suffix, "x"));
    ASSERT_TRUE(filesystem::create_and_write(bad_date_separator, "x"));
    ASSERT_TRUE(filesystem::create_and_write(bad_date_index, "x"));
#ifndef NEFORCE_PLATFORM_WINDOWS
    ASSERT_TRUE(filesystem::create_and_write(trailing_date_dot, "x"));
#endif
    ASSERT_TRUE(filesystem::create_and_write(wrong_prefix, "x"));
    ASSERT_TRUE(filesystem::create_and_write(short_name, "x"));
    ASSERT_TRUE(filesystem::create_and_write(non_digit_high, "x"));
    ASSERT_TRUE(filesystem::create_and_write(non_digit_low, "x"));
    ASSERT_TRUE(filesystem::create_and_write(suffix_low, "x"));
    ASSERT_TRUE(filesystem::create_and_write(valid_old, "x"));

    rotating_file::options options;
    options.naming = rotating_file::naming::dated;
    options.max_files = 1;
    options.max_files_includes_current = true;
    rotating_file writer(target, options);
    EXPECT_TRUE(not_prefixed.exists());
    EXPECT_TRUE(dot_suffix.exists());
    EXPECT_TRUE(bad_date_separator.exists());
    EXPECT_TRUE(bad_date_index.exists());
#ifndef NEFORCE_PLATFORM_WINDOWS
    EXPECT_TRUE(trailing_date_dot.exists());
#endif
    EXPECT_TRUE(wrong_prefix.exists());
    EXPECT_TRUE(short_name.exists());
    EXPECT_TRUE(non_digit_high.exists());
    EXPECT_TRUE(non_digit_low.exists());
    EXPECT_TRUE(suffix_low.exists());
    EXPECT_FALSE(valid_old.exists());
}

TEST_F(RotatingFileTest, ConstructorThrowsWhenIntermediateParentIsFile) {
    const path blocker = test_path("nested_blocker");
    ASSERT_TRUE(filesystem::create_and_write(blocker, "x"));
    EXPECT_THROW(rotating_file invalid(blocker / path("sub") / path("data.log"), {}), file_exception);
}

TEST_F(RotatingFileTest, MaxBytesRotatesWhenWriteExceedsRemainingSpace) {
    const path target = test_path("remaining.ndjson");
    rotating_file writer(target,
                         {.max_bytes = 10, .max_files = 0, .naming = rotating_file::naming::rollover, .append = false});

    EXPECT_TRUE(writer.write("1234"));
    EXPECT_TRUE(writer.write("1234567"));
    EXPECT_EQ(writer.size(), 7ULL);
    ASSERT_TRUE(writer.flush());
    EXPECT_EQ(read(target), "1234567");
    EXPECT_EQ(read(path(target.str() + ".1")), "1234");
}

TEST_F(RotatingFileTest, RolloverDirectoryDestinationFailsRename) {
    const path target = test_path("dir_destination.ndjson");
    const path first = path(target.str() + ".1");
    const path second = path(target.str() + ".2");
    ASSERT_TRUE(filesystem::create_and_write(first, "one"));
    ASSERT_TRUE(filesystem::create_and_write(second / path("child") / path("f.txt"), "x"));

    rotating_file writer(
            target, {.max_bytes = 1024, .max_files = 2, .naming = rotating_file::naming::rollover, .append = false});
    EXPECT_TRUE(writer.write("current"));
    EXPECT_FALSE(writer.rotate());
    EXPECT_TRUE(first.exists());
    EXPECT_EQ(read(first), "one");
    EXPECT_TRUE(second.is_directory());
}

TEST_F(RotatingFileTest, RolloverBlockingFirstDirectoryFailsAndKeepsBase) {
    const path target = test_path("blocking_first.ndjson");
    const path first = path(target.str() + ".1");
    ASSERT_TRUE(filesystem::create_and_write(first / path("child") / path("f.txt"), "x"));

    rotating_file writer(
            target, {.max_bytes = 1024, .max_files = 1, .naming = rotating_file::naming::rollover, .append = false});
    EXPECT_TRUE(writer.write("a"));
    EXPECT_FALSE(writer.rotate());
    EXPECT_TRUE(first.is_directory());
    EXPECT_EQ(read(target), "a");
}

TEST_F(RotatingFileTest, RolloverOpenFailureAfterRotationReturnsFalse) {
    const path target = test_path("rollover_open_failure.ndjson");
    rotating_file writer(
            target, {.max_bytes = 1024, .max_files = 0, .naming = rotating_file::naming::rollover, .append = false});
    ASSERT_TRUE(writer.write("a"));
    ASSERT_TRUE(writer.flush());
    ASSERT_TRUE(filesystem::remove_all(directory_));
    ASSERT_TRUE(filesystem::create_and_write(directory_, "blocker"));

    EXPECT_FALSE(writer.rotate());
    EXPECT_FALSE(writer.flush());
}

TEST_F(RotatingFileTest, WriteReopensClosedFileAfterFailedRotation) {
    const path target = test_path("reopen_closed.ndjson");
    rotating_file writer(target,
                         {.max_bytes = 1, .max_files = 0, .naming = rotating_file::naming::indexed, .append = false});
    ASSERT_TRUE(writer.write("a"));
    ASSERT_TRUE(filesystem::remove_all(directory_));
    ASSERT_TRUE(filesystem::create_and_write(directory_, "file-blocker"));

    EXPECT_FALSE(writer.write("b"));
    EXPECT_FALSE(writer.write("c"));
    EXPECT_FALSE(writer.flush());
    ASSERT_TRUE(filesystem::remove(directory_));
    ASSERT_TRUE(filesystem::create_directories(directory_));
    EXPECT_TRUE(writer.write("d"));
    ASSERT_TRUE(writer.flush());
    EXPECT_EQ(read(target), "d");
}

TEST_F(RotatingFileTest, RotationPolicyFailureReturnsFalse) {
    const path target = test_path("policy_rotate_failure.ndjson");
    bool rotate_next = false;
    rotating_file::options options;
    options.append = false;
    options.rotation_policy = [&](uint64_t, uint64_t) { return rotate_next; };
    rotating_file writer(target, options);
    ASSERT_TRUE(writer.write("seed"));
    ASSERT_TRUE(filesystem::remove_all(directory_));
    ASSERT_TRUE(filesystem::create_and_write(directory_, "blocker"));
    rotate_next = true;

    EXPECT_FALSE(writer.write("next"));
}

TEST_F(RotatingFileTest, ReopenIfMissingFailureReturnsFalse) {
    const path target = test_path("reopen_failure.ndjson");
    rotating_file::options options;
    options.append = true;
    options.reopen_if_missing = true;
    rotating_file writer(target, options);
    ASSERT_TRUE(writer.write("first"));
    ASSERT_TRUE(writer.flush());
    ASSERT_TRUE(filesystem::remove_all(directory_));
    ASSERT_TRUE(filesystem::create_and_write(directory_, "blocker"));

    EXPECT_FALSE(writer.write("second"));
}

TEST_F(RotatingFileTest, IndexedRotationHandlesDuplicateNumericSuffixes) {
    const path target = test_path("indexed_duplicate.ndjson");
    ASSERT_TRUE(filesystem::create_and_write(path(target.str() + ".1"), "one"));
    ASSERT_TRUE(filesystem::create_and_write(path(target.str() + ".01"), "leading"));

    rotating_file writer(target,
                         {.max_bytes = 1, .max_files = 0, .naming = rotating_file::naming::indexed, .append = false});
    EXPECT_TRUE(writer.write("a"));
    EXPECT_TRUE(writer.write("b"));
    EXPECT_EQ(writer.current_path().str(), target.str() + ".2");
    ASSERT_TRUE(writer.flush());
    EXPECT_EQ(read(target), "a");
    EXPECT_EQ(read(path(target.str() + ".2")), "b");
    EXPECT_EQ(read(path(target.str() + ".1")), "one");
    EXPECT_EQ(read(path(target.str() + ".01")), "leading");
}

TEST_F(RotatingFileTest, RolloverHandlesDuplicateNumericSuffixes) {
    const path target = test_path("rollover_duplicate.ndjson");
    ASSERT_TRUE(filesystem::create_and_write(path(target.str() + ".1"), "one"));
    ASSERT_TRUE(filesystem::create_and_write(path(target.str() + ".01"), "leading"));

    rotating_file writer(
            target, {.max_bytes = 1024, .max_files = 0, .naming = rotating_file::naming::rollover, .append = false});
    EXPECT_TRUE(writer.write("a"));
    EXPECT_TRUE(writer.rotate());
    EXPECT_TRUE(writer.write("b"));
    ASSERT_TRUE(writer.flush());
    EXPECT_EQ(read(target), "b");
    EXPECT_EQ(read(path(target.str() + ".1")), "a");
    EXPECT_EQ(read(path(target.str() + ".2")), "one");
    EXPECT_EQ(read(path(target.str() + ".01")), "leading");
}

TEST_F(RotatingFileTest, RolloverReplacesUnindexedSuccessor) {
    const path target = test_path("rollover_successor.ndjson");
    const path indexed = path(target.str() + ".10000000009");
    const path successor = path(target.str() + ".10000000010");
    ASSERT_TRUE(filesystem::create_and_write(indexed, "old"));
    ASSERT_TRUE(filesystem::create_and_write(successor, "stale"));

    rotating_file writer(
            target, {.max_bytes = 1024, .max_files = 0, .naming = rotating_file::naming::rollover, .append = false});
    ASSERT_TRUE(writer.write("current"));
    EXPECT_TRUE(writer.rotate());
    ASSERT_TRUE(writer.write("after"));
    ASSERT_TRUE(writer.flush());
    EXPECT_FALSE(indexed.exists());
    EXPECT_EQ(read(successor), "old");
    EXPECT_EQ(read(path(target.str() + ".1")), "current");
    EXPECT_EQ(read(target), "after");
}

TEST_F(RotatingFileTest, IndexedCleanupToleratesMissingBase) {
    const path target = test_path("indexed_missing_base.ndjson");
    rotating_file writer(target,
                         {.max_bytes = 1, .max_files = 1, .naming = rotating_file::naming::indexed, .append = false});
    ASSERT_TRUE(writer.write("a"));
    ASSERT_TRUE(writer.write("b"));
    ASSERT_EQ(writer.current_path().str(), target.str() + ".1");
    ASSERT_TRUE(filesystem::remove(target));

    EXPECT_TRUE(writer.write("c"));
    EXPECT_EQ(writer.current_path().str(), target.str() + ".2");
    ASSERT_TRUE(writer.flush());
    EXPECT_FALSE(target.exists());
    EXPECT_EQ(read(path(target.str() + ".1")), "b");
    EXPECT_EQ(read(path(target.str() + ".2")), "c");
}

TEST_F(RotatingFileTest, IndexedReopenAfterFailedRotationAtNonZeroIndex) {
    const path target = test_path("indexed_reopen.ndjson");
    rotating_file writer(target,
                         {.max_bytes = 1, .max_files = 0, .naming = rotating_file::naming::indexed, .append = false});
    ASSERT_TRUE(writer.write("a"));
    ASSERT_TRUE(writer.write("b"));
    ASSERT_TRUE(writer.flush());
    ASSERT_EQ(writer.current_path().str(), target.str() + ".1");
    ASSERT_TRUE(filesystem::remove_all(directory_));
    ASSERT_TRUE(filesystem::create_and_write(directory_, "file-blocker"));

    EXPECT_FALSE(writer.write("c"));
    EXPECT_FALSE(writer.write("d"));
    ASSERT_TRUE(filesystem::remove(directory_));
    ASSERT_TRUE(filesystem::create_directories(directory_));
    EXPECT_TRUE(writer.write("e"));
    ASSERT_TRUE(writer.flush());
    EXPECT_EQ(writer.current_path().str(), target.str() + ".1");
    EXPECT_EQ(read(path(target.str() + ".1")), "e");
}

TEST_F(RotatingFileTest, DatedRetentionWithoutIncludingCurrent) {
    const path target = test_path("dated_exclusive.ndjson");
    const string date = "2026-02-03";
    const path old_date(path(target.str() + ".2020-01-01"));
    const path old_date_index(path(target.str() + ".2020-01-01.1"));
    ASSERT_TRUE(filesystem::create_and_write(old_date, "old date"));
    ASSERT_TRUE(filesystem::create_and_write(old_date_index, "old date index"));

    rotating_file::options options;
    options.max_files = 1;
    options.naming = rotating_file::naming::dated;
    options.append = true;
    options.date_provider = [&date]() { return date; };
    rotating_file writer(target, options);
    ASSERT_TRUE(writer.write("x"));
    ASSERT_TRUE(writer.flush());
    EXPECT_FALSE(old_date.exists());
    EXPECT_TRUE(old_date_index.exists());
    EXPECT_EQ(read(path(target.str() + "." + date)), "x");
}

TEST_F(RotatingFileTest, RelativePathUsesCurrentDirectory) {
    working_directory_scope guard(directory_);
    rotating_file writer(path("relative.log"),
                         {.max_bytes = 2, .max_files = 1, .naming = rotating_file::naming::rollover, .append = false});
    ASSERT_TRUE(writer.write("aa"));
    ASSERT_TRUE(writer.write("bb"));
    ASSERT_TRUE(writer.flush());
    EXPECT_EQ(read(path("relative.log")), "bb");

    const string date = "2026-01-01";
    rotating_file::options dated_options;
    dated_options.max_files = 1;
    dated_options.naming = rotating_file::naming::dated;
    dated_options.append = false;
    dated_options.date_provider = [&date]() { return date; };
    rotating_file dated_writer(path("relative_dated.log"), dated_options);
    ASSERT_TRUE(dated_writer.write("x"));
    ASSERT_TRUE(dated_writer.flush());
    EXPECT_EQ(read(path("relative_dated.log." + date)), "x");
}

TEST_F(RotatingFileTest, DatedRotationFailsWhenParentBlocked) {
    const path target = test_path("dated_blocked.ndjson");
    const string date = "2026-01-01";
    rotating_file::options options;
    options.naming = rotating_file::naming::dated;
    options.append = false;
    options.date_provider = [&date]() { return date; };
    rotating_file writer(target, options);
    ASSERT_TRUE(writer.write("a"));
    ASSERT_TRUE(filesystem::remove_all(directory_));
    ASSERT_TRUE(filesystem::create_and_write(directory_, "blocker"));

    EXPECT_FALSE(writer.rotate());
    EXPECT_FALSE(writer.flush());
}

TEST_F(RotatingFileTest, SyncCleanupSkipsDanglingSymlink) {
#ifdef NEFORCE_PLATFORM_POSIX
    const path target = test_path("dangling.ndjson");
    const path missing = test_path("missing_target");
    const path first = path(target.str() + ".1");
    const path second = path(target.str() + ".2");
    ASSERT_EQ(::symlink(missing.str().data(), first.str().data()), 0);
    ASSERT_EQ(::symlink(missing.str().data(), second.str().data()), 0);

    rotating_file writer(
            target, {.max_bytes = 1024, .max_files = 1, .naming = rotating_file::naming::rollover, .append = false});
    EXPECT_TRUE(writer.write("current"));
    ASSERT_TRUE(writer.flush());
    struct ::stat st{};
    EXPECT_EQ(::lstat(first.str().data(), &st), 0);
    EXPECT_EQ(::lstat(second.str().data(), &st), 0);
    EXPECT_EQ(read(target), "current");
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(RotatingFileTest, FlushFailureAndShortWriteOnFullDevice) {
#ifdef NEFORCE_PLATFORM_POSIX
    const path full("/dev/full");
    if (!full.exists()) {
        GTEST_SKIP() << "/dev/full is unavailable";
        return;
    }
    rotating_file writer(full, {.max_files = 0, .append = false});
    EXPECT_TRUE(writer.write("abc"));
    EXPECT_FALSE(writer.flush());
    string payload;
    payload.append(40000, 'x');
    EXPECT_FALSE(writer.write(payload.view()));
    EXPECT_FALSE(writer.flush());
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(RotatingFileTest, CleanupHandlerExceptionPropagatesSynchronously) {
#ifdef NEFORCE_PLATFORM_POSIX
    if (::geteuid() == 0) {
        GTEST_SKIP() << "permission checks are bypassed for root";
        return;
    }
    const path target = test_path("handler_throws.ndjson");
    const path old_file(target.str() + ".1");
    ASSERT_TRUE(filesystem::create_and_write(old_file, "old"));
    ASSERT_TRUE(filesystem::create_and_write(target, "current"));
    ASSERT_EQ(::chmod(directory_.str().data(), 0555), 0);

    rotating_file::options options;
    options.max_files = 1;
    options.max_files_includes_current = true;
    options.cleanup_error_handler = [](const path&, bool) {
        NEFORCE_THROW_EXCEPTION(file_exception("cleanup handler failure"));
    };
    bool threw = false;
    try {
        rotating_file writer(target, options);
    } catch (const file_exception&) {
        threw = true;
    }
    ASSERT_EQ(::chmod(directory_.str().data(), 0755), 0);
    EXPECT_TRUE(threw);
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(RotatingFileTest, RolloverUnlimitedRenameFailureReturnsFalse) {
#ifdef NEFORCE_PLATFORM_POSIX
    if (::geteuid() == 0) {
        GTEST_SKIP() << "permission checks are bypassed for root";
        return;
    }
    const path target = test_path("unlimited_rename.ndjson");
    ASSERT_TRUE(filesystem::create_and_write(path(target.str() + ".1"), "old"));
    rotating_file writer(
            target, {.max_bytes = 1024, .max_files = 0, .naming = rotating_file::naming::rollover, .append = false});
    ASSERT_TRUE(writer.write("a"));
    ASSERT_TRUE(writer.flush());
    ASSERT_EQ(::chmod(directory_.str().data(), 0555), 0);
    const bool rotated = writer.rotate();
    ASSERT_EQ(::chmod(directory_.str().data(), 0755), 0);
    EXPECT_FALSE(rotated);
    EXPECT_TRUE(path(target.str() + ".1").exists());
    EXPECT_EQ(read(target), "a");
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(RotatingFileTest, AsyncCleanupFailureWithoutHandlerContinues) {
    const path target = test_path("async_fail.ndjson");
    rotating_file::options options;
    options.max_files = 1;
    options.naming = rotating_file::naming::indexed;
    options.append = false;
    options.async_cleanup = true;
    rotating_file writer(target, options);
    ASSERT_TRUE(writer.write("a"));
    ASSERT_TRUE(writer.flush());
    ASSERT_TRUE(filesystem::remove(target));
    ASSERT_TRUE(filesystem::create_and_write(target / path("child") / path("f.txt"), "x"));
    ASSERT_TRUE(writer.rotate());
    ASSERT_TRUE(writer.write("b"));
    ASSERT_TRUE(writer.flush());
    ASSERT_TRUE(writer.rotate());
    ASSERT_TRUE(writer.write("c"));
    ASSERT_TRUE(writer.flush());
    ASSERT_TRUE(writer.rotate());

    const path stale = path(target.str() + ".1");
    for (int attempt = 0; attempt < 300 && stale.exists(); ++attempt) {
        this_thread::sleep_for(5_ms);
    }
    EXPECT_FALSE(stale.exists());
    EXPECT_TRUE(target.is_directory());
    EXPECT_TRUE((target / path("child") / path("f.txt")).exists());
}

TEST_F(RotatingFileTest, AsyncCleanupHandlerFailureIsContained) {
    const path target = test_path("async_handler.ndjson");
    atomic<int> calls{0};
    atomic<bool> async_flag{false};
    rotating_file::options options;
    options.max_files = 1;
    options.naming = rotating_file::naming::indexed;
    options.append = false;
    options.async_cleanup = true;
    options.cleanup_error_handler = [&](const path&, bool async) {
        async_flag.store(async);
        if (calls.fetch_add(1) == 0) {
            NEFORCE_THROW_EXCEPTION(file_exception("async cleanup handler failure"));
        }
    };
    rotating_file writer(target, options);
    ASSERT_TRUE(writer.write("a"));
    ASSERT_TRUE(writer.flush());
    ASSERT_TRUE(filesystem::remove(target));
    ASSERT_TRUE(filesystem::create_and_write(target / path("child") / path("f.txt"), "x"));
    ASSERT_TRUE(writer.rotate());
    ASSERT_TRUE(writer.write("b"));
    ASSERT_TRUE(writer.flush());
    ASSERT_TRUE(writer.rotate());
    ASSERT_TRUE(writer.write("c"));
    ASSERT_TRUE(writer.flush());
    ASSERT_TRUE(writer.rotate());

    const path stale = path(target.str() + ".1");
    for (int attempt = 0; attempt < 400 && (stale.exists() || calls.load() < 2); ++attempt) {
        this_thread::sleep_for(5_ms);
    }
    EXPECT_GE(calls.load(), 2);
    EXPECT_TRUE(async_flag.load());
    EXPECT_FALSE(stale.exists());
    EXPECT_TRUE(target.is_directory());
}

TEST_F(RotatingFileTest, AsyncCleanupSkipsDanglingSymlinkAndContinues) {
#ifdef NEFORCE_PLATFORM_POSIX
    const path target = test_path("async_dangling.ndjson");
    rotating_file::options options;
    options.max_files = 1;
    options.naming = rotating_file::naming::indexed;
    options.append = false;
    options.async_cleanup = true;
    rotating_file writer(target, options);
    ASSERT_TRUE(writer.write("a"));
    ASSERT_TRUE(writer.flush());
    ASSERT_TRUE(filesystem::remove(target));
    const path link = path(target.str() + ".1");
    ASSERT_EQ(::symlink(test_path("absent_target").str().data(), link.str().data()), 0);
    ASSERT_TRUE(writer.rotate());
    ASSERT_TRUE(writer.write("b"));
    ASSERT_TRUE(writer.flush());
    ASSERT_TRUE(writer.rotate());
    ASSERT_TRUE(writer.write("c"));
    ASSERT_TRUE(writer.flush());
    ASSERT_TRUE(writer.rotate());

    const path stale = path(target.str() + ".2");
    for (int attempt = 0; attempt < 300 && stale.exists(); ++attempt) {
        this_thread::sleep_for(5_ms);
    }
    EXPECT_FALSE(stale.exists());
    struct ::stat st{};
    EXPECT_EQ(::lstat(link.str().data(), &st), 0);
    EXPECT_FALSE(target.exists());
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(RotatingFileTest, DatedRetentionAcceptsDatesWithNine) {
    const path target = test_path("dated_nine.ndjson");
    const string date = "2026-09-29";
    const path old_date(path(target.str() + ".2020-09-19"));
    const path old_date_index(path(target.str() + ".2020-09-19.1"));
    ASSERT_TRUE(filesystem::create_and_write(old_date, "old date"));
    ASSERT_TRUE(filesystem::create_and_write(old_date_index, "old date index"));

    rotating_file::options options;
    options.max_files = 1;
    options.naming = rotating_file::naming::dated;
    options.append = true;
    options.date_provider = [&date]() { return date; };
    rotating_file writer(target, options);
    ASSERT_TRUE(writer.write("x"));
    ASSERT_TRUE(writer.flush());
    EXPECT_FALSE(old_date.exists());
    EXPECT_TRUE(old_date_index.exists());
    EXPECT_EQ(read(path(target.str() + "." + date)), "x");
}

TEST_F(RotatingFileTest, RotatedIndicesAcceptNineAndZeroDigits) {
    const path target = test_path("digits_index.ndjson");
    ASSERT_TRUE(filesystem::create_and_write(path(target.str() + ".90"), "ninety"));
    ASSERT_TRUE(filesystem::create_and_write(path(target.str() + ".89"), "eighty-nine"));
    ASSERT_TRUE(filesystem::create_and_write(path(target.str() + ".10"), "ten"));
    rotating_file writer(target,
                         {.max_bytes = 4, .max_files = 4, .naming = rotating_file::naming::indexed, .append = false});
    ASSERT_TRUE(writer.write("aaaa"));
    ASSERT_TRUE(writer.write("bbbb"));
    EXPECT_EQ(writer.current_path().str(), target.str() + ".91");
}

TEST_F(RotatingFileTest, RotatedIndicesRejectZeroSuffixes) {
    const path target = test_path("zero_index.ndjson");
    ASSERT_TRUE(filesystem::create_and_write(path(target.str() + ".0"), "zero"));
    rotating_file writer(target,
                         {.max_bytes = 2, .max_files = 1, .naming = rotating_file::naming::indexed, .append = false});
    ASSERT_TRUE(writer.write("aa"));
    ASSERT_TRUE(writer.write("bb"));
    ASSERT_TRUE(writer.flush());
    EXPECT_TRUE(target.exists());
    EXPECT_EQ(read(target), "aa");
    EXPECT_EQ(read(path(target.str() + ".1")), "bb");
}

TEST_F(RotatingFileTest, RolloverRemovesIndexAtMaxFilesBoundary) {
    const path target = test_path("rollover_boundary.ndjson");
    ASSERT_TRUE(filesystem::create_and_write(path(target.str() + ".2"), "old"));
    rotating_file writer(target,
                         {.max_bytes = 2, .max_files = 2, .naming = rotating_file::naming::rollover, .append = false});
    ASSERT_TRUE(writer.write("aa"));
    ASSERT_TRUE(writer.rotate());
    EXPECT_FALSE(path(target.str() + ".2").exists());
}

TEST_F(RotatingFileTest, DatedRetentionParsesIndicesWithZeroAndNine) {
    const path target = test_path("dated_digits.ndjson");
    const string date = "2126-12-28";
    const path active(path(target.str() + "." + date));
    const path index9(path(active.str() + ".09"));
    const path index10(path(active.str() + ".10"));
    const path index90(path(active.str() + ".90"));
    ASSERT_TRUE(filesystem::create_and_write(index9, "9"));
    ASSERT_TRUE(filesystem::create_and_write(index10, "10"));
    ASSERT_TRUE(filesystem::create_and_write(index90, "90"));

    rotating_file::options options;
    options.max_files = 1;
    options.max_files_includes_current = true;
    options.naming = rotating_file::naming::dated;
    options.append = true;
    options.date_provider = [&date]() { return date; };
    rotating_file writer(target, options);
    EXPECT_TRUE(active.exists());
    EXPECT_FALSE(index9.exists());
    EXPECT_FALSE(index10.exists());
    EXPECT_FALSE(index90.exists());
}
