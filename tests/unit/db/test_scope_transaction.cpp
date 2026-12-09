#include <NeForce/db/scope_transaction.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct MockTransaction {
        int begin_calls = 0;
        int commit_calls = 0;
        int rollback_calls = 0;

        void begin() { ++begin_calls; }
        void commit() { ++commit_calls; }
        void rollback() { ++rollback_calls; }
    };
} // namespace


class ScopeTransactionTest : public ::testing::Test {
protected:
    MockTransaction mock;
};

TEST_F(ScopeTransactionTest, ConstructorCallsBegin) {
    scope_transaction tx{mock};
    EXPECT_EQ(mock.begin_calls, 1);
    EXPECT_EQ(mock.commit_calls, 0);
    EXPECT_EQ(mock.rollback_calls, 0);
}

TEST_F(ScopeTransactionTest, DestructorRollsBackWhenNotCommitted) {
    {
        scope_transaction tx{mock};
        EXPECT_EQ(mock.begin_calls, 1);
    }
    EXPECT_EQ(mock.rollback_calls, 1);
    EXPECT_EQ(mock.commit_calls, 0);
}

TEST_F(ScopeTransactionTest, CommitCallsCommitAndPreventsRollback) {
    {
        scope_transaction tx{mock};
        tx.commit();
        EXPECT_EQ(mock.commit_calls, 1);
        EXPECT_TRUE(tx.committed());
    }
    EXPECT_EQ(mock.rollback_calls, 0);
    EXPECT_EQ(mock.commit_calls, 1);
}

TEST_F(ScopeTransactionTest, DoubleCommitIsIdempotent) {
    scope_transaction tx{mock};
    tx.commit();
    tx.commit();
    EXPECT_EQ(mock.commit_calls, 1);
}

TEST_F(ScopeTransactionTest, CommittedReturnsFalseBeforeCommit) {
    scope_transaction tx{mock};
    EXPECT_FALSE(tx.committed());
    tx.commit();
    EXPECT_TRUE(tx.committed());
}

TEST_F(ScopeTransactionTest, MoveConstructorTransfersOwnership) {
    {
        scope_transaction tx1{mock};
        EXPECT_EQ(mock.begin_calls, 1);

        scope_transaction tx2{move(tx1)};
        EXPECT_EQ(mock.begin_calls, 1);
        EXPECT_EQ(mock.commit_calls, 0);
        EXPECT_EQ(mock.rollback_calls, 0);
    }
    EXPECT_EQ(mock.rollback_calls, 1);
}

TEST_F(ScopeTransactionTest, MoveAssignmentRollsBackCurrentAndTransfers) {
    MockTransaction mock2;
    {
        scope_transaction tx1{mock};
        scope_transaction tx2{mock2};
        EXPECT_EQ(mock.begin_calls, 1);
        EXPECT_EQ(mock2.begin_calls, 1);

        tx2 = move(tx1);
        EXPECT_EQ(mock2.rollback_calls, 1);
        EXPECT_EQ(mock.commit_calls, 0);
    }
    EXPECT_EQ(mock.rollback_calls, 1);
}

TEST_F(ScopeTransactionTest, MovedFromDoesNotRollback) {
    scope_transaction tx1{mock};
    scope_transaction tx2{move(tx1)};
    EXPECT_EQ(mock.rollback_calls, 0);
}

TEST_F(ScopeTransactionTest, MakeTransactionCreatesGuard) {
    auto tx = make_transaction(mock);
    EXPECT_EQ(mock.begin_calls, 1);
    tx.commit();
    EXPECT_TRUE(tx.committed());
}

TEST_F(ScopeTransactionTest, NoBeginOnMovedFrom) {
    scope_transaction tx1{mock};
    EXPECT_EQ(mock.begin_calls, 1);
    scope_transaction tx2{move(tx1)};
    EXPECT_EQ(mock.begin_calls, 1);
}
