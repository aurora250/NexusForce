#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/file/rotating_file.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class RotatingFileTest : public ::testing::Test {
protected:
    void SetUp() override {
        directory_ = path::temp_directory_path() / path("neforce_rotating_file_test");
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
