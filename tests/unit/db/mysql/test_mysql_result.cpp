#include <NeForce/db/mysql/mysql_result.hpp>
#include <gtest/gtest.h>
using namespace neforce;
#ifdef NEFORCE_SUPPORT_MYSQL

class MysqlResultTest : public ::testing::Test {};

TEST_F(MysqlResultTest, DefaultConstructorCreatesEmpty) {
    mysql_result result;
    EXPECT_TRUE(result.empty());
    EXPECT_EQ(result.row_count(), 0);
    EXPECT_EQ(result.column_count(), 0);
}

#endif
