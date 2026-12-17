#include <NeForce/db/db_config.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class DbConfigTest : public ::testing::Test {};

TEST_F(DbConfigTest, DefaultHostIsLocalhost) {
    db_config cfg;
    EXPECT_EQ(cfg.host, "127.0.0.1");
}

TEST_F(DbConfigTest, FieldsAreDefaultInitialized) {
    db_config cfg;
    EXPECT_TRUE(cfg.username.empty());
    EXPECT_TRUE(cfg.password.empty());
    EXPECT_TRUE(cfg.database.empty());
    EXPECT_TRUE(cfg.charset.empty());
}

TEST_F(DbConfigTest, CopyConstructor) {
    db_config cfg;
    cfg.username = "admin";
    cfg.password = "secret";
    cfg.database = "testdb";
    cfg.host = "10.0.0.1";

    db_config copy{cfg};
    EXPECT_EQ(copy.username, "admin");
    EXPECT_EQ(copy.password, "secret");
    EXPECT_EQ(copy.database, "testdb");
    EXPECT_EQ(copy.host, "10.0.0.1");
}

TEST_F(DbConfigTest, CopyAssignment) {
    db_config cfg;
    cfg.username = "admin";
    cfg.database = "testdb";

    db_config assigned;
    assigned = cfg;
    EXPECT_EQ(assigned.username, "admin");
    EXPECT_EQ(assigned.database, "testdb");
}

TEST_F(DbConfigTest, MoveConstructor) {
    db_config cfg;
    cfg.username = "admin";
    cfg.database = "testdb";

    db_config moved{move(cfg)};
    EXPECT_EQ(moved.username, "admin");
    EXPECT_EQ(moved.database, "testdb");
}

TEST_F(DbConfigTest, MoveAssignment) {
    db_config cfg;
    cfg.username = "admin";
    cfg.database = "testdb";

    db_config assigned;
    assigned = move(cfg);
    EXPECT_EQ(assigned.username, "admin");
    EXPECT_EQ(assigned.database, "testdb");
}

TEST_F(DbConfigTest, ForSqliteSetsCorrectDefaults) {
    db_config cfg = db_config::for_sqlite("test.db");
    EXPECT_EQ(cfg.database, "test.db");
    EXPECT_EQ(cfg.host, "127.0.0.1");
}

TEST_F(DbConfigTest, ForSqliteEmptyFile) {
    db_config cfg = db_config::for_sqlite("");
    EXPECT_TRUE(cfg.database.empty());
}

TEST_F(DbConfigTest, ForMysqlSetsCorrectDefaults) {
    db_config cfg = db_config::for_mysql("mydb");
    EXPECT_EQ(cfg.database, "mydb");
    EXPECT_EQ(cfg.username, "root");
    EXPECT_EQ(cfg.host, "127.0.0.1");
}

TEST_F(DbConfigTest, ForMysqlDefaultPort) {
    db_config cfg = db_config::for_mysql("mydb");
    EXPECT_EQ(cfg.port.value(), 3306);
}

TEST_F(DbConfigTest, ForPostgresqlSetsCorrectDefaults) {
    db_config cfg = db_config::for_postgresql("mydb");
    EXPECT_EQ(cfg.database, "mydb");
    EXPECT_EQ(cfg.username, "postgres");
    EXPECT_EQ(cfg.host, "127.0.0.1");
}

TEST_F(DbConfigTest, ForPostgresqlDefaultDatabase) {
    db_config cfg = db_config::for_postgresql();
    EXPECT_EQ(cfg.database, "postgres");
}

TEST_F(DbConfigTest, ForRedisSetsCorrectDefaults) {
    db_config cfg = db_config::for_redis("0");
    EXPECT_EQ(cfg.database, "0");
    EXPECT_EQ(cfg.port.value(), 6379);
    EXPECT_EQ(cfg.host, "127.0.0.1");
}

TEST_F(DbConfigTest, ForMysqlSetsPortCharsetAndCredentials) {
    db_config cfg = db_config::for_mysql("mydb");
    EXPECT_EQ(cfg.port.value(), 3306);
    EXPECT_EQ(cfg.charset, "utf8mb4");
    EXPECT_TRUE(cfg.password.empty());
}

TEST_F(DbConfigTest, ForPostgresqlSetsPortCharsetAndCredentials) {
    db_config cfg = db_config::for_postgresql("mydb");
    EXPECT_EQ(cfg.port.value(), 5432);
    EXPECT_EQ(cfg.charset, "utf8");
    EXPECT_TRUE(cfg.password.empty());
}

TEST_F(DbConfigTest, ForSqliteLeavesPortAndCharsetUndefined) {
    db_config cfg = db_config::for_sqlite(":memory:");
    EXPECT_EQ(cfg.port.value(), 0);
    EXPECT_TRUE(cfg.charset.empty());
    EXPECT_TRUE(cfg.username.empty());
    EXPECT_TRUE(cfg.password.empty());
}

TEST_F(DbConfigTest, ForRedisLeavesCredentialsAndCharsetEmpty) {
    db_config cfg = db_config::for_redis("2");
    EXPECT_TRUE(cfg.username.empty());
    EXPECT_TRUE(cfg.password.empty());
    EXPECT_TRUE(cfg.charset.empty());
    EXPECT_EQ(cfg.host, "127.0.0.1");
}

TEST_F(DbConfigTest, DatabaseExceptionsExposeMessage) {
    database_typecast_exception cast_error("cast failed");
    database_stmt_exception stmt_error("stmt failed");
    EXPECT_STREQ(cast_error.what(), "cast failed");
    EXPECT_STREQ(stmt_error.what(), "stmt failed");
}
