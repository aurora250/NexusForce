#include <NeForce/db/db_interface.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class ColumnMetaTest : public ::testing::Test {};

TEST_F(ColumnMetaTest, DefaultValues) {
    column_meta meta;
    EXPECT_TRUE(meta.name.empty());
    EXPECT_EQ(meta.type, 0);
    EXPECT_EQ(meta.max_length, 0);
    EXPECT_TRUE(meta.nullable);
}

TEST_F(ColumnMetaTest, CanSetName) {
    column_meta meta;
    meta.name = "user_id";
    EXPECT_EQ(meta.name, "user_id");
}

TEST_F(ColumnMetaTest, CanSetType) {
    column_meta meta;
    meta.type = 3;
    EXPECT_EQ(meta.type, 3);
}

TEST_F(ColumnMetaTest, CanSetMaxLength) {
    column_meta meta;
    meta.max_length = 255;
    EXPECT_EQ(meta.max_length, 255);
}

TEST_F(ColumnMetaTest, CanSetNullable) {
    column_meta meta;
    meta.nullable = false;
    EXPECT_FALSE(meta.nullable);
}

TEST_F(ColumnMetaTest, CopyConstruction) {
    column_meta meta;
    meta.name = "email";
    meta.type = 5;
    meta.max_length = 128;
    meta.nullable = false;

    column_meta copy{meta};
    EXPECT_EQ(copy.name, "email");
    EXPECT_EQ(copy.type, 5);
    EXPECT_EQ(copy.max_length, 128);
    EXPECT_FALSE(copy.nullable);
}
