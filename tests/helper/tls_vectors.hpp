#ifndef NEFORCE_TESTS_HELPER_TLS_VECTORS_HPP__
#define NEFORCE_TESTS_HELPER_TLS_VECTORS_HPP__
#include <NeForce/core/container/map.hpp>
#include <NeForce/core/file/file.hpp>
#include <NeForce/core/string/string.hpp>
#include <NeForce/core/system/environment.hpp>
namespace neforce::test {
    inline byte_vector expand_pattern(const size_t length, const uint64_t seed_value) {
        uint64_t state = seed_value != 0 ? seed_value : 0x9E3779B97F4A7C15ULL;
        byte_vector out;
        out.reserve(length);
        for (size_t index = 0; index < length; ++index) {
            state ^= state >> 12;
            state ^= state << 25;
            state ^= state >> 27;
            out.push_back(static_cast<byte_t>(((state * 0x2545F4914F6CDD1DULL) >> 56) & 0xFFU));
        }
        return out;
    }

    inline bool decode_hex(const string& text, byte_vector& out) {
        out.clear();
        if (text.size() % 2 != 0) {
            return false;
        }
        for (size_t index = 0; index < text.size(); index += 2) {
            int high = -1;
            int low = -1;
            for (int pass = 0; pass < 2; ++pass) {
                const char chr = text[index + static_cast<size_t>(pass)];
                int value = -1;
                if (chr >= '0' && chr <= '9') {
                    value = chr - '0';
                } else if (chr >= 'a' && chr <= 'f') {
                    value = chr - 'a' + 10;
                } else if (chr >= 'A' && chr <= 'F') {
                    value = chr - 'A' + 10;
                } else {
                    return false;
                }
                if (pass == 0) {
                    high = value;
                } else {
                    low = value;
                }
            }
            out.push_back(static_cast<byte_t>((high << 4) | low));
        }
        return true;
    }

    inline const path& vectors_root() {
        static const path root = []() -> path {
            const string configured = environment::get("NEFORCE_TLS_VECTOR_DIR");
            if (!configured.empty()) {
                const path candidate(configured);
                if (candidate.exists()) {
                    return candidate;
                }
            }
#ifdef NEFORCE_TLS_VECTOR_DIR
            {
                const path candidate(NEFORCE_TLS_VECTOR_DIR);
                if (candidate.exists()) {
                    return candidate;
                }
            }
#endif
            path base = path::current_path();
            for (int depth = 0; depth < 8; ++depth) {
                const path candidate = base / "tests/resource/vectors";
                if (candidate.exists()) {
                    return candidate;
                }
                const path parent = base.parent_path();
                if (parent == base) {
                    break;
                }
                base = parent;
            }
            return path();
        }();
        return root;
    }

    /**
     * @brief One case block of a fixture file
     */
    class vector_case {
    public:
        string name;
        map<string, string> fields;

        bool has(const string& key) const { return fields.find(key) != fields.end(); }

        string raw(const string& key) const {
            const auto iterator = fields.find(key);
            return iterator == fields.end() ? string() : iterator->second;
        }

        byte_vector bytes(const string& key) const {
            const auto iterator = fields.find(key);
            if (iterator == fields.end()) {
                return {};
            }
            const string& value = iterator->second;
            if (value.starts_with("pattern:")) {
                const size_t first = value.find(':', 8);
                const size_t length = static_cast<size_t>(to_uint64(value.substr(8, first - 8).view(), nullptr, 10));
                const uint64_t seed = to_uint64(value.substr(first + 1).view(), nullptr, 16);
                return expand_pattern(length, seed);
            }
            byte_vector out;
            decode_hex(value, out);
            return out;
        }

        uint64_t number(const string& key) const {
            const string value = raw(key);
            return value.empty() ? 0 : to_uint64(value.view(), nullptr, 16);
        }

        int64_t signed_number(const string& key) const {
            const string value = raw(key);
            return value.empty() ? 0 : static_cast<int64_t>(to_uint64(value.view(), nullptr, 16));
        }

        string text(const string& key) const {
            const byte_vector data = bytes(key);
            return string(data.begin(), data.end());
        }

        bool flag(const string& key) const { return number(key) != 0; }

        size_t indexed_count(const string& prefix) const {
            size_t count = 0;
            while (has(prefix + to_string(count))) {
                ++count;
            }
            return count;
        }
    };

    /**
     * @brief A parsed fixture file, cached per relative path
     */
    class vector_file {
    public:
        explicit vector_file(string relative) :
        relative_(move(relative)) {
            parse();
        }

        static const vector_file& load(const string& relative) {
            static map<string, vector_file> cache;
            const auto iterator = cache.find(relative);
            if (iterator != cache.end()) {
                return iterator->second;
            }
            return cache.emplace(relative, vector_file(relative)).first->second;
        }

        bool available() const { return available_; }
        const vector<vector_case>& cases() const { return cases_; }
        const string& error() const { return error_; }
        const string& relative() const { return relative_; }

        const vector_case& require(const string& name) const {
            for (const vector_case& item: cases_) {
                if (item.name == name) {
                    return item;
                }
            }
            static const vector_case empty;
            return empty;
        }

        bool contains(const string& name) const {
            for (const vector_case& item: cases_) {
                if (item.name == name) {
                    return true;
                }
            }
            return false;
        }

    private:
        void parse() {
            const path& root = vectors_root();
            if (root.empty()) {
                error_ = "tests/resource/vectors was not found from the working directory";
                return;
            }
            const string root_text = root.to_string();
            const string full = string(root_text.data(), root_text.size()) + "/" + relative_;
            const path target(full);
            if (!target.exists()) {
                error_ = "missing fixture: " + full;
                return;
            }
            string content;
            try {
                const file handle(target);
                content = handle.read_binary();
            } catch (const exception& error) {
                error_ = "unreadable fixture: " + string(error.what());
                return;
            }
            available_ = true;
            const string text(content.data(), content.size());
            size_t offset = 0;
            vector_case current;
            bool in_case = false;
            while (offset <= text.size()) {
                size_t end = text.find('\n', offset);
                if (end == string::npos) {
                    end = text.size();
                }
                string line = text.substr(offset, end - offset);
                offset = end + 1;
                if (!line.empty() && line.back() == '\r') {
                    line.pop_back();
                }
                if (line.empty() || line[0] == '#') {
                    continue;
                }
                if (line.rfind("case ", 0) == 0) {
                    if (in_case) {
                        cases_.push_back(current);
                    }
                    current = vector_case();
                    current.name = line.substr(5).trim();
                    in_case = true;
                    continue;
                }
                const size_t equals = line.find('=');
                if (equals == string::npos) {
                    continue;
                }
                current.fields[line.substr(0, equals).trim()] = line.substr(equals + 1).trim();
            }
            if (in_case) {
                cases_.push_back(current);
            }
        }

        string relative_;
        vector<vector_case> cases_;
        bool available_{false};
        string error_;
    };

    inline const vector_file& required_file(const string& relative) { return vector_file::load(relative); }

    /** Absolute path of a fixture entry, e.g. "quic/certs/ca.crt.pem". */
    inline path fixture_path(const string& relative) {
        const path root = vectors_root();
        const string root_text = root.to_string();
        return path(string(root_text.data(), root_text.size()) + "/" + relative);
    }

    /** Absolute path of a file under tests/resource, e.g. "test-server.crt". */
    inline path resource_path(const string& relative) {
        const path root = vectors_root();
        const path resource = root.parent_path();
        const string resource_text = resource.to_string();
        return path(string(resource_text.data(), resource_text.size()) + "/" + relative);
    }

} // namespace neforce::test
#endif // NEFORCE_TESTS_HELPER_TLS_VECTORS_HPP__
