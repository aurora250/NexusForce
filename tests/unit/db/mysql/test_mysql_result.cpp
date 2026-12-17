#include <NeForce/db/mysql/mysql_result.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_SUPPORT_MYSQL
using namespace neforce;

class MysqlResultTest : public ::testing::Test {};

TEST_F(MysqlResultTest, DefaultConstructorCreatesEmpty) {
    mysql_result result;
    EXPECT_TRUE(result.empty());
    EXPECT_EQ(result.row_count(), 0);
    EXPECT_EQ(result.column_count(), 0);
}

TEST_F(MysqlResultTest, DefaultNextReturnsFalse) {
    mysql_result result;
    EXPECT_FALSE(result.next());
    EXPECT_TRUE(result.column_names().empty());
    EXPECT_TRUE(result.column_types().empty());
}

#endif
