#ifndef NEXUSFORCE_TESTS_FUZZ_SUPPORT_HPP__
#define NEXUSFORCE_TESTS_FUZZ_SUPPORT_HPP__
#include <NeForce/core/config/c++config.hpp>
#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/string/string.hpp>
namespace neforce_fuzz {
    using namespace neforce;

    inline string resource_path(const char* relative) {
        string target(NEFORCE_TEST_RESOURCE_DIR);
        target += "/";
        target += relative;
        return target;
    }

    inline bool read_resource(const char* relative, byte_vector& output) {
        file input;
        if (!input.open(path(resource_path(relative)), false, file_access::read)) {
            return false;
        }
        const string content = input.read_binary();
        output.assign(reinterpret_cast<const byte_t*>(content.data()),
                      reinterpret_cast<const byte_t*>(content.data()) + content.size());
        return true;
    }
} // namespace neforce_fuzz
#endif // NEXUSFORCE_TESTS_FUZZ_SUPPORT_HPP__
