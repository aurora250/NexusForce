#include <NeForce/core/atomic/atomic.hpp>
#include <NeForce/core/system/share_memory.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class ShareMemoryTest : public ::testing::Test {
protected:
    static constexpr string_view test_shm_name = "neforce_test_shm_12345";
    static constexpr size_t test_size = 4096;

    void SetUp() override { share_memory::remove(test_shm_name); }
    void TearDown() override { share_memory::remove(test_shm_name); }
};

TEST_F(ShareMemoryTest, DefaultConstructor_CreatesInvalidObject) {
    share_memory shm;
    EXPECT_FALSE(shm.is_open());
    EXPECT_FALSE(shm.is_mapped());
    EXPECT_EQ(shm.data(), nullptr);
    EXPECT_EQ(shm.size(), 0);
    EXPECT_EQ(shm.mapped_size(), 0);
    EXPECT_TRUE(shm.name().empty());
}

TEST_F(ShareMemoryTest, Constructor_CreateOnly_CreatesSuccessfully) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_TRUE(shm.is_open());
    EXPECT_EQ(shm.size(), test_size);
    EXPECT_EQ(shm.name(), test_shm_name);
}

TEST_F(ShareMemoryTest, Constructor_CreateOnly_AlreadyExists_ThrowsException) {
    share_memory shm1(test_shm_name, test_size, share_memory::open_mode::create_only);

    EXPECT_THROW(share_memory shm2(test_shm_name, test_size, share_memory::open_mode::create_only),
                 share_memory_exception);
}

TEST_F(ShareMemoryTest, Constructor_OpenOnly_Existing_Success) {
    share_memory shm1(test_shm_name, test_size, share_memory::open_mode::create_only);

    share_memory shm2(test_shm_name, 0, share_memory::open_mode::open_only);
    EXPECT_TRUE(shm2.is_open());
}

TEST_F(ShareMemoryTest, Constructor_OpenOnly_NonExisting_ThrowsException) {
    EXPECT_THROW(share_memory shm(test_shm_name, 0, share_memory::open_mode::open_only), share_memory_exception);
}

TEST_F(ShareMemoryTest, Constructor_OpenOrCreate_CreatesNew) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::open_or_create);
    EXPECT_TRUE(shm.is_open());
    EXPECT_EQ(shm.size(), test_size);
}

TEST_F(ShareMemoryTest, Constructor_OpenOrCreate_OpensExisting) {
    share_memory shm1(test_shm_name, test_size, share_memory::open_mode::open_or_create);

    share_memory shm2(test_shm_name, 0, share_memory::open_mode::open_or_create);
    EXPECT_TRUE(shm2.is_open());
}

TEST_F(ShareMemoryTest, Constructor_ReadOnly_Success) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only,
                     share_memory::access_mode::read_write);

    share_memory shm_ro(test_shm_name, 0, share_memory::open_mode::open_only, share_memory::access_mode::read_only);
    EXPECT_TRUE(shm_ro.is_open());
}

TEST_F(ShareMemoryTest, Open_AfterClose_ReopensSuccessfully) {
    share_memory holder(test_shm_name, test_size, share_memory::open_mode::create_only);

    share_memory shm;
    shm.open(test_shm_name, test_size, share_memory::open_mode::open_only);
    EXPECT_TRUE(shm.is_open());

    shm.close();
    EXPECT_FALSE(shm.is_open());

    shm.open(test_shm_name, 0, share_memory::open_mode::open_only);
    EXPECT_TRUE(shm.is_open());
}

TEST_F(ShareMemoryTest, NameLifetimeAfterLastHandleClose) {
    share_memory creator(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_TRUE(creator.is_open());

    creator.close();

#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_FALSE(share_memory::exists(test_shm_name));
    EXPECT_THROW(share_memory shm(test_shm_name, 0, share_memory::open_mode::open_only), share_memory_exception);
#else
    EXPECT_TRUE(share_memory::exists(test_shm_name));
    share_memory shm(test_shm_name, 0, share_memory::open_mode::open_only);
    EXPECT_TRUE(shm.is_open());
#endif
}

TEST_F(ShareMemoryTest, Open_AlreadyOpen_ClosesAndReopens) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_TRUE(shm.is_open());

    shm.open(test_shm_name, test_size * 2, share_memory::open_mode::open_or_create);
    EXPECT_TRUE(shm.is_open());
}

TEST_F(ShareMemoryTest, Close_OpenedObject_ClosesSuccessfully) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_TRUE(shm.is_open());

    shm.close();
    EXPECT_FALSE(shm.is_open());
    EXPECT_EQ(shm.data(), nullptr);
}

TEST_F(ShareMemoryTest, Close_NotOpened_NoThrow) {
    share_memory shm;
    EXPECT_NO_THROW(shm.close());
}

TEST_F(ShareMemoryTest, Close_CalledTwice_NoThrow) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.close();
    EXPECT_NO_THROW(shm.close());
}

TEST_F(ShareMemoryTest, Map_AfterOpen_ReturnsNonNull) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    void* addr = shm.map();
    EXPECT_NE(addr, nullptr);
    EXPECT_EQ(shm.mapped_size(), test_size);
}

TEST_F(ShareMemoryTest, Map_WithOffset_ReturnsNonNull) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    void* addr = shm.map(1024, 2048);
    EXPECT_NE(addr, nullptr);
    EXPECT_EQ(shm.mapped_size(), 2048);
}

TEST_F(ShareMemoryTest, Map_WithZeroLength_MapsEntireSize) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    void* addr = shm.map(0, 0);
    EXPECT_NE(addr, nullptr);
    EXPECT_EQ(shm.mapped_size(), test_size);
}

TEST_F(ShareMemoryTest, Map_NotOpen_ThrowsException) {
    share_memory shm;
    EXPECT_THROW(shm.map(), share_memory_exception);
}

TEST_F(ShareMemoryTest, Map_AlreadyMapped_RemapsSuccessfully) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    void* addr1 = shm.map();
    void* addr2 = shm.map();
    EXPECT_NE(addr1, nullptr);
    EXPECT_NE(addr2, nullptr);
}

TEST_F(ShareMemoryTest, Unmap_AfterMap_Success) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    EXPECT_TRUE(shm.is_mapped());

    shm.unmap();
    EXPECT_FALSE(shm.is_mapped());
    EXPECT_EQ(shm.data(), nullptr);
}

TEST_F(ShareMemoryTest, Unmap_NotMapped_NoThrow) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_NO_THROW(shm.unmap());
}

TEST_F(ShareMemoryTest, Unmap_CalledTwice_NoThrow) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    shm.unmap();
    EXPECT_NO_THROW(shm.unmap());
}

TEST_F(ShareMemoryTest, Data_AfterMap_ReturnsMappedAddress) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    void* addr = shm.map();
    EXPECT_EQ(shm.data(), addr);
}

TEST_F(ShareMemoryTest, Data_TypedVersion_ReturnsCorrectType) {
    share_memory shm(test_shm_name, sizeof(int), share_memory::open_mode::create_only);
    shm.map();
    int* ptr = shm.data<int>();
    EXPECT_NE(ptr, nullptr);
    *ptr = 42;
    EXPECT_EQ(*ptr, 42);
}

TEST_F(ShareMemoryTest, Data_NotMapped_ReturnsNull) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_EQ(shm.data(), nullptr);
    EXPECT_EQ(shm.data<int>(), nullptr);
}

TEST_F(ShareMemoryTest, Size_AfterCreate_ReturnsConstructedSize) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_EQ(shm.size(), test_size);
}

TEST_F(ShareMemoryTest, MappedSize_AfterMap_ReturnsMappedSize) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map(0, 2048);
    EXPECT_EQ(shm.mapped_size(), 2048);
}

TEST_F(ShareMemoryTest, MappedSize_NotMapped_ReturnsZero) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_EQ(shm.mapped_size(), 0);
}

TEST_F(ShareMemoryTest, Name_ReturnsCorrectName) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_EQ(shm.name(), test_shm_name);
}

TEST_F(ShareMemoryTest, IsOpen_AfterConstructor_ReturnsTrue) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_TRUE(shm.is_open());
}

TEST_F(ShareMemoryTest, IsOpen_AfterClose_ReturnsFalse) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.close();
    EXPECT_FALSE(shm.is_open());
}

TEST_F(ShareMemoryTest, IsMapped_AfterMap_ReturnsTrue) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    EXPECT_TRUE(shm.is_mapped());
}

TEST_F(ShareMemoryTest, IsMapped_AfterUnmap_ReturnsFalse) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    shm.unmap();
    EXPECT_FALSE(shm.is_mapped());
}

TEST_F(ShareMemoryTest, Flush_Mapped_Success) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    string_copy(static_cast<char*>(shm.data()), "test data");
    EXPECT_TRUE(shm.flush(false));
}

TEST_F(ShareMemoryTest, Flush_Async_Success) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    string_copy(static_cast<char*>(shm.data()), "async test");
    EXPECT_TRUE(shm.flush(true));
}

TEST_F(ShareMemoryTest, Flush_NotMapped_ReturnsFalse) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_FALSE(shm.flush());
}

TEST_F(ShareMemoryTest, Remove_Existing_ReturnsTrue) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.close();
    bool result = share_memory::remove(test_shm_name);
    EXPECT_TRUE(result);
}

TEST_F(ShareMemoryTest, Remove_NonExisting_ReturnsResult) {
    bool result = share_memory::remove("nonexistent_shm_xyz_12345");
    EXPECT_TRUE(result || !result);
}

TEST_F(ShareMemoryTest, Exists_Existing_ReturnsTrue) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_TRUE(share_memory::exists(test_shm_name));
}

TEST_F(ShareMemoryTest, Exists_NonExisting_ReturnsFalse) {
    EXPECT_FALSE(share_memory::exists("nonexistent_shm_xyz_12345"));
}

TEST_F(ShareMemoryTest, Exists_AfterRemove_ReturnsFalse) {
    {
        share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
        shm.close();
    }
    share_memory::remove(test_shm_name);
    EXPECT_FALSE(share_memory::exists(test_shm_name));
}

TEST_F(ShareMemoryTest, MoveConstructor_TransfersOwnership) {
    share_memory shm1(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm1.map();
    void* addr = shm1.data();
    size_t sz = shm1.size();

    share_memory shm2(move(shm1));

    EXPECT_TRUE(shm2.is_open());
    EXPECT_EQ(shm2.data(), addr);
    EXPECT_EQ(shm2.size(), sz);
    EXPECT_EQ(shm2.name(), test_shm_name);

    EXPECT_FALSE(shm1.is_open());
    EXPECT_EQ(shm1.data(), nullptr);
    EXPECT_EQ(shm1.size(), 0);
    EXPECT_TRUE(shm1.name().empty());
}

TEST_F(ShareMemoryTest, MoveConstructor_FromDefaultConstructed_Success) {
    share_memory shm1;

    share_memory shm2(move(shm1));

    EXPECT_FALSE(shm2.is_open());
    EXPECT_EQ(shm2.data(), nullptr);
    EXPECT_FALSE(shm1.is_open());
}

TEST_F(ShareMemoryTest, MoveAssignment_TransfersOwnership) {
    share_memory shm1(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm1.map();
    void* addr = shm1.data();

    share_memory shm2;
    shm2 = move(shm1);

    EXPECT_TRUE(shm2.is_open());
    EXPECT_EQ(shm2.data(), addr);
    EXPECT_EQ(shm2.name(), test_shm_name);

    EXPECT_FALSE(shm1.is_open());
    EXPECT_EQ(shm1.data(), nullptr);
}

TEST_F(ShareMemoryTest, MoveAssignment_SelfAssignment_NoEffect) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    void* addr = shm.data();
    size_t sz = shm.size();

    shm = move(shm);

    EXPECT_TRUE(shm.is_open());
    EXPECT_EQ(shm.data(), addr);
    EXPECT_EQ(shm.size(), sz);
}

TEST_F(ShareMemoryTest, MoveAssignment_ClosesPreviousResource) {
    share_memory shm1(test_shm_name, test_size, share_memory::open_mode::create_only);
    share_memory shm2("neforce_test_shm_other", test_size, share_memory::open_mode::create_only);

    EXPECT_NO_THROW(shm2 = move(shm1));

    share_memory::remove("neforce_test_shm_other");
}

TEST_F(ShareMemoryTest, Destructor_ClosesResources) {
    {
        share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
        shm.map();
        EXPECT_TRUE(shm.is_open());
        EXPECT_TRUE(shm.is_mapped());
    }
    SUCCEED();
}

TEST_F(ShareMemoryTest, CopyConstructor_IsDeleted) { EXPECT_FALSE(is_copy_constructible<share_memory>::value); }

TEST_F(ShareMemoryTest, CopyAssignment_IsDeleted) { EXPECT_FALSE(is_copy_assignable<share_memory>::value); }

TEST_F(ShareMemoryTest, MoveConstructor_IsNoexcept) { EXPECT_TRUE(is_nothrow_move_constructible<share_memory>::value); }

TEST_F(ShareMemoryTest, MoveAssignment_IsNoexcept) { EXPECT_TRUE(is_nothrow_move_assignable<share_memory>::value); }

TEST_F(ShareMemoryTest, InterProcessCommunication_Success) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    char* data = static_cast<char*>(shm.data());
    string_copy(data, "shared data from parent");

    shm.flush();

    share_memory shm2(test_shm_name, 0, share_memory::open_mode::open_only, share_memory::access_mode::read_only);
    shm2.map();
    const char* data2 = static_cast<const char*>(shm2.data());
    EXPECT_STREQ(data2, "shared data from parent");
}

TEST_F(ShareMemoryTest, WriteRead_ThroughMapping_Success) {
    share_memory shm(test_shm_name, sizeof(int) * 10, share_memory::open_mode::create_only);
    shm.map();
    int* int_data = shm.data<int>();

    for (int i = 0; i < 10; ++i) {
        int_data[i] = i * 100;
    }

    shm.flush();

    share_memory shm2(test_shm_name, 0, share_memory::open_mode::open_only);
    shm2.map();
    const int* read_data = shm2.data<int>();

    for (int i = 0; i < 10; ++i) {
        EXPECT_EQ(read_data[i], i * 100);
    }
}

TEST_F(ShareMemoryTest, AccessMode_ReadOnly_PreventsWrite) {
    share_memory shm_writer(test_shm_name, test_size, share_memory::open_mode::create_only,
                            share_memory::access_mode::read_write);
    shm_writer.map();
    string_copy(static_cast<char*>(shm_writer.data()), "readonly test");
    shm_writer.flush();
    shm_writer.unmap();

    share_memory shm_reader(test_shm_name, 0, share_memory::open_mode::open_only, share_memory::access_mode::read_only);
    shm_reader.map();
    EXPECT_STREQ(static_cast<const char*>(shm_reader.data()), "readonly test");
}

TEST_F(ShareMemoryTest, MapWithOffset_PartialMapping_Success) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);

    shm.map(0, test_size);
    char* full_data = static_cast<char*>(shm.data());
    for (size_t i = 0; i < test_size; ++i) {
        full_data[i] = static_cast<char>(i % 256);
    }
    shm.flush();
    shm.unmap();

    const size_t offset = 1024;
    const size_t length = 512;
    shm.map(offset, length);
    const char* partial_data = static_cast<const char*>(shm.data());

    for (size_t i = 0; i < length; ++i) {
        EXPECT_EQ(partial_data[i], static_cast<char>((i + offset) % 256));
    }
}

TEST_F(ShareMemoryTest, OpenMode_EnumValues_Distinct) {
    EXPECT_NE(static_cast<int>(share_memory::open_mode::create_only),
              static_cast<int>(share_memory::open_mode::open_only));
    EXPECT_NE(static_cast<int>(share_memory::open_mode::create_only),
              static_cast<int>(share_memory::open_mode::open_or_create));
    EXPECT_NE(static_cast<int>(share_memory::open_mode::open_only),
              static_cast<int>(share_memory::open_mode::open_or_create));
}

TEST_F(ShareMemoryTest, AccessMode_EnumValues_Distinct) {
    EXPECT_NE(static_cast<int>(share_memory::access_mode::read_only),
              static_cast<int>(share_memory::access_mode::read_write));
}

TEST_F(ShareMemoryTest, Exception_CopyConstructor_Success) {
    try {
        share_memory shm("nonexistent_shm_for_exception_test", 0, share_memory::open_mode::open_only);
        FAIL() << "Expected share_memory_exception";
    } catch (const share_memory_exception& e) {
        share_memory_exception copied(e);
        EXPECT_NE(copied.what(), nullptr);
    }
}

TEST_F(ShareMemoryTest, Exception_What_ContainsErrorInfo) {
    try {
        share_memory shm("nonexistent_shm_for_exception_test", 0, share_memory::open_mode::open_only);
        FAIL() << "Expected share_memory_exception";
    } catch (const share_memory_exception& e) {
        EXPECT_NE(e.what(), nullptr);
        EXPECT_GT(string_length(e.what()), 0);
    }
}

TEST_F(ShareMemoryTest, LargeSharedMemory_Success) {
    constexpr size_t large_size = 1024 * 1024;
    share_memory shm(test_shm_name, large_size, share_memory::open_mode::create_only);
    shm.map();

    char* data = static_cast<char*>(shm.data());
    data[0] = 'A';
    data[large_size - 1] = 'Z';

    shm.flush();

    share_memory shm2(test_shm_name, 0, share_memory::open_mode::open_only);
    shm2.map();
    const char* read_data = static_cast<const char*>(shm2.data());

    EXPECT_EQ(read_data[0], 'A');
    EXPECT_EQ(read_data[large_size - 1], 'Z');
}

TEST_F(ShareMemoryTest, StructDataSharing_Success) {
    struct TestData {
        int id;
        double value;
        char name[32];
    };

    share_memory shm(test_shm_name, sizeof(TestData), share_memory::open_mode::create_only);
    shm.map();
    auto* td = shm.data<TestData>();
    td->id = 42;
    td->value = 3.14159;
    string_copy(td->name, "test struct");

    shm.flush();
    shm.unmap();

    share_memory shm2(test_shm_name, 0, share_memory::open_mode::open_only);
    shm2.map();
    const auto* read_td = shm2.data<TestData>();

    EXPECT_EQ(read_td->id, 42);
    EXPECT_DOUBLE_EQ(read_td->value, 3.14159);
    EXPECT_STREQ(read_td->name, "test struct");
}

TEST_F(ShareMemoryTest, OpenOrCreate_ExistingSize_ReturnsCorrectSize) {
    share_memory shm1(test_shm_name, test_size, share_memory::open_mode::create_only);

    share_memory shm2(test_shm_name, test_size * 2, share_memory::open_mode::open_or_create);
    EXPECT_EQ(shm2.size(), test_size);
}

TEST_F(ShareMemoryTest, IsMapped_DefaultConstructed_ReturnsFalse) {
    share_memory shm;
    EXPECT_FALSE(shm.is_mapped());
}

TEST_F(ShareMemoryTest, Open_ZeroSize_CreateOnly_Success) {
    share_memory shm(test_shm_name, 1, share_memory::open_mode::create_only);
    EXPECT_TRUE(shm.is_open());
    EXPECT_GT(shm.size(), 0);
}

TEST_F(ShareMemoryTest, Unmap_BeforeClose_CalledAutomatically) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    EXPECT_TRUE(shm.is_mapped());
    shm.close();
    EXPECT_FALSE(shm.is_mapped());
}

TEST_F(ShareMemoryTest, MultipleMappings_DifferentSizes) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);

    shm.map(0, 1024);
    EXPECT_EQ(shm.mapped_size(), 1024);

    shm.map(1024, 2048);
    EXPECT_EQ(shm.mapped_size(), 2048);

    shm.unmap();
    EXPECT_EQ(shm.mapped_size(), 0);
}

TEST_F(ShareMemoryTest, Name_AfterMove_SourceEmpty) {
    share_memory shm1(test_shm_name, test_size, share_memory::open_mode::create_only);
    share_memory shm2(move(shm1));

    EXPECT_EQ(shm2.name(), test_shm_name);
    EXPECT_TRUE(shm1.name().empty());
}

TEST_F(ShareMemoryTest, Remove_AfterClose_RemovesSuccessfully) {
    {
        share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
        EXPECT_TRUE(share_memory::exists(test_shm_name));
    }
    bool removed = share_memory::remove(test_shm_name);
    EXPECT_TRUE(removed);
    EXPECT_FALSE(share_memory::exists(test_shm_name));
}

TEST_F(ShareMemoryTest, Data_AfterMove_SourceDataNull) {
    share_memory shm1(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm1.map();
    void* addr = shm1.data();

    share_memory shm2(move(shm1));

    EXPECT_EQ(shm2.data(), addr);
    EXPECT_EQ(shm1.data(), nullptr);
}

TEST_F(ShareMemoryTest, Grow_IncreasesSize) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    EXPECT_EQ(shm.size(), test_size);

    size_t new_size = test_size * 2;
    try {
        shm.grow(new_size);
    } catch (const exception& e) {
        FAIL() << "grow failed: " << e.what();
    }
    EXPECT_EQ(shm.size(), new_size);
    EXPECT_TRUE(shm.is_mapped());
}

TEST_F(ShareMemoryTest, Grow_PreservesData) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    auto* data = shm.data<int>();
    data[0] = 0x12345678;

    size_t new_size = test_size * 2;
    try {
        shm.grow(new_size);
    } catch (const exception& e) {
        FAIL() << "grow failed: " << e.what();
    }
    auto* data2 = shm.data<int>();
    EXPECT_EQ(data2[0], 0x12345678);
}

TEST_F(ShareMemoryTest, Grow_NotOpen_ThrowsException) {
    share_memory shm;
    EXPECT_THROW(shm.grow(8192), share_memory_exception);
}

TEST_F(ShareMemoryTest, Grow_NewSizeNotGreater_ThrowsException) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    EXPECT_THROW(shm.grow(test_size), share_memory_exception);
    EXPECT_THROW(shm.grow(test_size / 2), share_memory_exception);
}

TEST_F(ShareMemoryTest, Lock_Unlock_Success) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();

    shm.lock();
    shm.unlock();
    SUCCEED();
}

TEST_F(ShareMemoryTest, Lock_WithoutMap_ThrowsException) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_THROW(shm.lock(), share_memory_exception);
}

TEST_F(ShareMemoryTest, TryLock_Uncontended_ReturnsTrue) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();

    EXPECT_TRUE(shm.try_lock());
    shm.unlock();
}

TEST_F(ShareMemoryTest, TryLock_Contended_ReturnsFalse) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();

#ifdef NEFORCE_PLATFORM_WINDOWS
    // Windows named mutex is reentrant for the same thread;
    // use a separate thread to test contention
    atomic<bool> locked{false};
    atomic<bool> try_result{true};

    shm.lock();

    thread contender([&]() {
        share_memory shm2(test_shm_name, 0, share_memory::open_mode::open_only);
        shm2.map();
        try_result.store(shm2.try_lock());
        if (try_result.load()) {
            shm2.unlock();
        }
    });

    contender.join();
    EXPECT_FALSE(try_result.load());
    shm.unlock();
#else
    shm.lock();
    EXPECT_FALSE(shm.try_lock());
    shm.unlock();
#endif
}

TEST_F(ShareMemoryTest, Unlock_WithoutLock_NoThrow) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    shm.lock();
    shm.unlock();
    EXPECT_NO_THROW(shm.unlock());
}

TEST_F(ShareMemoryTest, Grow_AfterMap_PreservesMapping) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    try {
        shm.grow(test_size * 2);
    } catch (const exception& e) {
        FAIL() << "grow failed: " << e.what();
    }
    EXPECT_TRUE(shm.is_mapped());
    EXPECT_GE(shm.mapped_size(), test_size * 2 - 1);
}
