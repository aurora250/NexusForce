#include <NeForce/core/async/coroutine/frame_alloc.hpp>
#include <NeForce/core/typeinfo/types.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreCoroutineFrameAllocationTest, FrameIsAlignedAndWholeRequestedRangeIsWritable) {
    coroutine_frame_alloc::operator delete(nullptr, 0);
    for (const size_t size: {1u, 63u, 64u, 65u, 4097u}) {
        auto* address = coroutine_frame_alloc::operator new(size);
        ASSERT_NE(address, nullptr);
        EXPECT_EQ(reinterpret_cast<uintptr_t>(address) % 64u, 0u);
        auto* bytes = static_cast<byte_t*>(address);
        bytes[0] = 0x11;
        bytes[size - 1] = 0xFF;
        EXPECT_EQ(bytes[0], size == 1 ? 0xFF : 0x11);
        EXPECT_EQ(bytes[size - 1], 0xFF);
        coroutine_frame_alloc::operator delete(address, size);
    }
}
