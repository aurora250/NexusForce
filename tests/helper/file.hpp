#ifndef NEFORCE_TESTS_FILE_HELPER_HPP__
#define NEFORCE_TESTS_FILE_HELPER_HPP__
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/file/path.hpp>
namespace test {
    using namespace neforce;

    inline string read_text_file(const path& p) {
        file input(p);
        return input.read();
    }

    inline path test_resource(const string_view name) {
#ifdef NEFORCE_TEST_RESOURCE_DIR
        {
            const path candidate = path(NEFORCE_TEST_RESOURCE_DIR) / path(name);
            if (candidate.exists()) {
                return candidate;
            }
        }
#endif
        static const path prefixes[] = {path{}, path{"../.."}, path{"../../.."}};
        for (const path& prefix: prefixes) {
            const path candidate = prefix / path("tests/resource") / path(name);
            if (candidate.exists()) {
                return candidate;
            }
        }
        return {};
    }

    inline byte_vector read_test_resource(const string_view name) {
        string_view bare = name;
        static constexpr string_view prefix = "tests/resource/";
        if (bare.size() > prefix.size() && bare.substr(0, prefix.size()) == prefix) {
            bare = bare.substr(prefix.size());
        }
        const path candidate = test_resource(bare);
        if (candidate.empty()) {
            return {};
        }
        file input(candidate);
        const string content = input.read_binary();
        return byte_vector(reinterpret_cast<const byte_t*>(content.data()),
                           reinterpret_cast<const byte_t*>(content.data()) + content.size());
    }
} // namespace test
#endif // NEFORCE_TESTS_FILE_HELPER_HPP__
