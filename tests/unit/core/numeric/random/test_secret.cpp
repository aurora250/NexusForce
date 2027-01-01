#include <NeForce/core/numeric/random/secret.hpp>
#include <NeForce/core/exception/system_exception.hpp>
#include <helper/io_interposition.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_PLATFORM_LINUX
#    include <cerrno>
#    include <cstddef>
#    include <dlfcn.h>
#    include <sys/random.h>
#    include <sys/types.h>
#endif
using namespace neforce;

#ifdef NEFORCE_PLATFORM_LINUX
extern "C" __attribute__((visibility("default"))) ssize_t getrandom(void* buffer, const size_t length,
                                                                    const unsigned int flags) {
    if (test::io_hooks().getrandom_hook != nullptr) {
        int error = 0;
        const ssize_t hooked = test::io_hooks().getrandom_hook(buffer, length, flags, error);
        if (hooked != -2) {
            errno = error;
            return hooked;
        }
    }
    static auto real_getrandom =
            reinterpret_cast<ssize_t (*)(void*, size_t, unsigned int)>(::dlsym(RTLD_NEXT, "getrandom"));
    if (real_getrandom == nullptr) {
        errno = ENOSYS;
        return -1;
    }
    return real_getrandom(buffer, length, flags);
}

namespace {
    struct io_step {
        ssize_t result;
        int error;
    };

    io_step getrandom_steps[8];
    size_t getrandom_step_count = 0;
    size_t getrandom_step_index = 0;
    io_step read_steps[8];
    size_t read_step_count = 0;
    size_t read_step_index = 0;
    bool open_hook_active = false;
    int open_hook_result = -1;
    int open_hook_error = 0;

    void fill_bytes(void* buffer, const size_t count) {
        auto* bytes = static_cast<unsigned char*>(buffer);
        for (size_t index = 0; index < count; ++index) {
            bytes[index] = 0x5A;
        }
    }

    void add_getrandom_step(const ssize_t result, const int error) {
        getrandom_steps[getrandom_step_count++] = io_step{result, error};
    }

    void add_read_step(const ssize_t result, const int error) {
        read_steps[read_step_count++] = io_step{result, error};
    }

    ssize_t fake_getrandom(void* buffer, const size_t length, unsigned int, int& error) {
        if (getrandom_step_index >= getrandom_step_count) {
            fill_bytes(buffer, length);
            error = 0;
            return static_cast<ssize_t>(length);
        }
        const io_step step = getrandom_steps[getrandom_step_index++];
        error = step.error;
        if (step.result > 0) {
            const size_t bytes = static_cast<size_t>(step.result) < length ? static_cast<size_t>(step.result) : length;
            fill_bytes(buffer, bytes);
        }
        return step.result;
    }

    ssize_t fake_read(int, void* buffer, const size_t count, int& error) {
        if (read_step_index >= read_step_count) {
            fill_bytes(buffer, count);
            error = 0;
            return static_cast<ssize_t>(count);
        }
        const io_step step = read_steps[read_step_index++];
        error = step.error;
        if (step.result > 0) {
            const size_t bytes = static_cast<size_t>(step.result) < count ? static_cast<size_t>(step.result) : count;
            fill_bytes(buffer, bytes);
        }
        return step.result;
    }

    int fake_open(const char*, int, unsigned int, bool, int& error) {
        if (!open_hook_active) {
            return -2;
        }
        error = open_hook_error;
        return open_hook_result;
    }

    struct io_scope {
        io_scope() {
            getrandom_step_count = 0;
            getrandom_step_index = 0;
            read_step_count = 0;
            read_step_index = 0;
            open_hook_active = false;
            test::io_hooks().getrandom_hook = &fake_getrandom;
            test::io_hooks().open_hook = &fake_open;
            test::io_hooks().read_hook = &fake_read;
        }

        ~io_scope() {
            test::io_hooks().getrandom_hook = nullptr;
            test::io_hooks().open_hook = nullptr;
            test::io_hooks().read_hook = nullptr;
        }
    };

    void set_open_result(const int result, const int error) {
        open_hook_active = true;
        open_hook_result = result;
        open_hook_error = error;
    }
} // namespace
#endif


TEST(SecretTest, SystemSupported) { EXPECT_TRUE(secret::system_supported()); }

TEST(SecretTest, NextIntMaxBoundary) {
    EXPECT_EQ(secret::next_int(0), 0);
    EXPECT_EQ(secret::next_int(1), 0);
    for (int i = 0; i < 50; ++i) {
        int val = secret::next_int(10);
        EXPECT_GE(val, 0);
        EXPECT_LT(val, 10);
    }
}

TEST(SecretTest, NextIntMinMax) {
    for (int i = 0; i < 50; ++i) {
        int val = secret::next_int(5, 15);
        EXPECT_GE(val, 5);
        EXPECT_LT(val, 15);
    }
    EXPECT_EQ(secret::next_int(15, 5), 15);
    EXPECT_EQ(secret::next_int(3, 3), 3);
}

TEST(SecretTest, NextIntFullRange) {
    for (int i = 0; i < 50; ++i) {
        int val = secret::next_int<int>();
        EXPECT_GE(val, numeric_traits<int>::min());
        EXPECT_LE(val, numeric_traits<int>::max());
    }
    for (int i = 0; i < 50; ++i) {
        unsigned int val = secret::next_int<unsigned int>();
        EXPECT_LE(val, numeric_traits<unsigned int>::max());
    }
    for (int i = 0; i < 50; ++i) {
        short val = secret::next_int<short>();
        EXPECT_GE(val, numeric_traits<short>::min());
        EXPECT_LE(val, numeric_traits<short>::max());
    }
    for (int i = 0; i < 50; ++i) {
        int64_t val = secret::next_int<int64_t>();
        EXPECT_GE(val, numeric_traits<int64_t>::min());
        EXPECT_LE(val, numeric_traits<int64_t>::max());
    }
    for (int i = 0; i < 50; ++i) {
        uint64_t val = secret::next_int<uint64_t>();
        EXPECT_LE(val, numeric_traits<uint64_t>::max());
    }
}

TEST(SecretTest, NextUint64Max) {
    EXPECT_EQ(secret::next_uint64(0), 0u);
    EXPECT_EQ(secret::next_uint64(1), 0u);
    for (int i = 0; i < 50; ++i) {
        uint64_t val = secret::next_uint64(999);
        EXPECT_LT(val, 999u);
    }
}

TEST(SecretTest, NextUint64Full) {
    for (int i = 0; i < 50; ++i) {
        uint64_t val = secret::next_uint64();
        EXPECT_LE(val, numeric_traits<uint64_t>::max());
    }
}

TEST(SecretTest, NextFloat) {
    for (int i = 0; i < 50; ++i) {
        float val = secret::next_float<float>();
        EXPECT_GE(val, 0.0f);
        EXPECT_LE(val, 1.0f);
    }
    for (int i = 0; i < 50; ++i) {
        double val = secret::next_float<double>();
        EXPECT_GE(val, 0.0);
        EXPECT_LE(val, 1.0);
    }
}

TEST(SecretTest, NextFloatMinMax) {
    for (int i = 0; i < 50; ++i) {
        double val = secret::next_float(0.5, 2.5);
        EXPECT_GE(val, 0.5);
        EXPECT_LE(val, 2.5);
    }
    EXPECT_EQ(secret::next_float(2.5, 0.5), 2.5);
    EXPECT_EQ(secret::next_float(7.0, 7.0), 7.0);
}

TEST(SecretTest, NextFloatMax) {
    for (int i = 0; i < 50; ++i) {
        double val = secret::next_float(50.0);
        EXPECT_GE(val, 0.0);
        EXPECT_LE(val, 50.0);
    }
}

TEST(SecretTest, NegativeAndUnitBoundsReturnZero) {
    EXPECT_EQ(secret::next_int(-5), 0);
    const int bounded = secret::next_int(-5, 3);
    EXPECT_GE(bounded, -5);
    EXPECT_LT(bounded, 3);
    EXPECT_EQ(secret::next_int(3, -5), 3);
    EXPECT_EQ(secret::next_int<int64_t>(0), 0);
    for (int i = 0; i < 32; ++i) {
        const auto value = secret::next_int<int8_t>(-10, 10);
        EXPECT_GE(value, -10);
        EXPECT_LT(value, 10);
    }
}

TEST(SecretTest, Uint64MaxBoundNeverReachesBound) {
    for (int i = 0; i < 32; ++i) {
        const uint64_t value = secret::next_uint64(numeric_traits<uint64_t>::max());
        EXPECT_LT(value, numeric_traits<uint64_t>::max());
    }
}

TEST(SecretTest, FloatMinMaxVariantsStayWithinBounds) {
    for (int i = 0; i < 32; ++i) {
        const float value = secret::next_float(1.5f, 4.5f);
        EXPECT_GE(value, 1.5f);
        EXPECT_LE(value, 4.5f);
        const float upper = secret::next_float(2.5f);
        EXPECT_GE(upper, 0.0f);
        EXPECT_LE(upper, 2.5f);
        const double reversed = secret::next_float(8.0, 1.0);
        EXPECT_DOUBLE_EQ(reversed, 8.0);
    }
}

#ifdef NEFORCE_PLATFORM_LINUX
TEST(SecretTest, SystemSupportedFallsBackToUrandom) {
    io_scope scope;
    add_getrandom_step(-1, EIO);
    set_open_result(1000000, 0);
    EXPECT_TRUE(secret::system_supported());
}

TEST(SecretTest, SystemSupportedRejectsUnavailableUrandom) {
    io_scope scope;
    add_getrandom_step(-1, EIO);
    set_open_result(-1, ENOENT);
    EXPECT_FALSE(secret::system_supported());
}

TEST(SecretTest, GetRandomHandlesInterruptedGetrandom) {
    io_scope scope;
    add_getrandom_step(-1, EINTR);
    add_getrandom_step(8, 0);
    EXPECT_EQ(secret::next_uint64(), 0x5A5A5A5A5A5A5A5AULL);
}

TEST(SecretTest, GetRandomRejectsUnexpectedGetrandomError) {
    io_scope scope;
    add_getrandom_step(-1, EIO);
    EXPECT_THROW(static_cast<void>(secret::next_uint64()), device_exception);
}

TEST(SecretTest, GetRandomRetriesZeroGetrandom) {
    io_scope scope;
    add_getrandom_step(0, 0);
    add_getrandom_step(8, 0);
    EXPECT_EQ(secret::next_uint64(), 0x5A5A5A5A5A5A5A5AULL);
}

TEST(SecretTest, GetRandomFallsBackOnEnosys) {
    io_scope scope;
    add_getrandom_step(-1, ENOSYS);
    set_open_result(1000000, 0);
    add_read_step(8, 0);
    EXPECT_EQ(secret::next_uint64(), 0x5A5A5A5A5A5A5A5AULL);
}

TEST(SecretTest, GetRandomFallsBackAfterPartialGetrandom) {
    io_scope scope;
    add_getrandom_step(4, 0);
    add_getrandom_step(-1, ENOSYS);
    set_open_result(1000000, 0);
    add_read_step(4, 0);
    EXPECT_EQ(secret::next_uint64(), 0x5A5A5A5A5A5A5A5AULL);
}

TEST(SecretTest, GetRandomFallbackOpenFailure) {
    io_scope scope;
    add_getrandom_step(-1, ENOSYS);
    set_open_result(-1, ENOENT);
    EXPECT_THROW(static_cast<void>(secret::next_uint64()), file_exception);
}

TEST(SecretTest, GetRandomFallbackHandlesInterruptedRead) {
    io_scope scope;
    add_getrandom_step(-1, ENOSYS);
    set_open_result(1000000, 0);
    add_read_step(-1, EINTR);
    add_read_step(8, 0);
    EXPECT_EQ(secret::next_uint64(), 0x5A5A5A5A5A5A5A5AULL);
}

TEST(SecretTest, GetRandomFallbackRejectsReadFailure) {
    io_scope scope;
    add_getrandom_step(-1, ENOSYS);
    set_open_result(1000000, 0);
    add_read_step(-1, EIO);
    EXPECT_THROW(static_cast<void>(secret::next_uint64()), system_exception);
}

TEST(SecretTest, GetRandomFallbackRejectsUnexpectedEof) {
    io_scope scope;
    add_getrandom_step(-1, ENOSYS);
    set_open_result(1000000, 0);
    add_read_step(0, 0);
    add_read_step(8, 0);
    EXPECT_THROW(static_cast<void>(secret::next_uint64()), system_exception);
}

TEST(SecretTest, GetRandomFillsExactlyWithoutFallback) {
    io_scope scope;
    add_getrandom_step(8, 0);
    set_open_result(-1, ENOENT);
    EXPECT_EQ(secret::next_uint64(), 0x5A5A5A5A5A5A5A5AULL);
}
#endif
