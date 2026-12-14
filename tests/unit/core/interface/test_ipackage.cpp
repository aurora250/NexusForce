#include <NeForce/core/interface/ipackage.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(IPackageTest, ExposesUnderlyingRepresentationAndSwapsPayloads) {
    integer64 positive(8);
    integer64 negative(-6);
    ipackage<integer64, int64_t>& package = positive;
    EXPECT_EQ(package.to_int64(), 8);
    EXPECT_EQ(package.bytes(), sizeof(int64_t));
    EXPECT_EQ(package.bits(), 64u);
    package.swap(negative);
    EXPECT_EQ(static_cast<int64_t>(package), -6);
    EXPECT_EQ(negative.value(), 8);
    EXPECT_EQ(package.to_hash(), hash<int64_t>{}(-6));
}

TEST(IPackageTest, FailedArithmeticLeavesValueUnchangedAndMaxWidthShiftIsValid) {
    integer64 value(-7);
    ipackage<integer64, int64_t>& package = value;
    EXPECT_THROW(package.operator/=(integer64(0)), math_exception);
    EXPECT_EQ(value.value(), -7);
    uinteger64 bit(1);
    auto& shifted = static_cast<ipackage<uinteger64, uint64_t>&>(bit);
    shifted <<= 63;
    EXPECT_EQ(bit.value(), uint64_t{1} << 63);
    EXPECT_THROW(shifted <<= 64, value_exception);
    EXPECT_THROW(shifted >>= 64, value_exception);
    EXPECT_EQ(bit.value(), uint64_t{1} << 63);
    shifted >>= 63;
    EXPECT_EQ(bit.value(), 1u);
}
