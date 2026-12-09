#include <NeForce/core/hash/sha384.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    byte_vector bytes_of(const char* text) {
        return byte_vector(reinterpret_cast<const byte_t*>(text), string_length(text));
    }
} // namespace


TEST(Sha384Test, EmptyInput) {
    EXPECT_EQ(to_hex(SHA384::hash(const_byte_view())),
              "38b060a751ac96384cd9327eb1b1e36a21fdb71114be07434c0cc7bf63f6e1da274edebfe76f65fbd51ad2f14898b95b");
    EXPECT_EQ(SHA384::hash(const_byte_view()).size(), 48u);
}

TEST(Sha384Test, AbcVector) {
    EXPECT_EQ(SHA384::hash_hex(bytes_of("abc").view()),
              "cb00753f45a35e8bb5a03d699ac65007272c32ab0eded1631a8b605a43ff5bed8086072ba1e7cc2358baeca134c825a7");
}

TEST(Sha384Test, LongVector) {
    const string_view text = "abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmnoijklmnopjklmnopqklmnopqrl"
                             "mnopqrsmnopqrstnopqrstu";
    const byte_vector data(reinterpret_cast<const byte_t*>(text.data()), text.size());
    EXPECT_EQ(SHA384::hash_hex(data.view()),
              "09330c33f71147e83d192fc782cd1b4753111b173b3b05d22fa08086e3b0f712fcc7c71a557e2db966c3e9fa91746039");
}
