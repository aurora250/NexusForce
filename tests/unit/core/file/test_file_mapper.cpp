#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <NeForce/core/system/process.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class FileMapperTest : public ::testing::Test {
protected:
    void SetUp() override {
        test_dir_ = path::temp_directory_path() / path("neforce_mapper_test_" + to_string(process::current_id()));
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

TEST_F(FileMapperTest, Constructor) {
    auto p = get_path("ctor_test.bin");
    create_file(p, "constructor test data");

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper(f.native_handle());

    EXPECT_FALSE(mapper.is_mapped());
    EXPECT_EQ(mapper.data(), nullptr);
    EXPECT_EQ(mapper.size(), 0);
    EXPECT_EQ(mapper.offset(), 0);
}

TEST_F(FileMapperTest, MapReadOnly) {
    auto p = get_path("map_read.bin");
    create_file(p, "hello memory mapped file!");

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper(f.native_handle());

    EXPECT_TRUE(mapper.map(0, 0, file_access::read));
    EXPECT_TRUE(mapper.is_mapped());
    EXPECT_NE(mapper.data(), nullptr);
    EXPECT_GT(mapper.size(), 0);

    auto info = mapper.get_snapshot();
    EXPECT_TRUE(info.is_mapped);
    EXPECT_EQ(info.access, file_access::read);
    EXPECT_NE(info.address, nullptr);
}

TEST_F(FileMapperTest, MapReadWrite) {
    auto p = get_path("map_readwrite.bin");
    create_file(p, string(100, 'A'));

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_mapper mapper(f.native_handle());

    EXPECT_TRUE(mapper.map(0, 100, file_access::read_write));
    EXPECT_TRUE(mapper.is_mapped());
    EXPECT_EQ(mapper.size(), 100);

    auto* data = static_cast<char*>(mapper.data());
    EXPECT_EQ(data[0], 'A');
    EXPECT_EQ(data[50], 'A');
    EXPECT_EQ(data[99], 'A');
}

TEST_F(FileMapperTest, MapWithOffset) {
    auto p = get_path("map_offset.bin");
    create_file(p, "0123456789ABCDEF");

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper(f.native_handle());

    EXPECT_TRUE(mapper.map(5, 5, file_access::read));
    EXPECT_TRUE(mapper.is_mapped());
    EXPECT_EQ(mapper.size(), 5);
    EXPECT_EQ(mapper.offset(), 5);

    auto* data = static_cast<char*>(mapper.data());
    EXPECT_EQ(data[0], '5');
    EXPECT_EQ(data[4], '9');
}

TEST_F(FileMapperTest, MapWithSize) {
    auto p = get_path("map_size.bin");
    create_file(p, string(200, 'X'));

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper(f.native_handle());

    EXPECT_TRUE(mapper.map(0, 50, file_access::read));
    EXPECT_TRUE(mapper.is_mapped());
    EXPECT_EQ(mapper.size(), 50);

    auto* data = static_cast<char*>(mapper.data());
    EXPECT_EQ(data[0], 'X');
    EXPECT_EQ(data[49], 'X');
}

TEST_F(FileMapperTest, MapEntireFile) {
    auto p = get_path("map_entire.bin");
    string content(500, 'Y');
    create_file(p, content);

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper(f.native_handle());

    EXPECT_TRUE(mapper.map(0, 0, file_access::read));
    EXPECT_TRUE(mapper.is_mapped());
    EXPECT_EQ(mapper.size(), 500);

    auto* data = static_cast<char*>(mapper.data());
    for (size_t i = 0; i < 500; ++i) {
        EXPECT_EQ(data[i], 'Y');
    }
}

TEST_F(FileMapperTest, MapSequentialHint) {
    auto p = get_path("map_seq.bin");
    create_file(p, string(100, 'S'));

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper(f.native_handle());

    EXPECT_TRUE(mapper.map(0, 0, file_access::read, file_mapper::hint::sequential));
    EXPECT_TRUE(mapper.is_mapped());
}

TEST_F(FileMapperTest, MapRandomHint) {
    auto p = get_path("map_rand.bin");
    create_file(p, string(100, 'R'));

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper(f.native_handle());

    EXPECT_TRUE(mapper.map(0, 0, file_access::read, file_mapper::hint::random));
    EXPECT_TRUE(mapper.is_mapped());
}

TEST_F(FileMapperTest, MapNormalHint) {
    auto p = get_path("map_norm.bin");
    create_file(p, string(100, 'N'));

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper(f.native_handle());

    EXPECT_TRUE(mapper.map(0, 0, file_access::read, file_mapper::hint::normal));
    EXPECT_TRUE(mapper.is_mapped());
}

TEST_F(FileMapperTest, Unmap) {
    auto p = get_path("unmap_test.bin");
    create_file(p, "unmap test data");

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper(f.native_handle());

    EXPECT_TRUE(mapper.map());
    EXPECT_TRUE(mapper.is_mapped());

    mapper.unmap();
    EXPECT_FALSE(mapper.is_mapped());
    EXPECT_EQ(mapper.data(), nullptr);
    EXPECT_EQ(mapper.size(), 0);
    EXPECT_EQ(mapper.offset(), 0);
}

TEST_F(FileMapperTest, UnmapNotMapped) {
    auto p = get_path("unmap_not.bin");
    create_file(p, "data");

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper(f.native_handle());

    EXPECT_NO_THROW(mapper.unmap());
    EXPECT_FALSE(mapper.is_mapped());
}

TEST_F(FileMapperTest, Remap) {
    auto p = get_path("remap_test.bin");
    create_file(p, "0123456789ABCDEFGHIJ");

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper(f.native_handle());

    EXPECT_TRUE(mapper.map(0, 5, file_access::read));
    EXPECT_EQ(mapper.size(), 5);
    auto* data1 = static_cast<char*>(mapper.data());
    EXPECT_EQ(data1[0], '0');
    EXPECT_EQ(data1[4], '4');

    EXPECT_TRUE(mapper.remap(10, 5));
    EXPECT_EQ(mapper.size(), 5);
    auto* data2 = static_cast<char*>(mapper.data());
    EXPECT_EQ(data2[0], 'A');
    EXPECT_EQ(data2[4], 'E');
}

TEST_F(FileMapperTest, RemapKeepsAccess) {
    auto p = get_path("remap_access.bin");
    create_file(p, string(50, 'Z'));

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper(f.native_handle());

    EXPECT_TRUE(mapper.map(0, 10, file_access::read));
    EXPECT_EQ(mapper.access(), file_access::read);

    EXPECT_TRUE(mapper.remap(20, 10));
    EXPECT_EQ(mapper.access(), file_access::read);
}

TEST_F(FileMapperTest, FlushReadWrite) {
    auto p = get_path("flush_test.bin");
    create_file(p, string(100, 0));

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_mapper mapper(f.native_handle());

    EXPECT_TRUE(mapper.map(0, 100, file_access::read_write));

    auto* data = static_cast<char*>(mapper.data());
    for (size_t i = 0; i < 100; ++i) {
        data[i] = static_cast<char>('A' + (i % 26));
    }

    EXPECT_TRUE(mapper.flush(false));
}

TEST_F(FileMapperTest, FlushAsync) {
    auto p = get_path("flush_async.bin");
    create_file(p, string(100, 0));

    file f(p, false, file_access::read_write, file_shared::share_read);
    file_mapper mapper(f.native_handle());

    EXPECT_TRUE(mapper.map(0, 100, file_access::read_write));

    auto* data = static_cast<char*>(mapper.data());
    data[0] = 'X';
    data[99] = 'Z';

    EXPECT_TRUE(mapper.flush(true));
}

TEST_F(FileMapperTest, FlushNotMapped) {
    auto p = get_path("flush_not_mapped.bin");
    create_file(p, "data");

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper(f.native_handle());

    EXPECT_FALSE(mapper.flush(false));
    EXPECT_FALSE(mapper.flush(true));
}

TEST_F(FileMapperTest, FlushReadOnly) {
    auto p = get_path("flush_readonly.bin");
    create_file(p, "readonly data");

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper(f.native_handle());

    EXPECT_TRUE(mapper.map(0, 0, file_access::read));
    EXPECT_TRUE(mapper.flush(false));
}

TEST_F(FileMapperTest, LockPages) {
    auto p = get_path("lock_pages.bin");
    create_file(p, string(100, 'L'));

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper(f.native_handle());

    EXPECT_TRUE(mapper.map(0, 100, file_access::read));
    EXPECT_TRUE(mapper.lock_pages(true));
}

TEST_F(FileMapperTest, UnlockPages) {
    auto p = get_path("unlock_pages.bin");
    create_file(p, string(100, 'U'));

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper(f.native_handle());

    EXPECT_TRUE(mapper.map(0, 100, file_access::read));

    bool locked = mapper.lock_pages(true);
    if (locked) {
        EXPECT_TRUE(mapper.lock_pages(false));
    }
}

TEST_F(FileMapperTest, LockPagesNotMapped) {
    auto p = get_path("lock_not_mapped.bin");
    create_file(p, "data");

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper(f.native_handle());

    EXPECT_FALSE(mapper.lock_pages(true));
    EXPECT_FALSE(mapper.lock_pages(false));
}

TEST_F(FileMapperTest, Data) {
    auto p = get_path("data_test.bin");
    create_file(p, "pointer access");

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper(f.native_handle());

    EXPECT_TRUE(mapper.map());
    EXPECT_NE(mapper.data(), nullptr);

    auto* data = static_cast<const char*>(mapper.data());
    EXPECT_EQ(data[0], 'p');
    EXPECT_EQ(data[string_length("pointer access") - 1], 's');
}

TEST_F(FileMapperTest, Size) {
    auto p = get_path("size_test.bin");
    create_file(p, string(42, 'S'));

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper(f.native_handle());

    EXPECT_TRUE(mapper.map(0, 42, file_access::read));
    EXPECT_EQ(mapper.size(), 42);
}

TEST_F(FileMapperTest, Offset) {
    auto p = get_path("offset_test.bin");
    create_file(p, "0123456789");

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper(f.native_handle());

    EXPECT_TRUE(mapper.map(3, 4, file_access::read));
    EXPECT_EQ(mapper.offset(), 3);
}

TEST_F(FileMapperTest, Access) {
    auto p = get_path("access_test.bin");
    create_file(p, "access mode test");

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper(f.native_handle());

    EXPECT_TRUE(mapper.map(0, 0, file_access::read));
    EXPECT_EQ(mapper.access(), file_access::read);
}

TEST_F(FileMapperTest, IsMapped) {
    auto p = get_path("is_mapped_test.bin");
    create_file(p, "mapped state");

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper(f.native_handle());

    EXPECT_FALSE(mapper.is_mapped());
    EXPECT_TRUE(mapper.map());
    EXPECT_TRUE(mapper.is_mapped());
    mapper.unmap();
    EXPECT_FALSE(mapper.is_mapped());
}

TEST_F(FileMapperTest, Info) {
    auto p = get_path("info_test.bin");
    create_file(p, string(64, 'I'));

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper(f.native_handle());

    auto info1 = mapper.get_snapshot();
    EXPECT_FALSE(info1.is_mapped);
    EXPECT_EQ(info1.address, nullptr);
    EXPECT_EQ(info1.size, 0);
    EXPECT_EQ(info1.offset, 0);

    EXPECT_TRUE(mapper.map(8, 32, file_access::read));
    auto info2 = mapper.get_snapshot();
    EXPECT_TRUE(info2.is_mapped);
    EXPECT_NE(info2.address, nullptr);
    EXPECT_EQ(info2.size, 32);
    EXPECT_EQ(info2.offset, 8);
    EXPECT_EQ(info2.access, file_access::read);
}

TEST_F(FileMapperTest, MoveConstructor) {
    auto p = get_path("move_ctor.bin");
    create_file(p, "move constructor test data");

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper1(f.native_handle());
    EXPECT_TRUE(mapper1.map());

    void* original_ptr = mapper1.data();
    auto original_size = mapper1.size();

    file_mapper mapper2(move(mapper1));

    EXPECT_TRUE(mapper2.is_mapped());
    EXPECT_EQ(mapper2.data(), original_ptr);
    EXPECT_EQ(mapper2.size(), original_size);

    EXPECT_FALSE(mapper1.is_mapped());
    EXPECT_EQ(mapper1.data(), nullptr);
    EXPECT_EQ(mapper1.size(), 0);
}

TEST_F(FileMapperTest, MoveAssignment) {
    auto p1 = get_path("move_assign_a.bin");
    auto p2 = get_path("move_assign_b.bin");
    create_file(p1, "first mapped data here");
    create_file(p2, "second mapped data here");

    file f1(p1, false, file_access::read, file_shared::share_read);
    file f2(p2, false, file_access::read, file_shared::share_read);

    file_mapper mapper1(f1.native_handle());
    file_mapper mapper2(f2.native_handle());

    EXPECT_TRUE(mapper1.map(0, 5, file_access::read));
    EXPECT_TRUE(mapper2.map(0, 6, file_access::read));

    auto* data2 = static_cast<char*>(mapper2.data());

    mapper1 = move(mapper2);

    EXPECT_TRUE(mapper1.is_mapped());
    EXPECT_EQ(mapper1.data(), data2);
    EXPECT_FALSE(mapper2.is_mapped());
}

TEST_F(FileMapperTest, MoveAssignmentSelf) {
    auto p = get_path("move_self.bin");
    create_file(p, "self assignment");

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper(f.native_handle());
    EXPECT_TRUE(mapper.map());

    void* ptr = mapper.data();
    mapper = move(mapper);

    EXPECT_TRUE(mapper.is_mapped());
    EXPECT_EQ(mapper.data(), ptr);
}

TEST_F(FileMapperTest, ReadAfterWriteThroughMap) {
    auto p = get_path("write_through.bin");
    create_file(p, string(200, '\0'));

    {
        file f(p, false, file_access::read_write, file_shared::share_read);
        file_mapper mapper(f.native_handle());
        EXPECT_TRUE(mapper.map(0, 200, file_access::read_write));

        auto* data = static_cast<char*>(mapper.data());
        for (size_t i = 0; i < 200; ++i) {
            data[i] = static_cast<char>((i % 10) + '0');
        }
        EXPECT_TRUE(mapper.flush(false));
    }

    file reader(p);
    auto content = reader.read();
    EXPECT_EQ(content.size(), 200);
    for (size_t i = 0; i < 200; ++i) {
        EXPECT_EQ(content[i], static_cast<char>((i % 10) + '0'));
    }
}

TEST_F(FileMapperTest, MapZeroSizeFileZeroSize) {
    auto p = get_path("zero_size.bin");
    create_file(p, "");

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper(f.native_handle());

    bool result = mapper.map(0, 0, file_access::read);
    EXPECT_FALSE(result);
}

TEST_F(FileMapperTest, MapLargeOffset) {
    auto p = get_path("large_offset.bin");
    create_file(p, string(5000, 'L'));

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper(f.native_handle());

    EXPECT_TRUE(mapper.map(4096, 100, file_access::read));
    EXPECT_TRUE(mapper.is_mapped());
    EXPECT_EQ(mapper.size(), 100);

    auto* data = static_cast<char*>(mapper.data());
    EXPECT_EQ(data[0], 'L');
    EXPECT_EQ(data[99], 'L');
}

TEST_F(FileMapperTest, MapUnalignedOffset) {
    auto p = get_path("unaligned.bin");
    create_file(p, string(200, 'U'));

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper(f.native_handle());

    EXPECT_TRUE(mapper.map(17, 50, file_access::read));
    EXPECT_TRUE(mapper.is_mapped());

    auto* data = static_cast<char*>(mapper.data());
    EXPECT_EQ(data[0], 'U');
    EXPECT_EQ(data[49], 'U');
}

TEST_F(FileMapperTest, DoubleMap) {
    auto p = get_path("double_map.bin");
    create_file(p, "0123456789ABCDEF");

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper(f.native_handle());

    EXPECT_TRUE(mapper.map(0, 5, file_access::read));
    auto* data1 = static_cast<char*>(mapper.data());
    EXPECT_EQ(data1[0], '0');

    EXPECT_TRUE(mapper.map(8, 5, file_access::read));
    auto* data2 = static_cast<char*>(mapper.data());
    EXPECT_EQ(data2[0], '8');

    EXPECT_NE(data1, data2);
}

TEST_F(FileMapperTest, MapWithInvalidHandleFails) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    file_mapper mapper(static_cast<file_mapper::native_handle_type>(INVALID_HANDLE_VALUE));
#else
    file_mapper mapper(static_cast<file_mapper::native_handle_type>(-1));
#endif
    EXPECT_FALSE(mapper.map(0, 0, file_access::read));
    EXPECT_FALSE(mapper.map(0, 16, file_access::read));
    EXPECT_FALSE(mapper.is_mapped());
    EXPECT_EQ(mapper.data(), nullptr);
    EXPECT_FALSE(mapper.flush(false));
    EXPECT_FALSE(mapper.lock_pages(true));
}

TEST_F(FileMapperTest, MapWriteAccessOnReadOnlyHandleFails) {
    auto p = get_path("map_readonly_write.bin");
    create_file(p, string(64, 'R'));

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper(f.native_handle());

    EXPECT_FALSE(mapper.map(0, 64, file_access::write));
    EXPECT_FALSE(mapper.is_mapped());
    EXPECT_EQ(mapper.data(), nullptr);
    EXPECT_EQ(mapper.size(), 0u);
    EXPECT_EQ(mapper.offset(), 0u);
}

TEST_F(FileMapperTest, MapWriteOnlyAccessPersistsAfterFlush) {
    auto p = get_path("map_write_only.bin");
    create_file(p, string(64, 'A'));
    const string expected(64, 'Z');

    {
        file f(p, false, file_access::read_write, file_shared::share_read);
        ASSERT_TRUE(f.is_opened());
        file_mapper mapper(f.native_handle());
        ASSERT_TRUE(mapper.map(0, 64, file_access::write));
        EXPECT_TRUE(mapper.is_mapped());
        EXPECT_EQ(mapper.access(), file_access::write);
        EXPECT_EQ(mapper.size(), 64u);
        auto* data = static_cast<char*>(mapper.data());
        ASSERT_NE(data, nullptr);
        for (size_t i = 0; i < expected.size(); ++i) {
            data[i] = expected[i];
        }
        ASSERT_TRUE(mapper.flush(false));
        mapper.unmap();
        EXPECT_FALSE(mapper.is_mapped());
    }

    file reader(p);
    const string content = reader.read();
    EXPECT_EQ(content.size(), 64u);
    EXPECT_EQ(content, expected);
}

TEST_F(FileMapperTest, FlushWriteOnlyAsyncReturnsTrue) {
    auto p = get_path("map_write_only_async.bin");
    create_file(p, string(64, 'A'));

    file f(p, false, file_access::read_write, file_shared::share_read);
    ASSERT_TRUE(f.is_opened());
    file_mapper mapper(f.native_handle());
    ASSERT_TRUE(mapper.map(0, 64, file_access::write));

    auto* data = static_cast<char*>(mapper.data());
    ASSERT_NE(data, nullptr);
    data[0] = 'X';
    EXPECT_TRUE(mapper.flush(true));
}

TEST_F(FileMapperTest, RemapPastEndClearsMapping) {
#ifdef NEFORCE_PLATFORM_POSIX
    auto p = get_path("remap_past_end.bin");
    create_file(p, "0123456789");

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper(f.native_handle());
    ASSERT_TRUE(mapper.map(0, 5, file_access::read));
    EXPECT_TRUE(mapper.is_mapped());

    EXPECT_FALSE(mapper.remap(10, 0));
    EXPECT_FALSE(mapper.is_mapped());
    EXPECT_EQ(mapper.data(), nullptr);
    EXPECT_EQ(mapper.size(), 0u);
    EXPECT_EQ(mapper.offset(), 0u);
#else
    GTEST_SKIP() << "skip in non-POSIX platform";
#endif
}

TEST_F(FileMapperTest, MapLastByteToEnd) {
    auto p = get_path("map_last_byte.bin");
    create_file(p, "0123456789");

    file f(p, false, file_access::read, file_shared::share_read);
    file_mapper mapper(f.native_handle());
    ASSERT_TRUE(mapper.map(9, 0, file_access::read));
    EXPECT_EQ(mapper.offset(), 9u);
    EXPECT_EQ(mapper.size(), 1u);
    auto* data = static_cast<const char*>(mapper.data());
    ASSERT_NE(data, nullptr);
    EXPECT_EQ(data[0], '9');
}
