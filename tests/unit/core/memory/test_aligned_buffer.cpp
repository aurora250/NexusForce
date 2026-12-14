#include <NeForce/core/memory/aligned_buffer.hpp>
#include <NeForce/core/memory/construct.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct alignas(64) tracked_value {
        int& alive_;
        int value_;

        tracked_value(int& alive, int value) :
        alive_(alive),
        value_(value) {
            ++alive_;
        }
        ~tracked_value() { --alive_; }
    };
} // namespace


TEST(CoreAlignedBufferTest, RawStorageHonorsAlignmentAndCanBeReused) {
    aligned_buffer<tracked_value> storage(nullptr);
    EXPECT_EQ(reinterpret_cast<uintptr_t>(storage.addr()) % alignof(tracked_value), 0u);
    int alive = 0;
    for (int value: {7, -1}) {
        EXPECT_EQ(alive, 0);
        auto* item = construct(storage.ptr(), alive, value);
        const auto& readonly = storage;
        EXPECT_EQ(readonly.ptr(), item);
        EXPECT_EQ(readonly.addr(), static_cast<const void*>(item));
        EXPECT_EQ(item->value_, value);
        EXPECT_EQ(alive, 1);
        destroy(item);
    }
    EXPECT_EQ(alive, 0);
}
