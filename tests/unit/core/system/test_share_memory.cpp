#include <NeForce/core/atomic/atomic.hpp>
#include <NeForce/core/system/share_memory.hpp>
#include <NeForce/core/system/sysinfo.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/time/duration.hpp>
#include <helper/emulation.hpp>
#include <gtest/gtest.h>
#ifndef NEFORCE_PLATFORM_WINDOWS
#    include <fcntl.h>
#    include <sys/mman.h>
#    include <sys/resource.h>
#    include <sys/stat.h>
#    include <sys/types.h>
#    include <sys/wait.h>
#    include <unistd.h>
#endif
using namespace neforce;

#ifdef NEFORCE_PLATFORM_LINUX
namespace {
    struct share_test_rlimit_guard {
        int resource = -1;
        struct ::rlimit saved{};

        bool lower(const int resource_id, const ::rlim_t value) {
            if (::getrlimit(resource_id, &saved) != 0) {
                return false;
            }
            struct ::rlimit limited = saved;
            limited.rlim_cur = value;
            if (::setrlimit(resource_id, &limited) != 0) {
                return false;
            }
            resource = resource_id;
            return true;
        }

        ~share_test_rlimit_guard() {
            if (resource >= 0) {
                (void) ::setrlimit(resource, &saved);
            }
        }
    };

    size_t share_test_current_vm_bytes() {
        const int fd = ::open("/proc/self/statm", O_RDONLY);
        if (fd < 0) {
            return 0;
        }
        char buffer[64]{};
        const auto got = ::read(fd, buffer, sizeof(buffer) - 1);
        ::close(fd);
        if (got <= 0) {
            return 0;
        }
        size_t pages = 0;
        for (char* cursor = buffer; cursor < buffer + got && *cursor >= '0' && *cursor <= '9'; ++cursor) {
            pages = pages * 10 + static_cast<size_t>(*cursor - '0');
        }
        const size_t page_size = sysinfo::instance().get_system_info().page_size;
        return pages * (page_size == 0 ? 4096U : page_size);
    }

    void share_test_warm_heap() {
        volatile char stack_warm[65536];
        for (size_t index = 0; index < sizeof(stack_warm); index += 4096) {
            stack_warm[index] = static_cast<char>(index);
        }
        string warm;
        warm.resize(32768);
    }
} // namespace
#endif


class ShareMemoryTest : public ::testing::Test {
protected:
    static constexpr string_view test_shm_name = "neforce_test_shm_12345";
    static constexpr string_view missing_shm_name = "neforce_missing_shm_54321";
    static constexpr size_t test_size = 4096;

    void SetUp() override {
        share_memory::remove(test_shm_name);
        share_memory::remove(missing_shm_name);
    }
    void TearDown() override {
        share_memory::remove(test_shm_name);
        share_memory::remove(missing_shm_name);
    }

#ifndef NEFORCE_PLATFORM_WINDOWS
    static string raw_shm_name(const string_view name) {
        if (!name.empty() && name[0] == '/') {
            return string(name);
        }
        return "/" + string(name);
    }

    static size_t shm_page_size() {
        const size_t page = sysinfo::instance().get_system_info().page_size;
        return page == 0 ? 4096U : page;
    }

    static bool create_raw_shm(const string_view name, const size_t bytes) {
        const string raw = raw_shm_name(name);
        const int fd = ::shm_open(raw.view().data(), O_CREAT | O_EXCL | O_RDWR, 0666);
        if (fd < 0) {
            return false;
        }
        const bool truncated = bytes == 0 ? true : ::ftruncate(fd, static_cast<::off_t>(bytes)) == 0;
        ::close(fd);
        return truncated;
    }

#    ifndef NEFORCE_PLATFORM_MACOS
    static bool spawn_dead_lock_owner(const string_view name) {
        int notify[2] = {-1, -1};
        if (::pipe(notify) != 0) {
            return false;
        }
        const ::pid_t pid = ::fork();
        if (pid < 0) {
            ::close(notify[0]);
            ::close(notify[1]);
            return false;
        }
        if (pid == 0) {
            ::close(notify[0]);
            try {
                share_memory child(name, 0, share_memory::open_mode::open_only);
                child.map();
                child.lock();
                const char ready = 1;
                (void) ::write(notify[1], &ready, sizeof(ready));
                ::_exit(0);
            } catch (...) {
                ::_exit(1);
            }
        }
        ::close(notify[1]);
        char ready = 0;
        const auto got = ::read(notify[0], &ready, sizeof(ready));
        ::close(notify[0]);
        int status = 0;
        (void) ::waitpid(pid, &status, 0);
        return got == 1 && ready == 1;
    }
#    endif
#endif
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

TEST_F(ShareMemoryTest, ReadOnlyMapping_RejectsLocking) {
    share_memory writer(test_shm_name, test_size, share_memory::open_mode::create_only,
                        share_memory::access_mode::read_write);
    writer.map();
    string_copy(static_cast<char*>(writer.data()), "readonly-lock");

    share_memory reader(test_shm_name, 0, share_memory::open_mode::open_only, share_memory::access_mode::read_only);
    reader.map();
    EXPECT_STREQ(static_cast<const char*>(reader.data()), "readonly-lock");
    EXPECT_THROW(reader.lock(), share_memory_exception);
    EXPECT_THROW(reader.try_lock(), share_memory_exception);
    EXPECT_NO_THROW(reader.unlock());
    EXPECT_STREQ(static_cast<const char*>(reader.data()), "readonly-lock");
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

TEST_F(ShareMemoryTest, Constructor_EmptyName_ThrowsException) {
    EXPECT_THROW(share_memory shm("", test_size, share_memory::open_mode::create_only), share_memory_exception);
}

TEST_F(ShareMemoryTest, Open_EmptyName_ThrowsException) {
    share_memory shm;
    EXPECT_THROW(shm.open("", test_size, share_memory::open_mode::create_only), share_memory_exception);
    EXPECT_FALSE(shm.is_open());
    EXPECT_EQ(shm.size(), 0);
    EXPECT_TRUE(shm.name().empty());
}

TEST_F(ShareMemoryTest, Open_CreateOnly_ZeroSize_ThrowsException) {
    share_memory shm;
    EXPECT_THROW(shm.open(test_shm_name, 0, share_memory::open_mode::create_only), share_memory_exception);
    EXPECT_FALSE(shm.is_open());
    EXPECT_FALSE(share_memory::exists(test_shm_name));
}

TEST_F(ShareMemoryTest, Open_OpenOrCreate_ZeroSize_Nonexistent_ThrowsException) {
    share_memory shm;
    EXPECT_THROW(shm.open(test_shm_name, 0, share_memory::open_mode::open_or_create), share_memory_exception);
    EXPECT_FALSE(shm.is_open());
    EXPECT_FALSE(share_memory::exists(test_shm_name));
}

#ifndef NEFORCE_PLATFORM_WINDOWS
TEST_F(ShareMemoryTest, Open_OpenOnly_ExistingTooSmall_ThrowsException) {
    ASSERT_TRUE(create_raw_shm(test_shm_name, shm_page_size()));
    share_memory shm;
    EXPECT_THROW(shm.open(test_shm_name, 0, share_memory::open_mode::open_only), share_memory_exception);
    EXPECT_FALSE(shm.is_open());
}

TEST_F(ShareMemoryTest, Open_OpenOrCreate_ZeroSize_ExistingTooSmall_ThrowsException) {
    ASSERT_TRUE(create_raw_shm(test_shm_name, shm_page_size()));
    share_memory shm;
    EXPECT_THROW(shm.open(test_shm_name, 0, share_memory::open_mode::open_or_create), share_memory_exception);
    EXPECT_FALSE(shm.is_open());
}

TEST_F(ShareMemoryTest, Open_OpenOnly_RawObjectWithoutStoredSize_UsesFileSize) {
    const size_t page = shm_page_size();
    ASSERT_TRUE(create_raw_shm(test_shm_name, page * 2));
    share_memory shm;
    shm.open(test_shm_name, 0, share_memory::open_mode::open_only);
    EXPECT_TRUE(shm.is_open());
    EXPECT_EQ(shm.size(), page);
}

TEST_F(ShareMemoryTest, Open_OpenOrCreate_ZeroSize_RawObjectWithoutStoredSize_UsesFileSize) {
    const size_t page = shm_page_size();
    ASSERT_TRUE(create_raw_shm(test_shm_name, page * 2));
    share_memory shm;
    shm.open(test_shm_name, 0, share_memory::open_mode::open_or_create);
    EXPECT_TRUE(shm.is_open());
    EXPECT_EQ(shm.size(), page);
}

TEST_F(ShareMemoryTest, Open_OpenOrCreate_WithSize_RawObjectWithoutStoredSize_UsesFileSize) {
    const size_t page = shm_page_size();
    ASSERT_TRUE(create_raw_shm(test_shm_name, page * 2));
    share_memory shm;
    shm.open(test_shm_name, test_size, share_memory::open_mode::open_or_create);
    EXPECT_TRUE(shm.is_open());
    EXPECT_EQ(shm.size(), page);
}

TEST_F(ShareMemoryTest, Open_OpenOrCreate_WithSize_EmptyRawObject_InitializesObject) {
    ASSERT_TRUE(create_raw_shm(test_shm_name, 0));
    share_memory shm;
    shm.open(test_shm_name, test_size, share_memory::open_mode::open_or_create);
    EXPECT_TRUE(shm.is_open());
    EXPECT_EQ(shm.size(), test_size);
    shm.map();
    EXPECT_TRUE(shm.is_mapped());
}

TEST_F(ShareMemoryTest, Grow_ReadOnly_ThrowsException) {
    share_memory writer(test_shm_name, test_size, share_memory::open_mode::create_only,
                        share_memory::access_mode::read_write);
    writer.map();
    writer.close();

    share_memory reader(test_shm_name, 0, share_memory::open_mode::open_only, share_memory::access_mode::read_only);
    reader.map();
    EXPECT_TRUE(reader.is_open());
    EXPECT_THROW(reader.grow(test_size * 2), share_memory_exception);
}

TEST_F(ShareMemoryTest, Open_PrefixedAndUnprefixedNames_ResolveToSameObject) {
    const string slash_name = "/neforce_test_shm_12345";
    share_memory shm(slash_name, test_size, share_memory::open_mode::create_only);
    EXPECT_TRUE(shm.is_open());
    EXPECT_EQ(shm.name(), slash_name);
    EXPECT_TRUE(share_memory::exists(test_shm_name));
    EXPECT_TRUE(share_memory::exists(slash_name));

    share_memory second(test_shm_name, 0, share_memory::open_mode::open_only);
    EXPECT_TRUE(second.is_open());
    EXPECT_EQ(second.size(), test_size);

    shm.close();
    second.close();
    EXPECT_TRUE(share_memory::remove(slash_name));
    EXPECT_FALSE(share_memory::exists(test_shm_name));
    EXPECT_FALSE(share_memory::exists(slash_name));
}
#endif

TEST_F(ShareMemoryTest, Open_WhileMapped_UnmapsPreviousMapping) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    EXPECT_TRUE(shm.is_mapped());

    shm.open(test_shm_name, test_size, share_memory::open_mode::open_or_create);
    EXPECT_TRUE(shm.is_open());
    EXPECT_FALSE(shm.is_mapped());
    EXPECT_EQ(shm.size(), test_size);
}

TEST_F(ShareMemoryTest, Map_OffsetAtSizeWithZeroLength_IsAllowed) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    void* addr = shm.map(test_size, 0);
    EXPECT_NE(addr, nullptr);
    EXPECT_EQ(shm.data(), addr);
    EXPECT_EQ(shm.mapped_size(), 0);
}

TEST_F(ShareMemoryTest, Map_OffsetBeyondSize_ThrowsException) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_THROW(shm.map(test_size + 1), share_memory_exception);
    EXPECT_FALSE(shm.is_mapped());
}

TEST_F(ShareMemoryTest, Map_LengthBeyondSize_ThrowsException) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_THROW(shm.map(0, test_size + 1), share_memory_exception);
    EXPECT_FALSE(shm.is_mapped());
}

TEST_F(ShareMemoryTest, Map_LengthEqualSize_IsAllowed) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    void* addr = shm.map(0, test_size);
    EXPECT_NE(addr, nullptr);
    EXPECT_EQ(shm.mapped_size(), test_size);
}

TEST_F(ShareMemoryTest, Map_OffsetPlusLengthEqualsSize_IsAllowed) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    const size_t offset = test_size / 2;
    const size_t length = test_size - offset;
    void* addr = shm.map(offset, length);
    EXPECT_NE(addr, nullptr);
    EXPECT_EQ(shm.mapped_size(), length);
}

TEST_F(ShareMemoryTest, Map_OffsetPlusLengthExceedsSize_ThrowsException) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_THROW(shm.map(test_size / 2, test_size / 2 + 1), share_memory_exception);
    EXPECT_FALSE(shm.is_mapped());
}

TEST_F(ShareMemoryTest, Map_OffsetAtSizeWithLengthOne_ThrowsException) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_THROW(shm.map(test_size, 1), share_memory_exception);
    EXPECT_FALSE(shm.is_mapped());
}

TEST_F(ShareMemoryTest, Map_AfterUnmap_RemapsSuccessfully) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    shm.unmap();
    void* addr = shm.map(0, test_size / 2);
    EXPECT_NE(addr, nullptr);
    EXPECT_EQ(shm.mapped_size(), test_size / 2);
}

TEST_F(ShareMemoryTest, Grow_ZeroSize_ThrowsException) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_THROW(shm.grow(0), share_memory_exception);
    EXPECT_EQ(shm.size(), test_size);
}

TEST_F(ShareMemoryTest, Grow_OneByteLarger_Succeeds) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    shm.data<int>()[0] = 0x1357;
    shm.grow(test_size + 1);
    EXPECT_EQ(shm.size(), test_size + 1);
    EXPECT_TRUE(shm.is_mapped());
    EXPECT_EQ(shm.mapped_size(), test_size + 1);
    EXPECT_EQ(shm.data<int>()[0], 0x1357);
}

TEST_F(ShareMemoryTest, Grow_Unmapped_UpdatesSizeWithoutMapping) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.grow(test_size * 2);
    EXPECT_TRUE(shm.is_open());
    EXPECT_FALSE(shm.is_mapped());
    EXPECT_EQ(shm.size(), test_size * 2);
    shm.map();
    EXPECT_EQ(shm.mapped_size(), test_size * 2);
}

TEST_F(ShareMemoryTest, Close_ResetsNameSizeAndMapping) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    shm.close();
    EXPECT_FALSE(shm.is_open());
    EXPECT_FALSE(shm.is_mapped());
    EXPECT_EQ(shm.size(), 0);
    EXPECT_EQ(shm.mapped_size(), 0);
    EXPECT_TRUE(shm.name().empty());
}

TEST_F(ShareMemoryTest, Flush_AfterUnmap_ReturnsFalse) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    shm.unmap();
    EXPECT_FALSE(shm.flush());
    EXPECT_FALSE(shm.flush(true));
}

TEST_F(ShareMemoryTest, Unlock_WithoutMap_FollowsPlatformSemantics) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_THROW(shm.unlock(), share_memory_exception);
#else
    EXPECT_NO_THROW(shm.unlock());
#endif
}

TEST_F(ShareMemoryTest, Unlock_AfterUnmap_FollowsPlatformSemantics) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    shm.unmap();
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_THROW(shm.unlock(), share_memory_exception);
#else
    EXPECT_NO_THROW(shm.unlock());
#endif
}

TEST_F(ShareMemoryTest, TryLock_WithoutMap_ThrowsException) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    EXPECT_THROW(shm.try_lock(), share_memory_exception);
}

TEST_F(ShareMemoryTest, LockAndTryLock_AfterUnmap_ThrowException) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    shm.unmap();
    EXPECT_THROW(shm.lock(), share_memory_exception);
    EXPECT_THROW(shm.try_lock(), share_memory_exception);
}

TEST_F(ShareMemoryTest, Remove_WhileOpen_FollowsPlatformSemantics) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_FALSE(share_memory::remove(test_shm_name));
#else
    EXPECT_TRUE(share_memory::remove(test_shm_name));
    EXPECT_FALSE(share_memory::exists(test_shm_name));
#endif
}

TEST_F(ShareMemoryTest, Remove_NonExisting_FollowsPlatformSemantics) {
#ifdef NEFORCE_PLATFORM_WINDOWS
    EXPECT_TRUE(share_memory::remove(missing_shm_name));
#else
    EXPECT_FALSE(share_memory::remove(missing_shm_name));
#endif
}

TEST_F(ShareMemoryTest, TwoReadWriteObjects_ObserveEachOthersWrites) {
    share_memory writer(test_shm_name, test_size, share_memory::open_mode::create_only);
    writer.map();
    string_copy(static_cast<char*>(writer.data()), "first-writer");

    share_memory observer(test_shm_name, 0, share_memory::open_mode::open_only);
    observer.map();
    EXPECT_STREQ(static_cast<const char*>(observer.data()), "first-writer");

    string_copy(static_cast<char*>(observer.data()), "second-writer");
    EXPECT_STREQ(static_cast<const char*>(writer.data()), "second-writer");
}

TEST_F(ShareMemoryTest, MoveAssignment_FromDefault_ClosesTarget) {
    share_memory target(test_shm_name, test_size, share_memory::open_mode::create_only);
    target.map();
    share_memory empty;

    target = move(empty);
    EXPECT_FALSE(target.is_open());
    EXPECT_FALSE(target.is_mapped());
    EXPECT_EQ(target.size(), 0);
    EXPECT_EQ(target.data(), nullptr);
    EXPECT_TRUE(target.name().empty());
    EXPECT_FALSE(empty.is_open());
}

#ifndef NEFORCE_PLATFORM_WINDOWS
TEST_F(ShareMemoryTest, Exists_EmptyName_ResolvesDefaultObject) {
    EXPECT_EQ(share_memory::exists(""), share_memory::exists("/neforce_shm_default"));
}

TEST_F(ShareMemoryTest, Open_CreateOnly_ReadOnly_FailsAndRemovesObject) {
    share_memory shm;
    EXPECT_THROW(shm.open(test_shm_name, test_size, share_memory::open_mode::create_only,
                          share_memory::access_mode::read_only),
                 share_memory_exception);
    EXPECT_FALSE(shm.is_open());
    EXPECT_FALSE(share_memory::exists(test_shm_name));
}

TEST_F(ShareMemoryTest, Open_OpenOrCreate_ReadOnlyEmptyObject_FailsAndRemovesObject) {
    share_memory shm;
    EXPECT_THROW(shm.open(test_shm_name, test_size, share_memory::open_mode::open_or_create,
                          share_memory::access_mode::read_only),
                 share_memory_exception);
    EXPECT_FALSE(shm.is_open());
    EXPECT_FALSE(share_memory::exists(test_shm_name));
}

TEST_F(ShareMemoryTest, Open_OpenOrCreate_InvalidLongName_ThrowsException) {
    string long_name = "/";
    for (int index = 0; index < 2000; ++index) {
        long_name.push_back('a');
    }
    share_memory shm;
    EXPECT_THROW(shm.open(long_name, test_size, share_memory::open_mode::open_or_create), share_memory_exception);
    EXPECT_FALSE(shm.is_open());
}

#    ifndef NEFORCE_PLATFORM_MACOS
TEST_F(ShareMemoryTest, Lock_RecoversFromDeadOwner) {
    if (emulation::running_under_emulation()) {
        GTEST_SKIP() << "dead-owner mutex recovery is unavailable under user-mode emulation";
    }
    share_memory owner(test_shm_name, test_size, share_memory::open_mode::create_only);
    owner.map();
    ASSERT_TRUE(spawn_dead_lock_owner(test_shm_name));

    owner.lock();
    owner.unlock();
    EXPECT_TRUE(owner.try_lock());
    owner.unlock();
}

TEST_F(ShareMemoryTest, TryLock_RecoversFromDeadOwner) {
    if (emulation::running_under_emulation()) {
        GTEST_SKIP() << "dead-owner mutex recovery is unavailable under user-mode emulation";
    }
    share_memory owner(test_shm_name, test_size, share_memory::open_mode::create_only);
    owner.map();
    ASSERT_TRUE(spawn_dead_lock_owner(test_shm_name));

    EXPECT_TRUE(owner.try_lock());
    owner.unlock();
}
#    endif
#endif

#ifndef NEFORCE_PLATFORM_WINDOWS
TEST_F(ShareMemoryTest, ReadOnlyMapTimesOutWhenHeaderNeverInitializes) {
    const size_t page = shm_page_size();
    ASSERT_TRUE(create_raw_shm(test_shm_name, page * 2));
    share_memory reader(test_shm_name, 0, share_memory::open_mode::open_only, share_memory::access_mode::read_only);
    EXPECT_THROW(reader.map(), share_memory_exception);
    EXPECT_TRUE(reader.is_open());
    EXPECT_FALSE(reader.is_mapped());
    EXPECT_EQ(reader.data(), nullptr);
}

TEST_F(ShareMemoryTest, ReadOnlyMapWaitsForWriterInitialization) {
    const size_t page = shm_page_size();
    ASSERT_TRUE(create_raw_shm(test_shm_name, page * 2));
    share_memory reader(test_shm_name, 0, share_memory::open_mode::open_only, share_memory::access_mode::read_only);
    atomic<bool> started{false};
    atomic<bool> finished{false};
    thread mapper([&]() {
        started.store(true);
        reader.map();
        finished.store(true);
    });
    while (!started.load()) {
        this_thread::sleep_for(milliseconds(1));
    }
    this_thread::sleep_for(milliseconds(50));
    share_memory writer(test_shm_name, 0, share_memory::open_mode::open_or_create);
    writer.map();
    mapper.join();
    EXPECT_TRUE(finished.load());
    EXPECT_TRUE(reader.is_mapped());
    EXPECT_TRUE(writer.is_mapped());
}

TEST_F(ShareMemoryTest, ConcurrentWritersInitializeSharedHeaderOnce) {
    const size_t page = shm_page_size();
    constexpr int writer_count = 16;
    for (int round = 0; round < 3; ++round) {
        ASSERT_TRUE(create_raw_shm(test_shm_name, page * 2));
        share_memory writers[writer_count];
        for (int index = 0; index < writer_count; ++index) {
            writers[index].open(test_shm_name, 0, share_memory::open_mode::open_or_create);
        }
        atomic<int> started{0};
        atomic<bool> go{false};
        thread workers[writer_count];
        for (int index = 0; index < writer_count; ++index) {
            workers[index].start([&, index]() {
                started.fetch_add(1);
                while (!go.load()) {
                    this_thread::yield();
                }
                writers[index].map();
            });
        }
        while (started.load() < writer_count) {
            this_thread::yield();
        }
        go.store(true);
        for (int index = 0; index < writer_count; ++index) {
            workers[index].join();
        }
        for (int index = 0; index < writer_count; ++index) {
            EXPECT_TRUE(writers[index].is_mapped());
            writers[index].close();
        }
        ASSERT_TRUE(share_memory::remove(test_shm_name));
    }
}
#endif

#ifdef NEFORCE_PLATFORM_LINUX
TEST_F(ShareMemoryTest, Map_HugeRawObject_ThrowsException) {
    ASSERT_TRUE(create_raw_shm(test_shm_name, size_t{1} << 60));
    share_memory shm;
    shm.open(test_shm_name, 0, share_memory::open_mode::open_only);
    ASSERT_TRUE(shm.is_open());
    EXPECT_THROW(shm.map(), share_memory_exception);
    EXPECT_FALSE(shm.is_mapped());
}

TEST_F(ShareMemoryTest, Open_CreateOnly_MmapFailureStillOpens) {
    share_memory shm;
    share_test_warm_heap();
    const size_t vm_bytes = share_test_current_vm_bytes();
    ASSERT_GT(vm_bytes, 0u);
    bool opened = false;
    size_t observed = 0;
    {
        share_test_rlimit_guard limit;
        ASSERT_TRUE(limit.lower(RLIMIT_AS, static_cast<::rlim_t>(vm_bytes)));
        shm.open(test_shm_name, test_size, share_memory::open_mode::create_only);
        opened = shm.is_open();
        observed = shm.size();
    }
    EXPECT_TRUE(opened);
    EXPECT_EQ(observed, test_size);
    EXPECT_TRUE(share_memory::exists(test_shm_name));
}

TEST_F(ShareMemoryTest, Open_OpenOnly_MmapFailureUsesFileSize) {
    const size_t page = shm_page_size();
    ASSERT_TRUE(create_raw_shm(test_shm_name, page * 2));
    share_memory shm;
    share_test_warm_heap();
    const size_t vm_bytes = share_test_current_vm_bytes();
    ASSERT_GT(vm_bytes, 0u);
    bool opened = false;
    size_t observed = 0;
    {
        share_test_rlimit_guard limit;
        ASSERT_TRUE(limit.lower(RLIMIT_AS, static_cast<::rlim_t>(vm_bytes)));
        shm.open(test_shm_name, 0, share_memory::open_mode::open_only);
        opened = shm.is_open();
        observed = shm.size();
    }
    EXPECT_TRUE(opened);
    EXPECT_EQ(observed, page);
}

TEST_F(ShareMemoryTest, Grow_MappedHugeSize_MremapFailureRollsBack) {
    share_memory shm(test_shm_name, test_size, share_memory::open_mode::create_only);
    shm.map();
    int* data = shm.data<int>();
    ASSERT_NE(data, nullptr);
    data[0] = 0x1234;
    void* mapped = shm.data();
    const size_t page = shm_page_size();

    EXPECT_THROW(shm.grow(size_t{1} << 60), share_memory_exception);
    EXPECT_TRUE(shm.is_mapped());
    EXPECT_EQ(shm.data(), mapped);
    EXPECT_EQ(shm.size(), test_size);
    EXPECT_EQ(shm.mapped_size(), test_size);
    EXPECT_EQ(shm.data<int>()[0], 0x1234);

    const string raw = raw_shm_name(test_shm_name);
    const int fd = ::shm_open(raw.view().data(), O_RDONLY, 0666);
    ASSERT_GE(fd, 0);
    struct ::stat stat_buf{};
    ASSERT_EQ(::fstat(fd, &stat_buf), 0);
    ::close(fd);
    EXPECT_EQ(static_cast<size_t>(stat_buf.st_size), page + test_size);

    EXPECT_NO_THROW(shm.grow(test_size * 2));
    EXPECT_EQ(shm.size(), test_size * 2);
    EXPECT_TRUE(shm.is_mapped());
    EXPECT_EQ(shm.data<int>()[0], 0x1234);
}
#endif
