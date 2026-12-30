#include <NeForce/db/database_pool.hpp>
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

class DatabasePoolTest : public ::testing::Test {
protected:
    void SetUp() override {
#ifndef NEFORCE_SUPPORT_DB
        GTEST_SKIP() << "database support is disabled";
#endif
    }

    db_config config{db_config::for_sqlite(":memory:")};
};

TEST_F(DatabasePoolTest, UnsupportedDatabaseTypeThrows) {
    EXPECT_THROW(database_pool(static_cast<db_type>(0), config), value_exception);
}

TEST_F(DatabasePoolTest, InitialConnectionFailureThrows) {
    db_config bad = db_config::for_sqlite("nexusforce_missing_pool_dir/db.sqlite");
    database_pool::pool_config cfg;
    cfg.init_size = 1;
    cfg.min_size = 1;
    cfg.max_size = 1;
    EXPECT_THROW(database_pool(db_type::sqlite3, bad, cfg), database_exception);
}

TEST_F(DatabasePoolTest, ConfigNormalizationAndTimeoutAcquire) {
    database_pool::pool_config cfg;
    cfg.init_size = 10;
    cfg.min_size = 0;
    cfg.max_size = 0;
    cfg.acquire_timeout = milliseconds{20};
    database_pool pool(db_type::sqlite3, config, cfg);
    EXPECT_TRUE(pool.is_running());
    EXPECT_EQ(pool.total_count(), 1u);
    EXPECT_EQ(pool.idle_count(), 1u);
    EXPECT_EQ(pool.active_count(), 0u);
    auto first = pool.get_connect_for(milliseconds{50});
    ASSERT_NE(first, nullptr);
    EXPECT_EQ(pool.total_count(), 1u);
    EXPECT_EQ(pool.idle_count(), 0u);
    EXPECT_EQ(pool.active_count(), 1u);
    auto second = pool.get_connect_for(milliseconds{10});
    EXPECT_EQ(second, nullptr);
    first.reset();
    EXPECT_EQ(pool.idle_count(), 1u);
    EXPECT_EQ(pool.active_count(), 0u);
}

TEST_F(DatabasePoolTest, ReplenishAndInterfaceAcquire) {
    database_pool::pool_config cfg;
    cfg.init_size = 1;
    cfg.min_size = 1;
    cfg.max_size = 2;
    database_pool pool(db_type::sqlite3, config, cfg);
    auto first = pool.get_connect();
    ASSERT_NE(first, nullptr);
    auto second = pool.get_connect_for(milliseconds{500});
    ASSERT_NE(second, nullptr);
    EXPECT_TRUE(second->is_valid());
    EXPECT_EQ(pool.total_count(), 2u);
    first.reset();
    second.reset();
    EXPECT_EQ(pool.total_count(), 2u);
    EXPECT_EQ(pool.idle_count(), 2u);
    EXPECT_EQ(pool.active_count(), 0u);
    auto tb = pool.get_tb_connect();
    ASSERT_NE(tb, nullptr);
    EXPECT_TRUE(tb->update("CREATE TABLE pool_t (id INTEGER)"));
    tb.reset();
    auto wrong_depth = pool.get_kv_connect();
    EXPECT_EQ(wrong_depth, nullptr);
    auto wrong_timeout = pool.get_kv_connect_for(milliseconds{50});
    EXPECT_EQ(wrong_timeout, nullptr);
    EXPECT_EQ(pool.idle_count(), 2u);
}

TEST_F(DatabasePoolTest, InvalidConnectionIsDiscardedOnReturn) {
    database_pool::pool_config cfg;
    cfg.init_size = 2;
    cfg.min_size = 1;
    cfg.max_size = 2;
    database_pool pool(db_type::sqlite3, config, cfg);
    EXPECT_EQ(pool.total_count(), 2u);
    EXPECT_EQ(pool.idle_count(), 2u);
    auto conn = pool.get_connect();
    ASSERT_NE(conn, nullptr);
    EXPECT_EQ(pool.active_count(), 1u);
    conn->close();
    conn.reset();
    EXPECT_EQ(pool.active_count(), 0u);
    EXPECT_EQ(pool.total_count(), 1u);
    EXPECT_EQ(pool.idle_count(), 1u);
    auto valid = pool.get_connect();
    ASSERT_NE(valid, nullptr);
    EXPECT_TRUE(valid->is_valid());
    valid.reset();
}

TEST_F(DatabasePoolTest, WarmUpStopAndIdempotentStop) {
    database_pool::pool_config cfg;
    cfg.init_size = 1;
    cfg.min_size = 1;
    cfg.max_size = 3;
    database_pool pool(db_type::sqlite3, config, cfg);
    EXPECT_EQ(pool.total_count(), 1u);
    EXPECT_EQ(pool.idle_count(), 1u);
    pool.warm_up(10);
    EXPECT_EQ(pool.total_count(), 3u);
    EXPECT_EQ(pool.idle_count(), 3u);
    EXPECT_EQ(pool.active_count(), 0u);
    pool.warm_up(0);
    pool.warm_up(5);
    EXPECT_EQ(pool.total_count(), 3u);
    EXPECT_EQ(pool.idle_count(), 3u);
    auto held = pool.get_connect();
    ASSERT_NE(held, nullptr);
    EXPECT_EQ(pool.idle_count(), 2u);
    EXPECT_EQ(pool.active_count(), 1u);
    pool.stop();
    EXPECT_FALSE(pool.is_running());
    EXPECT_EQ(pool.idle_count(), 0u);
    EXPECT_EQ(pool.total_count(), 0u);
    pool.warm_up(1);
    pool.stop();
    held.reset();
    EXPECT_FALSE(pool.is_running());
}

TEST_F(DatabasePoolTest, WarmUpCappedByMaxSize) {
    database_pool::pool_config cfg;
    cfg.init_size = 1;
    cfg.min_size = 1;
    cfg.max_size = 3;
    database_pool pool(db_type::sqlite3, config, cfg);
    EXPECT_EQ(pool.total_count(), 1u);
    pool.warm_up(10);
    EXPECT_EQ(pool.total_count(), 3u);
    EXPECT_EQ(pool.idle_count(), 3u);
    EXPECT_EQ(pool.active_count(), 0u);
}

TEST_F(DatabasePoolTest, ScannerReclaimsExpiredIdleConnections) {
    database_pool::pool_config cfg;
    cfg.init_size = 2;
    cfg.min_size = 1;
    cfg.max_size = 2;
    cfg.max_idle_time = seconds{2};
    database_pool pool(db_type::sqlite3, config, cfg);
    EXPECT_EQ(pool.total_count(), 2u);
    EXPECT_EQ(pool.idle_count(), 2u);
    const auto deadline = steady_clock::now() + milliseconds{4500};
    while (pool.total_count() > 1u && steady_clock::now() < deadline) {
        this_thread::sleep_for(milliseconds{20});
    }
    EXPECT_EQ(pool.total_count(), 1u);
    EXPECT_EQ(pool.idle_count(), 1u);
    EXPECT_EQ(pool.active_count(), 0u);
}
