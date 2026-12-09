#ifndef NEFORCE_TESTS_SERIALIZE_HELPER_HPP__
#define NEFORCE_TESTS_SERIALIZE_HELPER_HPP__
#include <NeForce/core/reflect/reflect.hpp>
#include <NeForce/core/string/string.hpp>
#include <NeForce/core/sync/call_once.hpp>
namespace test {
    using namespace neforce;

    struct serialize_simple {
        int id = 0;
        string name;
        double value = 0.0;
    };

    struct serialize_nested {
        int count = 0;
        serialize_simple child;
    };

    inline void ensure_serialize_registered() {
        static once_flag init;
        call_once(init, [] {
            reflect::reflect<serialize_simple>("SerializeSimple")
                    .property("id", &serialize_simple::id)
                    .property("name", &serialize_simple::name)
                    .property("value", &serialize_simple::value, reflect::PROP_OPTIONAL)
                    .constructor()
                    .enable_clone();

            reflect::reflect<serialize_nested>("SerializeNested")
                    .property("count", &serialize_nested::count)
                    .property("child", &serialize_nested::child)
                    .constructor()
                    .enable_clone();

            NEFORCE_REFLECT_RESOLVE_BASES();
        });
    }
} // namespace test
#endif // NEFORCE_TESTS_SERIALIZE_HELPER_HPP__
