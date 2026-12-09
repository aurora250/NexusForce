#ifndef NEFORCE_TESTS_DB_HELPER_HPP__
#define NEFORCE_TESTS_DB_HELPER_HPP__
#include <NeForce/core/reflect/property.hpp>
#include <NeForce/core/reflect/reflect.hpp>
#include <NeForce/core/reflect/registry.hpp>
#include <NeForce/core/string/string.hpp>
#include <NeForce/core/sync/call_once.hpp>
namespace test {
    using namespace neforce;
    using namespace neforce::reflect;

    struct db_test_user {
        int id = 0;
        string name;
        string email;
        int age = 0;
        bool active = true;
    };

    struct db_test_product {
        int64_t product_id = 0;
        string title;
        double price = 0.0;
    };

    struct db_test_no_pk {
        string data;
    };

    inline void ensure_db_test_registered() {
        static once_flag init;
        call_once(init, [] {
            reflect::reflect<db_test_user>("DbTestUser")
                    .table_name("tbl_users")
                    .property("id", &db_test_user::id, PROP_PRIMARY_KEY | PROP_AUTO_INC)
                    .property("name", &db_test_user::name, PROP_REQUIRED)
                    .property("email", &db_test_user::email, PROP_UNIQUE)
                    .property("age", &db_test_user::age)
                    .property("active", &db_test_user::active)
                    .constructor();
            NEFORCE_REFLECT_RESOLVE_BASES();
        });
    }

    inline void ensure_db_product_registered() {
        static once_flag init;
        call_once(init, [] {
            reflect::reflect<db_test_product>("DbTestProduct")
                    .property("product_id", &db_test_product::product_id, PROP_PRIMARY_KEY)
                    .property("title", &db_test_product::title)
                    .property("price", &db_test_product::price)
                    .constructor();
            NEFORCE_REFLECT_RESOLVE_BASES();
        });
    }

    inline void ensure_db_nopk_registered() {
        static once_flag init;
        call_once(init, [] {
            reflect::reflect<db_test_no_pk>("DbTestNoPk").property("data", &db_test_no_pk::data).constructor();
            NEFORCE_REFLECT_RESOLVE_BASES();
        });
    }
} // namespace test
#endif // NEFORCE_TESTS_DB_HELPER_HPP__
