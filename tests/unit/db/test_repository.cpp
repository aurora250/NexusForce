#include <NeForce/core/sync/call_once.hpp>
#include <NeForce/core/reflect/property.hpp>
#include <NeForce/core/reflect/registry.hpp>
#include <NeForce/db/repository.hpp>
#include <NeForce/db/sqlite/sqlite_connect.hpp>
#include <gtest/gtest.h>
#include <helper/db.hpp>
using namespace test;
using namespace neforce;
using namespace neforce::reflect;

namespace {
    class mock_tb_connect : public idb_tb_connect {
    public:
        vector<string> sql_history;
        vector<string> results;
        size_t result_index = 0;
        bool update_result = true;
        bool table_exists_result = true;
        bool connected_result = true;
        bool is_valid_result = true;

        void reset_mock() {
            sql_history.clear();
            results.clear();
            result_index = 0;
            update_result = true;
            table_exists_result = true;
            connected_result = true;
            is_valid_result = true;
        }

        string last_sql() const { return sql_history.empty() ? string() : sql_history.back(); }

        bool connect(const db_config&) override { return true; }
        bool reconnect(const db_config&) override { return true; }
        void close() override {}
        bool set_character_set(const string&) override { return true; }
        string_view get_character_set() const override { return ""; }
        string_view get_error() const override { return ""; }
        uint32_t get_errno() const override { return 0; }
        bool update(const string& sql) const override {
            const_cast<mock_tb_connect*>(this)->sql_history.push_back(sql);
            return const_cast<mock_tb_connect*>(this)->update_result;
        }
        bool begin() override { return true; }
        bool commit() override { return true; }
        bool rollback() override { return true; }
        bool connected() const override { return connected_result; }
        bool is_valid() const override { return is_valid_result; }
        void* native_handle() noexcept override { return nullptr; }

        unique_ptr<idb_tb_result> query(const string& sql) const override {
            const_cast<mock_tb_connect*>(this)->sql_history.push_back(sql);
            return nullptr;
        }
        unique_ptr<idb_prepared_statement> prepare_statement(const string&) const override { return nullptr; }
        size_t batch_insert(const string&, const vector<string>&, const vector<vector<string>>&) override { return 0; }
        bool table_exists(const string& table) const override {
            const_cast<mock_tb_connect*>(this)->sql_history.push_back(table);
            return const_cast<mock_tb_connect*>(this)->table_exists_result;
        }
    };
} // namespace


class RepositoryTest : public ::testing::Test {
protected:
    mock_tb_connect conn;
    repository<db_test_user, mock_tb_connect> repo{conn};

    void SetUp() override {
        ensure_db_test_registered();
        ensure_db_product_registered();
        ensure_db_nopk_registered();
        conn.reset_mock();
    }
};

TEST_F(RepositoryTest, ConnectionAccessor) { EXPECT_EQ(&repo.connection(), &conn); }

TEST_F(RepositoryTest, CreateTableGeneratesCorrectSql) {
    conn.update_result = true;
    EXPECT_TRUE(repo.create_table());
    ASSERT_FALSE(conn.sql_history.empty());
    EXPECT_NE(conn.last_sql().find("CREATE TABLE IF NOT EXISTS tbl_users"), string::npos);
}

TEST_F(RepositoryTest, CreateTableWithOverride) {
    EXPECT_TRUE(repo.create_table("custom_tbl"));
    EXPECT_NE(conn.last_sql().find("custom_tbl"), string::npos);
}

TEST_F(RepositoryTest, CreateTableReturnsFalseOnFailure) {
    conn.update_result = false;
    EXPECT_FALSE(repo.create_table());
}

TEST_F(RepositoryTest, DropTableGeneratesCorrectSql) {
    EXPECT_TRUE(repo.drop_table());
    EXPECT_NE(conn.last_sql().find("DROP TABLE IF EXISTS tbl_users"), string::npos);
}

TEST_F(RepositoryTest, DropTableWithOverride) {
    EXPECT_TRUE(repo.drop_table("custom_tbl"));
    EXPECT_NE(conn.last_sql().find("custom_tbl"), string::npos);
}

TEST_F(RepositoryTest, DropTableReturnsFalseOnFailure) {
    conn.update_result = false;
    EXPECT_FALSE(repo.drop_table());
}

TEST_F(RepositoryTest, InsertGeneratesSqlWithLiterals) {
    db_test_user user;
    user.id = 0;
    user.name = "Alice";
    user.email = "alice@test.com";
    user.age = 30;
    user.active = true;

    EXPECT_TRUE(repo.insert(user));
    ASSERT_FALSE(conn.sql_history.empty());
    string sql = conn.last_sql();
    EXPECT_NE(sql.find("INSERT INTO tbl_users"), string::npos);
    EXPECT_NE(sql.find("'Alice'"), string::npos);
    EXPECT_NE(sql.find("'alice@test.com'"), string::npos);
    EXPECT_EQ(sql.find("id"), string::npos);
}

TEST_F(RepositoryTest, InsertReturnsFalseOnFailure) {
    db_test_user user;
    user.name = "Bob";
    user.email = "bob@test.com";
    user.age = 25;
    conn.update_result = false;
    EXPECT_FALSE(repo.insert(user));
}

TEST_F(RepositoryTest, UpdateGeneratesSqlWithLiterals) {
    db_test_user user;
    user.id = 42;
    user.name = "Updated";
    user.email = "updated@test.com";
    user.age = 35;
    user.active = false;

    EXPECT_TRUE(repo.update(user));
    string sql = conn.last_sql();
    EXPECT_NE(sql.find("UPDATE tbl_users SET"), string::npos);
    EXPECT_NE(sql.find("WHERE id = 42"), string::npos);
    EXPECT_NE(sql.find("'Updated'"), string::npos);
}

TEST_F(RepositoryTest, UpdateReturnsFalseOnFailure) {
    db_test_user user;
    user.id = 1;
    user.name = "X";
    user.email = "x@x.com";
    user.age = 1;
    conn.update_result = false;
    EXPECT_FALSE(repo.update(user));
}

TEST_F(RepositoryTest, RemoveGeneratesSqlWithPkLiteral) {
    db_test_user user;
    user.id = 99;

    EXPECT_TRUE(repo.remove(user));
    string sql = conn.last_sql();
    EXPECT_NE(sql.find("DELETE FROM tbl_users"), string::npos);
    EXPECT_NE(sql.find("WHERE id = 99"), string::npos);
}

TEST_F(RepositoryTest, RemoveReturnsFalseOnFailure) {
    db_test_user user;
    user.id = 1;
    conn.update_result = false;
    EXPECT_FALSE(repo.remove(user));
}

TEST_F(RepositoryTest, FindAllGeneratesSelectSql) {
    conn.update_result = true;
    repo.find_all();
    ASSERT_FALSE(conn.sql_history.empty());
    string sql = conn.last_sql();
    EXPECT_NE(sql.find("SELECT"), string::npos);
    EXPECT_NE(sql.find("FROM tbl_users"), string::npos);
}

TEST_F(RepositoryTest, FindWhereGeneratesSql) {
    repo.find_where("age > 18");
    string sql = conn.last_sql();
    EXPECT_NE(sql.find("WHERE age > 18"), string::npos);
}

TEST_F(RepositoryTest, FindPageGeneratesSql) {
    repo.find_page(2, 10, "name");
    string sql = conn.last_sql();
    EXPECT_NE(sql.find("LIMIT 10"), string::npos);
    EXPECT_NE(sql.find("OFFSET 10"), string::npos);
    EXPECT_NE(sql.find("ORDER BY name ASC"), string::npos);
}

TEST_F(RepositoryTest, FindPageFirstPageNoOffset) {
    repo.find_page(1, 20);
    string sql = conn.last_sql();
    EXPECT_NE(sql.find("LIMIT 20"), string::npos);
}

TEST_F(RepositoryTest, CountGeneratesSql) {
    conn.update_result = true;
    repo.count();
    string sql = conn.last_sql();
    EXPECT_NE(sql.find("SELECT COUNT(*) FROM tbl_users"), string::npos);
}

TEST_F(RepositoryTest, TableExistsDelegatesToConnection) {
    conn.table_exists_result = true;
    EXPECT_TRUE(repo.table_exists());
    EXPECT_NE(conn.last_sql().find("tbl_users"), string::npos);
}

TEST_F(RepositoryTest, TableExistsReturnsFalse) {
    conn.table_exists_result = false;
    EXPECT_FALSE(repo.table_exists());
}

class RepositoryProductTest : public ::testing::Test {
protected:
    mock_tb_connect conn;
    repository<db_test_product, mock_tb_connect> repo{conn};

    void SetUp() override {
        ensure_db_product_registered();
        conn.reset_mock();
    }
};

TEST_F(RepositoryProductTest, InsertWithInt64Pk) {
    db_test_product prod;
    prod.product_id = 0;
    prod.title = "Widget";
    prod.price = 9.99;

    EXPECT_TRUE(repo.insert(prod));
    string sql = conn.last_sql();
    EXPECT_NE(sql.find("INSERT INTO DbTestProduct"), string::npos);
    EXPECT_NE(sql.find("'Widget'"), string::npos);
    EXPECT_NE(sql.find("product_id"), string::npos);
}

TEST_F(RepositoryProductTest, UpdateWithInt64Pk) {
    db_test_product prod;
    prod.product_id = 100;
    prod.title = "Gadget";
    prod.price = 19.95;

    EXPECT_TRUE(repo.update(prod));
    string sql = conn.last_sql();
    EXPECT_NE(sql.find("WHERE product_id = 100"), string::npos);
}

TEST_F(RepositoryProductTest, RemoveWithInt64Pk) {
    db_test_product prod;
    prod.product_id = 200;

    EXPECT_TRUE(repo.remove(prod));
    string sql = conn.last_sql();
    EXPECT_NE(sql.find("WHERE product_id = 200"), string::npos);
}

TEST_F(RepositoryTest, UpdateWithoutPrimaryKeyThrows) {
    repository<db_test_no_pk, mock_tb_connect> nopk_repo{conn};
    db_test_no_pk obj;
    obj.data = "value";
    EXPECT_THROW(ignore = nopk_repo.update(obj), value_exception);
}

TEST_F(RepositoryTest, RemoveWithoutPrimaryKeyThrows) {
    repository<db_test_no_pk, mock_tb_connect> nopk_repo{conn};
    db_test_no_pk obj;
    obj.data = "value";
    EXPECT_THROW(ignore = nopk_repo.remove(obj), value_exception);
}

TEST_F(RepositoryTest, FindByIdWithoutPrimaryKeyReturnsNull) {
    repository<db_test_no_pk, mock_tb_connect> nopk_repo{conn};
    auto found = nopk_repo.find_by_id(meta_any(1));
    EXPECT_EQ(found, nullptr);
    EXPECT_TRUE(conn.sql_history.empty());
}

#ifdef NEFORCE_SUPPORT_SQLITE3
TEST_F(RepositoryTest, SqliteCrudRoundTrip) {
    sqlite_connect sqlite_conn;
    ASSERT_TRUE(sqlite_conn.connect(db_config::for_sqlite(":memory:")));
    ASSERT_TRUE(sqlite_conn.update("CREATE TABLE tbl_users (id INTEGER PRIMARY KEY AUTOINCREMENT, name TEXT NOT NULL, "
                                   "email TEXT UNIQUE, age INTEGER, active INTEGER)"));
    repository<db_test_user, sqlite_connect> sqlite_repo{sqlite_conn};
    db_test_user user;
    user.name = "Alice";
    user.email = "alice@test.com";
    user.age = 30;
    user.active = true;
    EXPECT_TRUE(sqlite_repo.insert(user));
    EXPECT_EQ(sqlite_repo.count(), 1u);
    EXPECT_TRUE(sqlite_repo.table_exists());
    auto all = sqlite_repo.find_all();
    ASSERT_EQ(all.size(), 1u);
    EXPECT_EQ(all[0].id, 1);
    EXPECT_EQ(all[0].name, string("Alice"));
    EXPECT_EQ(all[0].email, string("alice@test.com"));
    EXPECT_EQ(all[0].age, 30);
    EXPECT_TRUE(all[0].active);
    auto found = sqlite_repo.find_by_id(meta_any(1));
    ASSERT_NE(found, nullptr);
    EXPECT_EQ(found->name, string("Alice"));
    auto missing = sqlite_repo.find_by_id(meta_any(999));
    EXPECT_EQ(missing, nullptr);
    auto filtered = sqlite_repo.find_where("age > 25");
    ASSERT_EQ(filtered.size(), 1u);
    EXPECT_EQ(filtered[0].name, string("Alice"));
    auto paged = sqlite_repo.find_page(1, 10, "name");
    ASSERT_EQ(paged.size(), 1u);
    user.id = 1;
    user.name = "Alice Updated";
    user.age = 31;
    user.active = false;
    EXPECT_TRUE(sqlite_repo.update(user));
    auto updated = sqlite_repo.find_by_id(meta_any(1));
    ASSERT_NE(updated, nullptr);
    EXPECT_EQ(updated->name, string("Alice Updated"));
    EXPECT_EQ(updated->age, 31);
    EXPECT_FALSE(updated->active);
    EXPECT_TRUE(sqlite_repo.remove(user));
    EXPECT_EQ(sqlite_repo.count(), 0u);
    EXPECT_TRUE(sqlite_repo.table_exists());
    EXPECT_TRUE(sqlite_repo.drop_table());
    EXPECT_FALSE(sqlite_repo.table_exists());
}
#endif
