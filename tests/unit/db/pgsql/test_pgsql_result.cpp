#include <NeForce/db/pgsql/pgsql_result.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_SUPPORT_POSTGRESQL
using namespace neforce;

class PgsqlResultTest : public ::testing::Test {};

TEST_F(PgsqlResultTest, NullResultIsEmpty) {
    pgsql_tb_result result{nullptr, true};
    EXPECT_TRUE(result.empty());
}

TEST_F(PgsqlResultTest, NullResultHasZeroRows) {
    pgsql_tb_result result{nullptr, true};
    EXPECT_EQ(result.row_count(), 0);
    EXPECT_EQ(result.column_count(), 0);
}

#endif
