#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/file/path_tree.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class PathTreeTest : public ::testing::Test {
protected:
    void SetUp() override {
        test_dir_ = path::temp_directory_path() / path("neforce_pathtree_test");
        if (test_dir_.exists()) {
            filesystem::remove_all(test_dir_);
        }
        filesystem::create_directories(test_dir_);
        test_dir_ = test_dir_.canonical();

        filesystem::create_directories(test_dir_ / path("empty_dir"));
        filesystem::create_directories(test_dir_ / path("sub1"));
        filesystem::create_directories(test_dir_ / path("sub1") / path("nested"));
        filesystem::create_and_write(test_dir_ / path("file1.txt"), "content1");
        filesystem::create_and_write(test_dir_ / path("file2.txt"), "content2");
        filesystem::create_and_write(test_dir_ / path("sub1") / path("file3.txt"), "content3");
        filesystem::create_and_write(test_dir_ / path("sub1") / path("nested") / path("file4.txt"), "content4");
        filesystem::create_and_write(test_dir_ / path("data.bin"), "binary");
        filesystem::create_and_write(test_dir_ / path("sub1") / path("data.bin"), "binary2");
    }

    void TearDown() override {
        if (test_dir_.exists()) {
            filesystem::remove_all(test_dir_);
        }
    }

    path_tree scan_default() const { return path_tree::scan(test_dir_, path_tree::scan_options{}); }

    path test_dir_;
};

TEST_F(PathTreeTest, DefaultConstructor) {
    path_tree tree;
    EXPECT_TRUE(tree.empty());
    EXPECT_EQ(tree.root(), nullptr);
}

TEST_F(PathTreeTest, ConstructorWithPath) {
    path_tree tree(test_dir_);
    EXPECT_FALSE(tree.empty());
    EXPECT_NE(tree.root(), nullptr);
    EXPECT_TRUE(tree.root()->is_directory());
    EXPECT_EQ(tree.root()->get_path(), test_dir_);
}

TEST_F(PathTreeTest, ScanDefaultOptions) {
    auto tree = path_tree::scan(test_dir_, path_tree::scan_options{});
    EXPECT_FALSE(tree.empty());
    EXPECT_NE(tree.root(), nullptr);
    EXPECT_TRUE(tree.root()->is_directory());
}

TEST_F(PathTreeTest, ScanNonExistentPath) {
    path non_existent = test_dir_ / path("does_not_exist");
    auto tree = path_tree::scan(non_existent, path_tree::scan_options{});
    EXPECT_TRUE(tree.empty());
}

TEST_F(PathTreeTest, ScanMaxDepth) {
    path_tree::scan_options opts;
    opts.max_depth = 1;

    auto tree = path_tree::scan(test_dir_, opts);
    EXPECT_FALSE(tree.empty());

    auto root = tree.root();
    EXPECT_EQ(root->depth(), 0);

    for (const auto& child: root->children()) {
        EXPECT_EQ(child->depth(), 1);
        EXPECT_TRUE(child->children().empty());
    }
}

TEST_F(PathTreeTest, ScanMaxDepthZero) {
    path_tree::scan_options opts;
    opts.max_depth = 0;

    auto tree = path_tree::scan(test_dir_, opts);
    EXPECT_FALSE(tree.empty());
    EXPECT_GE(tree.size(), 1);
}

TEST_F(PathTreeTest, ScanFilesOnly) {
    path_tree::scan_options opts;
    opts.files_only = true;

    auto tree = path_tree::scan(test_dir_, opts);
    EXPECT_FALSE(tree.empty());

    auto file_paths = tree.all_file_paths();
    auto dir_paths = tree.all_dir_paths();
    EXPECT_GT(file_paths.size(), 0);

    if (tree.root()->is_directory()) {
        EXPECT_EQ(dir_paths.size(), 1);
    }
}

TEST_F(PathTreeTest, ScanDirsOnly) {
    path_tree::scan_options opts;
    opts.dirs_only = true;

    auto tree = path_tree::scan(test_dir_, opts);
    EXPECT_FALSE(tree.empty());

    tree.traverse_dfs([](const path_tree::node& n) -> path_tree::visit_result {
        if (!n.is_root()) {
            EXPECT_TRUE(n.is_directory());
        }
        return path_tree::visit_result::proceed;
    });
}

TEST_F(PathTreeTest, ScanExtensionFilter) {
    path_tree::scan_options opts;
    opts.extensions = {string("txt")};

    auto tree = path_tree::scan(test_dir_, opts);
    EXPECT_FALSE(tree.empty());

    auto txt_files = tree.find_by_extension("txt");
    auto bin_files = tree.find_by_extension("bin");

    EXPECT_GT(txt_files.size(), 0);
    for (const auto& f: txt_files) {
        EXPECT_EQ(f->get_path().extension(), "txt");
    }
}

TEST_F(PathTreeTest, ScanMultipleExtensions) {
    path_tree::scan_options opts;
    opts.extensions = {string("txt"), string("bin")};

    auto tree = path_tree::scan(test_dir_, opts);

    auto txt_files = tree.find_by_extension("txt");
    auto bin_files = tree.find_by_extension("bin");

    EXPECT_GT(txt_files.size(), 0);
    EXPECT_GT(bin_files.size(), 0);
}

TEST_F(PathTreeTest, ScanCustomFilter) {
    path_tree::scan_options opts;
    opts.custom_filter = [](const path_tree::node& n) {
        return n.get_path().filename().find("file") != string_view::npos;
    };

    auto tree = path_tree::scan(test_dir_, opts);
    EXPECT_FALSE(tree.empty());

    auto all_paths = tree.all_paths();
    for (const auto& p: all_paths) {
        if (p == test_dir_ || p == test_dir_.absolute()) {
            continue;
        }
        auto fname = p.filename();
        if (!fname.empty()) {
            EXPECT_NE(fname.find("file"), string_view::npos);
        }
    }
}

TEST_F(PathTreeTest, Empty) {
    path_tree tree;
    EXPECT_TRUE(tree.empty());

    path_tree tree2(test_dir_);
    EXPECT_FALSE(tree2.empty());
}

TEST_F(PathTreeTest, Root) {
    auto tree = scan_default();
    auto root = tree.root();
    EXPECT_NE(root, nullptr);
    EXPECT_TRUE(root->is_root());
    EXPECT_EQ(root->get_path(), test_dir_);
}

TEST_F(PathTreeTest, Size) {
    auto tree = scan_default();
    size_t s = tree.size();
    EXPECT_GT(s, 0);

    path_tree empty_tree;
    EXPECT_EQ(empty_tree.size(), 0);
}

TEST_F(PathTreeTest, MaxDepth) {
    auto tree = scan_default();
    size_t md = tree.max_depth();
    EXPECT_GE(md, 2);
}

TEST_F(PathTreeTest, MaxDepthEmptyTree) {
    path_tree tree;
    EXPECT_EQ(tree.max_depth(), 0);
}

TEST_F(PathTreeTest, Find) {
    auto tree = scan_default();
    auto target = test_dir_ / path("sub1") / path("nested") / path("file4.txt");

    auto found = tree.find(target);
    EXPECT_NE(found, nullptr);
    EXPECT_EQ(found->get_path(), target);
    EXPECT_TRUE(found->is_file());
}

TEST_F(PathTreeTest, FindDirectory) {
    auto tree = scan_default();
    auto target = test_dir_ / path("sub1") / path("nested");

    auto found = tree.find(target);
    EXPECT_NE(found, nullptr);
    EXPECT_EQ(found->get_path(), target);
    EXPECT_TRUE(found->is_directory());
}

TEST_F(PathTreeTest, FindNonExistent) {
    auto tree = scan_default();
    auto target = test_dir_ / path("no_such_file.txt");

    auto found = tree.find(target);
    EXPECT_EQ(found, nullptr);
}

TEST_F(PathTreeTest, FindEmptyTree) {
    path_tree tree;
    auto found = tree.find(test_dir_);
    EXPECT_EQ(found, nullptr);
}

TEST_F(PathTreeTest, FindAll) {
    auto tree = scan_default();
    auto results = tree.find_all("data.bin");
    EXPECT_EQ(results.size(), 2);
}

TEST_F(PathTreeTest, FindAllNoMatch) {
    auto tree = scan_default();
    auto results = tree.find_all("no_match.txt");
    EXPECT_TRUE(results.empty());
}

TEST_F(PathTreeTest, FindIf) {
    auto tree = scan_default();
    auto results = tree.find_if([](const path_tree::node& n) { return n.depth() == 2; });
    EXPECT_GT(results.size(), 0);

    for (const auto& r: results) {
        EXPECT_EQ(r->depth(), 2);
    }
}

TEST_F(PathTreeTest, FindByExtension) {
    auto tree = scan_default();
    auto results = tree.find_by_extension("txt");
    EXPECT_GT(results.size(), 0);

    for (const auto& r: results) {
        EXPECT_EQ(r->get_path().extension(), "txt");
        EXPECT_TRUE(r->is_file());
    }
}

TEST_F(PathTreeTest, FindByExtensionNoMatch) {
    auto tree = scan_default();
    auto results = tree.find_by_extension("xyz");
    EXPECT_TRUE(results.empty());
}

TEST_F(PathTreeTest, TraverseDfs) {
    auto tree = scan_default();
    size_t count = 0;
    bool found_root = false;

    tree.traverse_dfs([&](const path_tree::node& n) -> path_tree::visit_result {
        ++count;
        if (n.is_root()) {
            found_root = true;
        }
        return path_tree::visit_result::proceed;
    });

    EXPECT_GT(count, 0);
    EXPECT_TRUE(found_root);
}

TEST_F(PathTreeTest, TraverseDfsStop) {
    auto tree = scan_default();
    size_t count = 0;

    tree.traverse_dfs([&](const path_tree::node& n) -> path_tree::visit_result {
        ++count;
        if (count >= 3) {
            return path_tree::visit_result::stop;
        }
        return path_tree::visit_result::proceed;
    });

    EXPECT_EQ(count, 3);
}

TEST_F(PathTreeTest, TraverseDfsSkip) {
    auto tree = scan_default();
    size_t dir_skip_count = 0;
    size_t file_count = 0;

    tree.traverse_dfs([&](const path_tree::node& n) -> path_tree::visit_result {
        if (n.get_path().filename() == "sub1") {
            ++dir_skip_count;
            return path_tree::visit_result::skip;
        }
        if (n.is_file()) {
            ++file_count;
        }
        return path_tree::visit_result::proceed;
    });

    EXPECT_GT(dir_skip_count, 0);
    EXPECT_EQ(file_count, 3);
}

TEST_F(PathTreeTest, TraverseDfsEmptyTree) {
    path_tree tree;
    size_t count = 0;
    tree.traverse_dfs([&](const path_tree::node&) -> path_tree::visit_result {
        ++count;
        return path_tree::visit_result::proceed;
    });
    EXPECT_EQ(count, 0);
}

TEST_F(PathTreeTest, TraverseBfs) {
    auto tree = scan_default();
    size_t count = 0;
    vector<size_t> depths;

    tree.traverse_bfs([&](const path_tree::node& n) -> path_tree::visit_result {
        ++count;
        depths.push_back(n.depth());
        return path_tree::visit_result::proceed;
    });

    EXPECT_GT(count, 0);
    for (size_t i = 1; i < depths.size(); ++i) {
        EXPECT_GE(depths[i], depths[i - 1]);
    }
}

TEST_F(PathTreeTest, TraverseBfsStop) {
    auto tree = scan_default();
    size_t count = 0;

    tree.traverse_bfs([&](const path_tree::node&) -> path_tree::visit_result {
        ++count;
        if (count >= 3) {
            return path_tree::visit_result::stop;
        }
        return path_tree::visit_result::proceed;
    });

    EXPECT_EQ(count, 3);
}

TEST_F(PathTreeTest, TraverseBfsSkip) {
    auto tree = scan_default();
    size_t dir_skip_count = 0;
    size_t file_count = 0;

    tree.traverse_bfs([&](const path_tree::node& n) -> path_tree::visit_result {
        if (n.get_path().filename() == "sub1") {
            ++dir_skip_count;
            return path_tree::visit_result::skip;
        }
        if (n.is_file()) {
            ++file_count;
        }
        return path_tree::visit_result::proceed;
    });

    EXPECT_GT(dir_skip_count, 0);
    EXPECT_EQ(file_count, 3);
}

TEST_F(PathTreeTest, TraverseBfsEmptyTree) {
    path_tree tree;
    size_t count = 0;
    tree.traverse_bfs([&](const path_tree::node&) -> path_tree::visit_result {
        ++count;
        return path_tree::visit_result::proceed;
    });
    EXPECT_EQ(count, 0);
}

TEST_F(PathTreeTest, TraverseFiles) {
    auto tree = scan_default();
    size_t file_count = 0;

    tree.traverse_files([&](const path_tree::node& n) -> path_tree::visit_result {
        EXPECT_TRUE(n.is_file());
        ++file_count;
        return path_tree::visit_result::proceed;
    });

    EXPECT_GT(file_count, 0);
}

TEST_F(PathTreeTest, TraverseFilesStop) {
    auto tree = scan_default();
    size_t count = 0;

    tree.traverse_files([&](const path_tree::node&) -> path_tree::visit_result {
        ++count;
        if (count >= 2) {
            return path_tree::visit_result::stop;
        }
        return path_tree::visit_result::proceed;
    });

    EXPECT_EQ(count, 2);
}

TEST_F(PathTreeTest, TraverseDirs) {
    auto tree = scan_default();
    size_t dir_count = 0;

    tree.traverse_dirs([&](const path_tree::node& n) -> path_tree::visit_result {
        EXPECT_TRUE(n.is_directory());
        ++dir_count;
        return path_tree::visit_result::proceed;
    });

    EXPECT_GT(dir_count, 0);
}

TEST_F(PathTreeTest, TraverseDirsStop) {
    auto tree = scan_default();
    size_t count = 0;

    tree.traverse_dirs([&](const path_tree::node&) -> path_tree::visit_result {
        ++count;
        if (count >= 2) {
            return path_tree::visit_result::stop;
        }
        return path_tree::visit_result::proceed;
    });

    EXPECT_EQ(count, 2);
}

TEST_F(PathTreeTest, InsertFile) {
    path_tree tree(test_dir_);
    auto inserted = tree.insert(path("inserted_file.txt"), path_tree::node_type::file);
    EXPECT_NE(inserted, nullptr);
    EXPECT_EQ(inserted->get_path(), test_dir_ / path("inserted_file.txt"));
    EXPECT_TRUE(inserted->is_file());

    auto found = tree.find(test_dir_ / path("inserted_file.txt"));
    EXPECT_NE(found, nullptr);
}

TEST_F(PathTreeTest, InsertDirectory) {
    path_tree tree(test_dir_);
    auto inserted = tree.insert(path("inserted_dir"), path_tree::node_type::directory);
    EXPECT_NE(inserted, nullptr);
    EXPECT_EQ(inserted->get_path(), test_dir_ / path("inserted_dir"));
    EXPECT_TRUE(inserted->is_directory());

    auto found = tree.find(test_dir_ / path("inserted_dir"));
    EXPECT_NE(found, nullptr);
}

TEST_F(PathTreeTest, InsertCreatesIntermediateDirectories) {
    path_tree tree(test_dir_);
    auto new_path = path("a/b/c/file.txt");

    auto inserted = tree.insert(new_path, path_tree::node_type::file);
    EXPECT_NE(inserted, nullptr);
    EXPECT_EQ(inserted->get_path(), test_dir_ / new_path);

    auto dir_a = tree.find(test_dir_ / path("a"));
    auto dir_b = tree.find(test_dir_ / path("a/b"));
    auto dir_c = tree.find(test_dir_ / path("a/b/c"));

    EXPECT_NE(dir_a, nullptr);
    EXPECT_NE(dir_b, nullptr);
    EXPECT_NE(dir_c, nullptr);
    EXPECT_TRUE(dir_a->is_directory());
    EXPECT_TRUE(dir_b->is_directory());
    EXPECT_TRUE(dir_c->is_directory());
}

TEST_F(PathTreeTest, InsertExistingPath) {
    auto tree = scan_default();
    auto existing = path("file1.txt");

    size_t size_before = tree.size();
    auto inserted = tree.insert(existing, path_tree::node_type::file);
    size_t size_after = tree.size();

    EXPECT_NE(inserted, nullptr);
    EXPECT_EQ(size_before, size_after);
}

TEST_F(PathTreeTest, InsertEmptyTree) {
    path_tree tree;
    auto result = tree.insert(test_dir_ / path("test.txt"));
    EXPECT_EQ(result, nullptr);
}

TEST_F(PathTreeTest, Remove) {
    auto tree = scan_default();
    auto target = test_dir_ / path("file1.txt");

    EXPECT_NE(tree.find(target), nullptr);
    EXPECT_TRUE(tree.remove(target));
    EXPECT_EQ(tree.find(target), nullptr);
}

TEST_F(PathTreeTest, RemoveDirectory) {
    auto tree = scan_default();
    auto target = test_dir_ / path("sub1") / path("nested");

    EXPECT_NE(tree.find(target), nullptr);
    EXPECT_TRUE(tree.remove(target));
    EXPECT_EQ(tree.find(target), nullptr);
}

TEST_F(PathTreeTest, RemoveRoot) {
    auto tree = scan_default();
    EXPECT_TRUE(tree.remove(tree.root()->get_path()));
    EXPECT_TRUE(tree.empty());
}

TEST_F(PathTreeTest, RemoveNonExistent) {
    auto tree = scan_default();
    auto target = test_dir_ / path("no_such.txt");

    EXPECT_FALSE(tree.remove(target));
}

TEST_F(PathTreeTest, RemoveEmptyTree) {
    path_tree tree;
    EXPECT_FALSE(tree.remove(test_dir_));
}

TEST_F(PathTreeTest, Merge) {
    auto tree1 = scan_default();

    auto other_dir = test_dir_ / path("merge_other");
    filesystem::create_directories(other_dir);
    filesystem::create_and_write(other_dir / path("other_file.txt"), "other");

    auto tree2 = path_tree::scan(other_dir, path_tree::scan_options{});
    tree1.merge(tree2);

    auto found = tree1.find(other_dir / path("other_file.txt"));
    EXPECT_NE(found, nullptr);
}

TEST_F(PathTreeTest, MergeEmptyTree) {
    auto tree1 = scan_default();
    path_tree tree2;

    size_t size_before = tree1.size();
    tree1.merge(tree2);
    size_t size_after = tree1.size();

    EXPECT_EQ(size_before, size_after);
}

TEST_F(PathTreeTest, MergeIntoEmptyTree) {
    path_tree tree1;
    auto tree2 = scan_default();

    tree1.merge(tree2);
    EXPECT_FALSE(tree1.empty());
}

TEST_F(PathTreeTest, Subtree) {
    auto tree = scan_default();
    auto target = test_dir_ / path("sub1");

    auto sub = tree.subtree(target);
    EXPECT_FALSE(sub.empty());
    EXPECT_NE(sub.root(), nullptr);
    EXPECT_EQ(sub.root()->get_path(), target);

    auto nested = sub.find(target / path("nested"));
    EXPECT_NE(nested, nullptr);
}

TEST_F(PathTreeTest, SubtreeNonExistent) {
    auto tree = scan_default();
    auto target = test_dir_ / path("no_such_subtree");

    auto sub = tree.subtree(target);
    EXPECT_TRUE(sub.empty());
}

TEST_F(PathTreeTest, SubtreeEmptyTree) {
    path_tree tree;
    auto sub = tree.subtree(test_dir_);
    EXPECT_TRUE(sub.empty());
}

TEST_F(PathTreeTest, Prune) {
    auto tree = scan_default();

    auto pruned = tree.prune([](const path_tree::node& n) { return n.get_path().extension() == "txt"; });

    EXPECT_FALSE(pruned.empty());

    auto paths = pruned.all_file_paths();
    for (const auto& p: paths) {
        EXPECT_EQ(p.extension(), "txt");
    }
}

TEST_F(PathTreeTest, PruneKeepDirectoriesWithMatchingChildren) {
    auto tree = scan_default();
    auto target = test_dir_ / path("sub1") / path("nested");
    EXPECT_NE(tree.find(target), nullptr);

    auto pruned = tree.prune([](const path_tree::node& n) { return n.is_file() && n.get_path().extension() == "txt"; });

    auto nested_in_pruned = pruned.find(target);
    EXPECT_NE(nested_in_pruned, nullptr);
}

TEST_F(PathTreeTest, PruneEmptyResult) {
    auto tree = scan_default();

    auto pruned = tree.prune([](const path_tree::node&) { return false; });

    EXPECT_TRUE(pruned.empty());
}

TEST_F(PathTreeTest, PruneEmptyTree) {
    path_tree tree;
    auto pruned = tree.prune([](const path_tree::node&) { return true; });
    EXPECT_TRUE(pruned.empty());
}

TEST_F(PathTreeTest, AllPaths) {
    auto tree = scan_default();
    auto paths = tree.all_paths();

    EXPECT_GT(paths.size(), 0);
    EXPECT_EQ(paths[0], tree.root()->get_path());
}

TEST_F(PathTreeTest, AllPathsEmptyTree) {
    path_tree tree;
    auto paths = tree.all_paths();
    EXPECT_TRUE(paths.empty());
}

TEST_F(PathTreeTest, AllFilePaths) {
    auto tree = scan_default();
    auto paths = tree.all_file_paths();

    EXPECT_GT(paths.size(), 0);
    for (const auto& p: paths) {
        EXPECT_TRUE(p.is_file());
    }
}

TEST_F(PathTreeTest, AllDirPaths) {
    auto tree = scan_default();
    auto paths = tree.all_dir_paths();

    EXPECT_GT(paths.size(), 0);
    for (const auto& p: paths) {
        EXPECT_TRUE(p.is_directory());
    }
}

TEST_F(PathTreeTest, ToString) {
    auto tree = scan_default();
    auto str = tree.to_string();
    EXPECT_FALSE(str.empty());
    EXPECT_NE(str.find("file1.txt"), string::npos);
}

TEST_F(PathTreeTest, ToStringCustomIndent) {
    auto tree = scan_default();
    auto str = tree.to_string("    ");
    EXPECT_FALSE(str.empty());
    EXPECT_NE(str.find("    file1.txt"), string::npos);
}

TEST_F(PathTreeTest, ToStringEmptyTree) {
    path_tree tree;
    EXPECT_TRUE(tree.to_string().empty());
}

TEST_F(PathTreeTest, ToStringEmptyTreeCustomIndent) {
    path_tree tree;
    EXPECT_TRUE(tree.to_string("  ").empty());
}

class PathTreeNodeTest : public ::testing::Test {
protected:
    void SetUp() override {
        test_dir_ = path::temp_directory_path() / path("neforce_node_test");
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

TEST_F(PathTreeNodeTest, DefaultConstructor) {
    path_tree::node n;
    EXPECT_EQ(n.type(), path_tree::node_type::unknown);
    EXPECT_EQ(n.depth(), 0);
    EXPECT_TRUE(n.get_path().empty());
}

TEST_F(PathTreeNodeTest, Constructor) {
    path p("/test/path");
    path_tree::node n(p, path_tree::node_type::file, 3);

    EXPECT_EQ(n.get_path(), p);
    EXPECT_EQ(n.type(), path_tree::node_type::file);
    EXPECT_EQ(n.depth(), 3);
}

TEST_F(PathTreeNodeTest, GetPath) {
    path p("/some/file.txt");
    path_tree::node n(p, path_tree::node_type::file, 0);
    EXPECT_EQ(n.get_path(), p);
}

TEST_F(PathTreeNodeTest, Type) {
    path_tree::node dir_node(path("/dir"), path_tree::node_type::directory, 0);
    EXPECT_EQ(dir_node.type(), path_tree::node_type::directory);

    path_tree::node file_node(path("/file"), path_tree::node_type::file, 0);
    EXPECT_EQ(file_node.type(), path_tree::node_type::file);

    path_tree::node symlink_node(path("/link"), path_tree::node_type::symlink, 0);
    EXPECT_EQ(symlink_node.type(), path_tree::node_type::symlink);
}

TEST_F(PathTreeNodeTest, Depth) {
    path_tree::node n(path("/test"), path_tree::node_type::file, 5);
    EXPECT_EQ(n.depth(), 5);
}

TEST_F(PathTreeNodeTest, IsDirectory) {
    path_tree::node dir(path("/dir"), path_tree::node_type::directory, 0);
    EXPECT_TRUE(dir.is_directory());

    path_tree::node file(path("/file"), path_tree::node_type::file, 0);
    EXPECT_FALSE(file.is_directory());

    path_tree::node unknown(path("/unknown"), path_tree::node_type::unknown, 0);
    EXPECT_FALSE(unknown.is_directory());
}

TEST_F(PathTreeNodeTest, IsFile) {
    path_tree::node file(path("/file"), path_tree::node_type::file, 0);
    EXPECT_TRUE(file.is_file());

    path_tree::node symlink(path("/link"), path_tree::node_type::symlink, 0);
    EXPECT_TRUE(symlink.is_file());

    path_tree::node dir(path("/dir"), path_tree::node_type::directory, 0);
    EXPECT_FALSE(dir.is_file());

    path_tree::node unknown(path("/unknown"), path_tree::node_type::unknown, 0);
    EXPECT_FALSE(unknown.is_file());
}

TEST_F(PathTreeNodeTest, IsRoot) {
    path_tree::node n(path("/root"), path_tree::node_type::directory, 0);
    EXPECT_TRUE(n.is_root());
}

TEST_F(PathTreeNodeTest, IsRootWithParent) {
    auto parent = make_shared<path_tree::node>(path("/parent"), path_tree::node_type::directory, 0);
    auto child = make_shared<path_tree::node>(path("/parent/child"), path_tree::node_type::file, 1);

    parent->add_child(child);

    EXPECT_TRUE(parent->is_root());
    EXPECT_FALSE(child->is_root());
}

TEST_F(PathTreeNodeTest, IsLeaf) {
    path_tree::node n(path("/leaf"), path_tree::node_type::file, 0);
    EXPECT_TRUE(n.is_leaf());
}

TEST_F(PathTreeNodeTest, IsLeafWithChildren) {
    auto parent = make_shared<path_tree::node>(path("/parent"), path_tree::node_type::directory, 0);
    auto child = make_shared<path_tree::node>(path("/parent/child"), path_tree::node_type::file, 1);

    parent->add_child(child);

    EXPECT_FALSE(parent->is_leaf());
    EXPECT_TRUE(child->is_leaf());
}

TEST_F(PathTreeNodeTest, Parent) {
    auto parent = make_shared<path_tree::node>(path("/parent"), path_tree::node_type::directory, 0);
    auto child = make_shared<path_tree::node>(path("/parent/child"), path_tree::node_type::file, 1);

    parent->add_child(child);

    auto child_parent = child->parent();
    EXPECT_EQ(child_parent, parent);

    auto root_parent = parent->parent();
    EXPECT_EQ(root_parent, nullptr);
}

TEST_F(PathTreeNodeTest, Children) {
    auto parent = make_shared<path_tree::node>(path("/parent"), path_tree::node_type::directory, 0);
    auto child1 = make_shared<path_tree::node>(path("/parent/child1"), path_tree::node_type::file, 1);
    auto child2 = make_shared<path_tree::node>(path("/parent/child2"), path_tree::node_type::file, 1);

    parent->add_child(child1);
    parent->add_child(child2);

    const auto& children = parent->children();
    EXPECT_EQ(children.size(), 2);
    EXPECT_EQ(children[0], child1);
    EXPECT_EQ(children[1], child2);
}

TEST_F(PathTreeNodeTest, ChildCount) {
    auto parent = make_shared<path_tree::node>(path("/parent"), path_tree::node_type::directory, 0);

    EXPECT_EQ(parent->child_count(), 0);

    auto child = make_shared<path_tree::node>(path("/parent/child"), path_tree::node_type::file, 1);
    parent->add_child(child);

    EXPECT_EQ(parent->child_count(), 1);
}

TEST_F(PathTreeNodeTest, FindChild) {
    auto parent = make_shared<path_tree::node>(path("/parent"), path_tree::node_type::directory, 0);
    auto child1 = make_shared<path_tree::node>(path("/parent/file1.txt"), path_tree::node_type::file, 1);
    auto child2 = make_shared<path_tree::node>(path("/parent/file2.txt"), path_tree::node_type::file, 1);

    parent->add_child(child1);
    parent->add_child(child2);

    auto found = parent->find_child("file1.txt");
    EXPECT_EQ(found, child1);

    auto found2 = parent->find_child("file2.txt");
    EXPECT_EQ(found2, child2);

    auto not_found = parent->find_child("file3.txt");
    EXPECT_EQ(not_found, nullptr);
}

TEST_F(PathTreeNodeTest, FindChildEmpty) {
    auto parent = make_shared<path_tree::node>(path("/parent"), path_tree::node_type::directory, 0);
    auto found = parent->find_child("anything");
    EXPECT_EQ(found, nullptr);
}

TEST_F(PathTreeNodeTest, AddChild) {
    auto parent = make_shared<path_tree::node>(path("/parent"), path_tree::node_type::directory, 0);
    auto child = make_shared<path_tree::node>(path("/parent/child"), path_tree::node_type::file, 1);

    parent->add_child(child);

    EXPECT_EQ(parent->child_count(), 1);
    EXPECT_FALSE(child->is_root());
    EXPECT_EQ(child->parent(), parent);
}

TEST_F(PathTreeNodeTest, RemoveChild) {
    auto parent = make_shared<path_tree::node>(path("/parent"), path_tree::node_type::directory, 0);
    auto child1 = make_shared<path_tree::node>(path("/parent/child1"), path_tree::node_type::file, 1);
    auto child2 = make_shared<path_tree::node>(path("/parent/child2"), path_tree::node_type::file, 1);

    parent->add_child(child1);
    parent->add_child(child2);

    EXPECT_TRUE(parent->remove_child("child1"));
    EXPECT_EQ(parent->child_count(), 1);
    EXPECT_EQ(parent->find_child("child1"), nullptr);

    EXPECT_FALSE(parent->remove_child("child3"));
}

TEST_F(PathTreeNodeTest, RemoveChildEmpty) {
    auto parent = make_shared<path_tree::node>(path("/parent"), path_tree::node_type::directory, 0);
    EXPECT_FALSE(parent->remove_child("anything"));
}

TEST_F(PathTreeNodeTest, CopyConstructorDeleted) { EXPECT_FALSE(is_copy_constructible_v<path_tree::node>); }

TEST_F(PathTreeNodeTest, CopyAssignmentDeleted) { EXPECT_FALSE(is_copy_assignable_v<path_tree::node>); }

TEST_F(PathTreeNodeTest, MoveConstructor) {
    auto n1 = make_shared<path_tree::node>(path("/test"), path_tree::node_type::file, 2);
    auto n2 = make_shared<path_tree::node>(move(*n1));

    EXPECT_EQ(n2->get_path(), path("/test"));
    EXPECT_EQ(n2->type(), path_tree::node_type::file);
    EXPECT_EQ(n2->depth(), 2);
}

TEST_F(PathTreeNodeTest, MoveAssignment) {
    auto n1 = make_shared<path_tree::node>(path("/first"), path_tree::node_type::file, 1);
    auto n2 = make_shared<path_tree::node>(path("/second"), path_tree::node_type::directory, 3);

    *n2 = move(*n1);

    EXPECT_EQ(n2->get_path(), path("/first"));
    EXPECT_EQ(n2->type(), path_tree::node_type::file);
    EXPECT_EQ(n2->depth(), 1);
}
