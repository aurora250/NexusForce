#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/file/path_tree.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/system/process.hpp>
#include <gtest/gtest.h>
#ifndef NEFORCE_PLATFORM_WINDOWS
#    include <unistd.h>
#endif
using namespace neforce;

class PathTest : public ::testing::Test {
protected:
    void SetUp() override {
        test_dir_ = path::temp_directory_path() / path("neforce_path_test_" + to_string(process::current_id()));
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

TEST_F(PathTest, DefaultConstructor) {
    path p;
    EXPECT_TRUE(p.empty());
    EXPECT_EQ(p.str(), "");
}

TEST_F(PathTest, StringConstructor) {
    path p(string("some/path"));
    EXPECT_EQ(p.str(), "some/path");
}

TEST_F(PathTest, StringViewConstructor) {
    string_view sv = "view/path";
    path p(sv);
    EXPECT_EQ(p.str(), "view/path");
}

TEST_F(PathTest, CStrConstructor) {
    path p("cstr/path");
    EXPECT_EQ(p.str(), "cstr/path");
}

TEST_F(PathTest, CopyConstructor) {
    path p1("original");
    path p2(p1);
    EXPECT_EQ(p2.str(), "original");
}

TEST_F(PathTest, MoveConstructor) {
    path p1("moved");
    path p2(move(p1));
    EXPECT_EQ(p2.str(), "moved");
}

TEST_F(PathTest, CopyAssignment) {
    path p1("first");
    path p2("second");
    p2 = p1;
    EXPECT_EQ(p2.str(), "first");
}

TEST_F(PathTest, MoveAssignment) {
    path p1("source");
    path p2("target");
    p2 = move(p1);
    EXPECT_EQ(p2.str(), "source");
}

TEST_F(PathTest, Str) {
    path p("hello/world");
    EXPECT_EQ(p.str(), "hello/world");
}

TEST_F(PathTest, View) {
    path p("view/me");
    EXPECT_EQ(p.view(), "view/me");
}

TEST_F(PathTest, Data) {
    path p("cstring");
    EXPECT_STREQ(p.data(), "cstring");
}

TEST_F(PathTest, Empty) {
    EXPECT_TRUE(path().empty());
    EXPECT_FALSE(path("x").empty());
}

TEST_F(PathTest, BeginEnd) {
    path p("a/b/c");
    vector<string> parts;
    for (auto it = p.begin(); it != p.end(); ++it) {
        parts.push_back(*it);
    }
    ASSERT_EQ(parts.size(), 3);
    EXPECT_EQ(parts[0], "a");
    EXPECT_EQ(parts[1], "b");
    EXPECT_EQ(parts[2], "c");
}

TEST_F(PathTest, BeginEndAbsolutePath) {
    path p("/usr/local/bin");
    vector<string> parts;
    for (auto it = p.begin(); it != p.end(); ++it) {
        parts.push_back(*it);
    }
    EXPECT_EQ(parts[0], "");
    EXPECT_EQ(parts[1], "usr");
}

TEST_F(PathTest, ParentPath) {
    path p("/home/user/file.txt");
    EXPECT_EQ(p.parent_path().str(), "/home/user");

    path p2("file.txt");
    EXPECT_TRUE(p2.parent_path().empty());

    path p3("/");
    EXPECT_EQ(p3.parent_path().str(), "/");
}

TEST_F(PathTest, Filename) {
    path p("/home/user/file.txt");
    EXPECT_EQ(p.filename(), "file.txt");

    path p2("/");
    EXPECT_EQ(p2.filename(), "");
}

TEST_F(PathTest, Stem) {
    path p("/home/user/file.txt");
    EXPECT_EQ(p.stem(), "file");

    path p2("noext");
    EXPECT_EQ(p2.stem(), "noext");

    path p3(".hidden");
    EXPECT_EQ(p3.stem(), ".hidden");
}

TEST_F(PathTest, Extension) {
    path p("/home/user/file.txt");
    EXPECT_EQ(p.extension(), "txt");
}

TEST_F(PathTest, ExtensionNoExtension) {
    path p("noext");
    EXPECT_TRUE(p.extension().empty());
}

TEST_F(PathTest, ExtensionStatic) {
    EXPECT_EQ(path::extension("file.tar.gz"), "gz");
    EXPECT_EQ(path::extension("noext"), "");
    EXPECT_EQ(path::extension(".hidden"), "");
}

TEST_F(PathTest, LexicallyNormal) {
    path p("/home/user/../user/./file.txt");
    auto norm = p.lexically_normal();
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(norm.str(), "\\home\\user\\file.txt");
#else
    EXPECT_EQ(norm.str(), "/home/user/file.txt");
#endif
}

TEST_F(PathTest, LexicallyNormalRelative) {
    path p("a/b/../c/./d");
    auto norm = p.lexically_normal();
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(norm.str(), "a\\c\\d");
#else
    EXPECT_EQ(norm.str(), "a/c/d");
#endif
}

TEST_F(PathTest, LexicallyNormalEmpty) {
    path p;
    EXPECT_EQ(p.lexically_normal().str(), ".");
}

TEST_F(PathTest, Absolute) {
    path p("relative/path");
    auto abs = p.absolute();
    EXPECT_FALSE(abs.str().empty());
}

TEST_F(PathTest, AbsoluteAlreadyAbsolute) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    path p("C:\\absolute\\path");
#else
    path p("/absolute/path");
#endif
    auto abs = p.absolute();
    EXPECT_FALSE(abs.str().empty());
}

TEST_F(PathTest, Relative) {
    path base("/home/user");
    path target("/home/user/projects/test");
    auto rel = target.relative(base);
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(rel.str(), "projects\\test");
#else
    EXPECT_EQ(rel.str(), "projects/test");
#endif
}

TEST_F(PathTest, RelativeSamePath) {
    path base("/same");
    path target("/same");
    auto rel = target.relative(base);
    EXPECT_EQ(rel.str(), ".");
}

TEST_F(PathTest, CurrentPath) {
    auto cwd = path::current_path();
    EXPECT_FALSE(cwd.empty());
}

TEST_F(PathTest, TempDirectoryPath) {
    auto tmp = path::temp_directory_path();
    EXPECT_FALSE(tmp.empty());
}

TEST_F(PathTest, OperatorSlashEqualsPath) {
    path p("/home");
    p /= path("user");
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(p.str(), "/home\\user");
#else
    EXPECT_EQ(p.str(), "/home/user");
#endif
}

TEST_F(PathTest, OperatorSlashEqualsPathEmpty) {
    path p("/home");
    p /= path();
    EXPECT_EQ(p.str(), "/home");
}

TEST_F(PathTest, OperatorSlashEqualsStringView) {
    path p("/home");
    p /= string_view("user/docs");
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(p.str(), "/home\\user/docs");
#else
    EXPECT_EQ(p.str(), "/home/user/docs");
#endif
}

TEST_F(PathTest, OperatorSlashEqualsStringViewEmpty) {
    path p("/home");
    p /= string_view();
    EXPECT_EQ(p.str(), "/home");
}

TEST_F(PathTest, OperatorSlashPath) {
    path p1("/home");
    path p2("user");
    path result = p1 / p2;
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(result.str(), "/home\\user");
#else
    EXPECT_EQ(result.str(), "/home/user");
#endif
}

TEST_F(PathTest, OperatorSlashStringView) {
    path p1("/home");
    path result = p1 / string_view("user");
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(result.str(), "/home\\user");
#else
    EXPECT_EQ(result.str(), "/home/user");
#endif
}

TEST_F(PathTest, OperatorSlashHandlesSeparators) {
    path p1("/home/");
    path p2("/user");
    path result = p1 / p2;
    EXPECT_EQ(result.str(), "/home/user");
}

TEST_F(PathTest, ToTree) {
    auto dir = get_test_path("totree_test");
    filesystem::create_directories(dir / path("sub1"));
    filesystem::create_and_write(dir / path("f1.txt"), "data");
    filesystem::create_and_write(dir / path("sub1") / path("f2.txt"), "data2");

    auto tree = dir.to_tree();
    EXPECT_FALSE(tree.empty());
}

TEST_F(PathTest, Children) {
    auto dir = get_test_path("children_test");
    filesystem::create_directories(dir);
    filesystem::create_and_write(dir / path("a.txt"), "a");
    filesystem::create_and_write(dir / path("b.txt"), "b");
    filesystem::create_directories(dir / path("sub"));

    auto children = dir.children();
    EXPECT_EQ(children.size(), 3);
}

TEST_F(PathTest, ChildFiles) {
    auto dir = get_test_path("childfiles_test");
    filesystem::create_directories(dir);
    filesystem::create_and_write(dir / path("f1.txt"), "1");
    filesystem::create_and_write(dir / path("f2.txt"), "2");
    filesystem::create_directories(dir / path("sub"));

    auto files = dir.child_files();
    EXPECT_EQ(files.size(), 2);
}

TEST_F(PathTest, ChildDirs) {
    auto dir = get_test_path("childdirs_test");
    filesystem::create_directories(dir);
    filesystem::create_and_write(dir / path("f.txt"), "f");
    filesystem::create_directories(dir / path("d1"));
    filesystem::create_directories(dir / path("d2"));

    auto dirs = dir.child_dirs();
    EXPECT_EQ(dirs.size(), 2);
}

TEST_F(PathTest, Exists) {
    auto p = get_test_path("exists_test.txt");
    filesystem::create_and_write(p, "data");
    EXPECT_TRUE(p.exists());
}

TEST_F(PathTest, ExistsNonExistent) {
    auto p = get_test_path("no_exists.txt");
    EXPECT_FALSE(p.exists());
}

TEST_F(PathTest, ExistsStatic) {
    auto p = get_test_path("exists_static.txt");
    filesystem::create_and_write(p, "data");
    EXPECT_TRUE(path::exists(p.str()));
    EXPECT_FALSE(path::exists("/no/such/path/at/all"));
}

TEST_F(PathTest, IsDirectory) {
    auto p = get_test_path("is_dir");
    filesystem::create_directories(p);
    EXPECT_TRUE(p.is_directory());
}

TEST_F(PathTest, IsDirectoryFalse) {
    auto p = get_test_path("not_dir.txt");
    filesystem::create_and_write(p, "data");
    EXPECT_FALSE(p.is_directory());
}

TEST_F(PathTest, IsDirectoryStatic) {
    auto p = get_test_path("is_dir_static");
    filesystem::create_directories(p);
    EXPECT_TRUE(path::is_directory(p.str()));
}

TEST_F(PathTest, IsFile) {
    auto p = get_test_path("is_file.txt");
    filesystem::create_and_write(p, "data");
    EXPECT_TRUE(p.is_file());
}

TEST_F(PathTest, IsFileFalse) {
    auto p = get_test_path("is_file_dir");
    filesystem::create_directories(p);
    EXPECT_FALSE(p.is_file());
}

TEST_F(PathTest, IsFileStatic) {
    auto p = get_test_path("is_file_static.txt");
    filesystem::create_and_write(p, "data");
    EXPECT_TRUE(path::is_file(p.str()));
}

TEST_F(PathTest, EqualTo) {
    path p1("/home/user");
    path p2("/home/user");
    EXPECT_TRUE(p1.equal_to(p2));
}

TEST_F(PathTest, EqualToDifferent) {
    path p1("/home/user");
    path p2("/home/admin");
    EXPECT_FALSE(p1.equal_to(p2));
}

TEST_F(PathTest, EqualToNormalized) {
    path p1("/home/../home/user");
    path p2("/home/user");
    EXPECT_TRUE(p1.equal_to(p2));
}

TEST_F(PathTest, LessThan) {
    path p1("a");
    path p2("b");
    EXPECT_TRUE(p1.less_than(p2));
    EXPECT_FALSE(p2.less_than(p1));
}

TEST_F(PathTest, ToHash) {
    path p1("/home/user");
    path p2("/home/user");
    EXPECT_EQ(p1.to_hash(), p2.to_hash());
}

TEST_F(PathTest, ToHashDifferent) {
    path p1("/home/user");
    path p2("/home/admin");
    EXPECT_NE(p1.to_hash(), p2.to_hash());
}

TEST_F(PathTest, ToString) {
    path p("/home/../home/user");
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(p.to_string(), "\\home\\user");
#else
    EXPECT_EQ(p.to_string(), "/home/user");
#endif
}

TEST_F(PathTest, OperatorStringView) {
    path p("convert/me");
    string_view sv = static_cast<string_view>(p);
    EXPECT_EQ(sv, "convert/me");
}

TEST_F(PathTest, Swap) {
    path p1("first");
    path p2("second");
    p1.swap(p2);
    EXPECT_EQ(p1.str(), "second");
    EXPECT_EQ(p2.str(), "first");
}

TEST_F(PathTest, SplitIteratorWindowsDriveLetter) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    path p("C:\\Windows\\System32");
    vector<string> parts;
    for (auto it = p.begin(); it != p.end(); ++it) {
        parts.push_back(*it);
    }
    ASSERT_GE(parts.size(), 3);
    EXPECT_EQ(parts[0], "C:");
    EXPECT_EQ(parts[1], "Windows");
    EXPECT_EQ(parts[2], "System32");
#endif
}

TEST_F(PathTest, ChildrenHiddenFilesNotIncluded) {
    auto dir = get_test_path("hidden_test");
    filesystem::create_directories(dir);
    filesystem::create_and_write(dir / path("visible.txt"), "v");
    filesystem::create_and_write(dir / path(".hidden.txt"), "h");

    auto children = dir.children(false);
    EXPECT_EQ(children.size(), 1);
}

TEST_F(PathTest, ChildrenHiddenFilesIncluded) {
    auto dir = get_test_path("hidden_include_test");
    filesystem::create_directories(dir);
    filesystem::create_and_write(dir / path("visible.txt"), "v");
    filesystem::create_and_write(dir / path(".hidden.txt"), "h");

    auto children = dir.children(true);
    EXPECT_EQ(children.size(), 2);
}

TEST_F(PathTest, SplitIteratorBeginEndEmptyPath) {
    path p;
    auto it = p.begin();
    auto end = p.end();
    EXPECT_EQ(it, end);
}

TEST_F(PathTest, SplitIteratorPostfixIncrement) {
    path p("a/b");
    auto it = p.begin();
    auto old = it++;
    EXPECT_EQ(*old, "a");
    EXPECT_EQ(*it, "b");
}

TEST_F(PathTest, SplitIteratorInequality) {
    path p("a/b");
    auto it1 = p.begin();
    auto it2 = p.begin();
    EXPECT_FALSE(it1 != it2);
    ++it1;
    EXPECT_TRUE(it1 != it2);
}

TEST_F(PathTest, LexicallyNormalDotDotBeyondRoot) {
    path p("/../../etc");
    auto norm = p.lexically_normal();
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(norm.str(), "\\etc");
#else
    EXPECT_EQ(norm.str(), "/etc");
#endif
}

TEST_F(PathTest, LexicallyNormalRelativeDotDot) {
    path p("a/../../b");
    auto norm = p.lexically_normal();
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(norm.str(), "..\\b");
#else
    EXPECT_EQ(norm.str(), "../b");
#endif
}

TEST_F(PathTest, IsAbsolute) {
    EXPECT_TRUE(path{"/tmp"}.is_absolute());
    EXPECT_FALSE(path{"tmp"}.is_absolute());
    EXPECT_FALSE(path{}.is_absolute());
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_TRUE(path{"C:\\temp"}.is_absolute());
    EXPECT_FALSE(path{"C:temp"}.is_absolute());
    EXPECT_TRUE(path{"\\\\server\\share"}.is_absolute());
#endif
}

TEST_F(PathTest, ComponentsSkipEmptySegments) {
    const auto parts = path{"/usr/local/bin"}.components();
    ASSERT_EQ(parts.size(), 3u);
    EXPECT_EQ(parts[0], string{"usr"});
    EXPECT_EQ(parts[1], string{"local"});
    EXPECT_EQ(parts[2], string{"bin"});
    EXPECT_TRUE(path{}.components().empty());
}

TEST_F(PathTest, AppendOperatorAddsSuffixWithoutSeparator) {
    path p{"archive"};
    p += ".tar.gz";
    EXPECT_EQ(p.str(), "archive.tar.gz");
    path directory{"dir"};
    directory += '/';
    EXPECT_EQ((directory / "file").str(), "dir/file");
}

TEST_F(PathTest, CanonicalAndWeaklyCanonical) {
    const path file = get_test_path("canonical.txt");
    filesystem::create_and_write(file, string{"content"});
    const path canonical = file.canonical();
    ASSERT_FALSE(canonical.empty());
    EXPECT_TRUE(canonical.is_absolute());
    EXPECT_TRUE(canonical.is_file());
    const path missing = get_test_path("missing") / path("child.txt");
    const path weak = missing.weakly_canonical();
    ASSERT_FALSE(weak.empty());
    EXPECT_TRUE(weak.is_absolute());
    EXPECT_EQ(weak.filename(), string_view{"child.txt"});
    EXPECT_EQ(weak.parent_path().filename(), string_view{"missing"});
    EXPECT_TRUE(weak.parent_path().parent_path().is_directory());
}

TEST_F(PathTest, IsWithinHandlesParentsAndPrefixSiblings) {
    const path root = test_dir_.weakly_canonical();
    const path nested = get_test_path("nested") / path("child.txt");
    filesystem::create_directories(nested.parent_path());
    EXPECT_TRUE(root.is_within(root));
    EXPECT_TRUE(nested.weakly_canonical().is_within(root));
    EXPECT_FALSE((root / path("..") / path("outside.txt")).weakly_canonical().is_within(root));
    EXPECT_FALSE(path{test_dir_.str() + "-sibling"}.weakly_canonical().is_within(root));
    EXPECT_FALSE(nested.is_within(path{}));
}

TEST_F(PathTest, CanonicalResolvesSymlinkEscapes) {
#ifdef NEFORCE_PLATFORM_POSIX
    const path outside = path::temp_directory_path() / path("neforce_path_outside_" + to_string(process::current_id()));
    filesystem::create_directories(outside);
    filesystem::create_and_write(outside / path("secret.txt"), string{"secret"});
    const path link = get_test_path("escape");
    ASSERT_EQ(::symlink(outside.data(), link.data()), 0);
    const path target = link / path("secret.txt");
    EXPECT_EQ(target.canonical(), (outside / path("secret.txt")).canonical());
    EXPECT_FALSE(target.weakly_canonical().is_within(test_dir_.weakly_canonical()));
    filesystem::remove_all(outside);
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(PathTest, ParentPathEmpty) { EXPECT_TRUE(path{}.parent_path().empty()); }

TEST_F(PathTest, FilenameEmpty) { EXPECT_TRUE(path{}.filename().empty()); }

TEST_F(PathTest, StemEmpty) {
    EXPECT_TRUE(path{}.stem().empty());
    EXPECT_TRUE(path{"/"}.stem().empty());
}

TEST_F(PathTest, ExtensionTrailingDot) {
    EXPECT_TRUE(path("file.").extension().empty());
    EXPECT_TRUE(path("dir/file.").extension().empty());
    EXPECT_TRUE(path::extension("file.").empty());
    EXPECT_EQ(path("file.tar.").stem(), "file.tar");
}

TEST_F(PathTest, LexicallyNormalBackslashSeparators) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(path("a\\b\\..\\c").lexically_normal().str(), "a\\c");
#else
    EXPECT_EQ(path("a\\b\\..\\c").lexically_normal().str(), "a/c");
#endif
}

TEST_F(PathTest, LexicallyNormalRepeatedSeparators) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(path("a//b///c").lexically_normal().str(), "a\\b\\c");
#else
    EXPECT_EQ(path("a//b///c").lexically_normal().str(), "a/b/c");
#endif
}

TEST_F(PathTest, LexicallyNormalLeadingDoubleSeparator) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(path("//a").lexically_normal().str(), "\\a");
#else
    EXPECT_EQ(path("//a").lexically_normal().str(), "/a");
#endif
}

TEST_F(PathTest, LexicallyNormalRepeatedParents) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(path("a/../../../b").lexically_normal().str(), "..\\..\\b");
#else
    EXPECT_EQ(path("a/../../../b").lexically_normal().str(), "../../b");
#endif
}

TEST_F(PathTest, LexicallyNormalAbsoluteRootCollapses) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(path("/.").lexically_normal().str(), "\\");
    EXPECT_EQ(path("/..").lexically_normal().str(), "\\");
#else
    EXPECT_EQ(path("/.").lexically_normal().str(), "/");
    EXPECT_EQ(path("/..").lexically_normal().str(), "/");
#endif
}

TEST_F(PathTest, AbsoluteEmpty) { EXPECT_TRUE(path{}.absolute().empty()); }

TEST_F(PathTest, CanonicalEmpty) { EXPECT_TRUE(path{}.canonical().empty()); }

TEST_F(PathTest, WeaklyCanonicalEmpty) { EXPECT_TRUE(path{}.weakly_canonical().empty()); }

TEST_F(PathTest, IsWithinEmptyTarget) { EXPECT_FALSE(path{}.is_within(path::temp_directory_path())); }

TEST_F(PathTest, RelativeTargetAboveDeeperBase) {
    const path base = test_dir_ / path("rel_base") / path("rel_child");
    const path target = test_dir_ / path("rel_target");
    filesystem::create_directories(base);
    filesystem::create_directories(target);
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(target.relative(base).str(), "..\\..\\rel_target");
#else
    EXPECT_EQ(target.relative(base).str(), "../../rel_target");
#endif
}

TEST_F(PathTest, CurrentExecutablePath) {
    const path executable = path::current_executable_path();
    EXPECT_FALSE(executable.empty());
    EXPECT_TRUE(executable.is_absolute());
    EXPECT_TRUE(executable.is_file());
    EXPECT_FALSE(executable.filename().empty());
}

TEST_F(PathTest, OperatorSlashEqualsPathIntoEmpty) {
    path p;
    p /= path("fresh");
    EXPECT_EQ(p.str(), "fresh");
}

TEST_F(PathTest, OperatorSlashEqualsPathCombinations) {
    path p("home");
    p /= path("user");
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(p.str(), "home\\user");
#else
    EXPECT_EQ(p.str(), "home/user");
#endif

    p = path("home");
    p /= path("/user");
    EXPECT_EQ(p.str(), "home/user");

    p = path("/home/");
    p /= path("/user");
    EXPECT_EQ(p.str(), "/home/user");

    p = path("home\\");
    p /= path("user");
    EXPECT_EQ(p.str(), "home\\user");

    p = path("home");
    p /= path("\\user");
    EXPECT_EQ(p.str(), "home\\user");
}

TEST_F(PathTest, OperatorSlashEqualsStringViewIntoEmpty) {
    path p;
    p /= string_view("fresh");
    EXPECT_EQ(p.str(), "fresh");
}

TEST_F(PathTest, OperatorSlashEqualsStringViewCombinations) {
    path p("home");
    p /= string_view("user");
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_EQ(p.str(), "home\\user");
#else
    EXPECT_EQ(p.str(), "home/user");
#endif

    p = path("home");
    p /= string_view("/user");
    EXPECT_EQ(p.str(), "home/user");

    p = path("/home/");
    p /= string_view("/user");
    EXPECT_EQ(p.str(), "/home/user");

    p = path("home\\");
    p /= string_view("user");
    EXPECT_EQ(p.str(), "home\\user");

    p = path("home");
    p /= string_view("\\user");
    EXPECT_EQ(p.str(), "home\\user");
}

TEST_F(PathTest, DirectoryQueriesOnMissingPath) {
    const path missing = get_test_path("missing_dir_for_children");
    EXPECT_TRUE(missing.children().empty());
    EXPECT_TRUE(missing.child_files().empty());
    EXPECT_TRUE(missing.child_dirs().empty());
}

TEST_F(PathTest, DirectoryQueriesOnFile) {
    const path file_path = get_test_path("file_for_children.txt");
    filesystem::create_and_write(file_path, "data");
    EXPECT_TRUE(file_path.children().empty());
    EXPECT_TRUE(file_path.child_files().empty());
    EXPECT_TRUE(file_path.child_dirs().empty());
}

TEST_F(PathTest, ComponentsWithRepeatedSeparatorsAndLongSegment) {
    const auto parts = path{"/usr//local/bin/this_is_a_very_long_component_name"}.components();
    ASSERT_EQ(parts.size(), 4u);
    EXPECT_EQ(parts[0], string{"usr"});
    EXPECT_EQ(parts[1], string{"local"});
    EXPECT_EQ(parts[2], string{"bin"});
    EXPECT_EQ(parts[3], string{"this_is_a_very_long_component_name"});
}

TEST_F(PathTest, ReleaseTransfersString) {
    path p("release/me");
    const string released = p.release();
    EXPECT_EQ(released, "release/me");
    EXPECT_TRUE(p.empty());
    EXPECT_EQ(p.str(), "");
}

TEST_F(PathTest, ClearEmptiesPath) {
    path p("clear/me");
    p.clear();
    EXPECT_TRUE(p.empty());
    EXPECT_EQ(p.str(), "");
}

TEST_F(PathTest, SplitIteratorNullPath) {
    const path::split_iterator it(static_cast<const string*>(nullptr));
    EXPECT_EQ(it, path::split_iterator{});
    EXPECT_EQ(it, path{}.end());
}

TEST_F(PathTest, SplitIteratorStartPositions) {
    path p("abc");
    EXPECT_EQ(path::split_iterator(&p.str(), 3), p.end());
    EXPECT_EQ(path::split_iterator(&p.str(), 100), p.end());

    path empty;
    EXPECT_EQ(path::split_iterator(&empty.str(), 0), empty.end());
}

TEST_F(PathTest, SplitIteratorIncrementEnd) {
    path p("a/b");
    auto it = p.end();
    auto& ref = ++it;
    EXPECT_EQ(&ref, &it);
    EXPECT_EQ(it, p.end());

    auto old = it++;
    EXPECT_EQ(old, p.end());
    EXPECT_EQ(it, p.end());
}

TEST_F(PathTest, SplitIteratorEndVersusActive) {
    path p("alpha/beta");
    auto it = p.begin();
    ++it;
    EXPECT_FALSE(p.end() == it);
    EXPECT_TRUE(p.end() != it);
    EXPECT_FALSE(it == p.end());
    EXPECT_TRUE(it != p.end());
    EXPECT_EQ(*it, "beta");
}

TEST_F(PathTest, BeginEndTrailingSeparatorDoesNotYieldExtraComponent) {
    path p("a/b/");
    vector<string> parts;
    for (auto it = p.begin(); it != p.end(); ++it) {
        parts.push_back(*it);
    }
    ASSERT_EQ(parts.size(), 2u);
    EXPECT_EQ(parts[0], "a");
    EXPECT_EQ(parts[1], "b");
}
