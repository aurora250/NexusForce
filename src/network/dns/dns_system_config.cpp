#include <NeForce/core/file/file.hpp>
#include <NeForce/core/string/charset.hpp>
#include <NeForce/core/string/to_numerics.hpp>
#include <NeForce/core/utility/hexadecimal.hpp>
#include <NeForce/network/dns/dns_system_config.hpp>
#ifdef NEFORCE_PLATFORM_WINDOWS
#    include <NeForce/core/system/registry_key.hpp>
#endif
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_DNS__

namespace {
    constexpr charset whitespace_chars = charset::from_chars(" \t\r\n\f\v", 6);
    constexpr charset comment_chars = charset::from_chars("#;", 2);
    constexpr charset list_separators = charset::from_chars(",; \t\r\n", 6);

    constexpr seconds min_timeout = 1;
    constexpr seconds max_timeout = 30;
    constexpr uint32_t max_attempts = 5;
    constexpr uint32_t max_ndots = 15;

    // TODO: using fnv_hash_string instead
    void digest_append(uint64_t& hash, const string_view text) noexcept {
        for (size_t i = 0; i < text.size(); ++i) {
            hash ^= static_cast<uint64_t>(static_cast<unsigned char>(text[i]));
            hash *= constants::fnv_prime64;
        }
        hash ^= 0xFFULL;
        hash *= constants::fnv_prime64;
    }

    vector<string> split_fields(const string_view text) {
        vector<string> fields;
        size_t offset = 0;
        while (offset < text.size()) {
            while (offset < text.size() && is_space(text[offset])) {
                ++offset;
            }
            const size_t begin = offset;
            while (offset < text.size() && !is_space(text[offset])) {
                ++offset;
            }
            if (offset > begin) {
                fields.push_back(string(text.substr(begin, offset - begin)));
            }
        }
        return fields;
    }

    string strip_comment(const string_view line) {
        const size_t comment = line.find_first_of(comment_chars);
        const string_view content = comment == string_view::npos ? line : line.substr(0, comment);
        return string(content).trim();
    }

    optional<string> normalize_ip_text(const string_view text) {
        string token(text);
        token.trim();
        if (token.size() >= 2 && token[0] == '[' && token[token.size() - 1] == ']') {
            token = token.substr(1, token.size() - 2);
        }
        const size_t zone = token.find('%');
        if (zone != string::npos) {
            token = token.substr(0, zone);
        }
        if (token.empty() || !ip_address::parse(token).has_value()) {
            return none;
        }
        return optional<string>{move(token)};
    }

    optional<ip_address> parse_ip(const string_view text) {
        const optional<string> normalized = normalize_ip_text(text);
        if (!normalized.has_value()) {
            return none;
        }
        return ip_address::parse(*normalized);
    }

    optional<string> normalize_domain(const string_view text) {
        string domain(text);
        domain.trim();
        if (domain.empty()) {
            return none;
        }
        return optional<string>{move(domain)};
    }

    bool parse_unsigned(const string_view text, uint32_t& out) noexcept {
        if (text.empty()) {
            return false;
        }
        for (size_t i = 0; i < text.size(); ++i) {
            if (text[i] < '0' || text[i] > '9') {
                return false;
            }
        }
        try {
            const uint64_t value = to_uint64(text);
            if (value > numeric_traits<uint32_t>::max()) {
                return false;
            }
            out = static_cast<uint32_t>(value);
            return true;
        } catch (...) {
            return false;
        }
    }

    void add_unique(vector<string>& values, const string& value) {
        for (const auto& existing: values) {
            if (existing == value) {
                return;
            }
        }
        values.push_back(value);
    }

    void append_decimal(string& out, uint32_t value) {
        char digits[10];
        size_t length = 0;
        if (value == 0) {
            out.push_back('0');
            return;
        }
        while (value != 0) {
            digits[length++] = static_cast<char>('0' + value % 10);
            value /= 10;
        }
        while (length != 0) {
            out.push_back(digits[--length]);
        }
    }

    void append_hex16(string& out, const uint16_t value) {
        for (int shift = 12; shift >= 0; shift -= 4) {
            out.push_back(hex_char(static_cast<uint8_t>((value >> shift) & 0x0FU)));
        }
    }

    optional<ip_address> make_mask(const bool ipv6, const uint32_t prefix) {
        string text;
        if (ipv6) {
            if (prefix > 128) {
                return none;
            }
            for (uint32_t group = 0; group < 8; ++group) {
                uint16_t value = 0;
                for (uint32_t bit = 0; bit < 16; ++bit) {
                    if (group * 16 + bit < prefix) {
                        value = static_cast<uint16_t>(value | (1U << (15 - bit)));
                    }
                }
                if (group != 0) {
                    text.push_back(':');
                }
                append_hex16(text, value);
            }
        } else {
            if (prefix > 32) {
                return none;
            }
            for (uint32_t octet = 0; octet < 4; ++octet) {
                uint32_t value = 0;
                for (uint32_t bit = 0; bit < 8; ++bit) {
                    if (octet * 8 + bit < prefix) {
                        value |= (1U << (7 - bit));
                    }
                }
                if (octet != 0) {
                    text.push_back('.');
                }
                append_decimal(text, value);
            }
        }
        return ip_address::parse(text);
    }

    void apply_option(dns_system_config& cfg, const string_view token) {
        const size_t colon = token.find(':');
        const string_view name_view = colon == string_view::npos ? token : token.substr(0, colon);
        const string_view value_view = colon == string_view::npos ? string_view{} : token.substr(colon + 1);

        string name(name_view);
        name.trim();
        name.lowercase();
        if (name.empty()) {
            return;
        }

        uint32_t number = 0;
        if (name == "ndots") {
            if (parse_unsigned(value_view.trim(), number)) {
                cfg.ndots = static_cast<uint8_t>(number > max_ndots ? max_ndots : number);
            }
        } else if (name == "timeout") {
            if (parse_unsigned(value_view.trim(), number)) {
                number = max<uint32_t>(number, min_timeout.count());
                number = min<uint32_t>(number, max_timeout.count());
                cfg.timeout = milliseconds{static_cast<int64_t>(number) * 1000};
            }
        } else if (name == "attempts") {
            if (parse_unsigned(value_view.trim(), number)) {
                number = max<uint32_t>(number, 1);
                number = min(number, max_attempts);
                cfg.attempts = static_cast<uint8_t>(number);
            }
        } else if (colon == string_view::npos && name == "rotate") {
            cfg.rotate = true;
        } else if (colon == string_view::npos && (name == "single-request" || name == "single-request-reopen")) {
            cfg.single_request = true;
        } else if (colon == string_view::npos && name == "trust-ad") {
            cfg.trust_ad = true;
        }
    }

    void parse_resolv_conf_text(const string& content, dns_system_config& cfg) {
        const vector<string> lines = content.split(charset::from_char('\n'), false);
        for (const auto& raw_line: lines) {
            const string line = strip_comment(raw_line.view());
            if (line.empty()) {
                continue;
            }

            const vector<string> fields = split_fields(line.view());
            if (fields.empty()) {
                continue;
            }

            string keyword(fields[0].view());
            keyword.lowercase();
            keyword.trim();
            if (keyword == "nameserver") {
                for (size_t i = 1; i < fields.size(); ++i) {
                    if (const optional<string> address = normalize_ip_text(fields[i].view())) {
                        add_unique(cfg.nameservers, *address);
                    }
                }
            } else if (keyword == "domain") {
                cfg.search_domains.clear();
                if (fields.size() > 1) {
                    if (const optional<string> domain = normalize_domain(fields[1].view())) {
                        add_unique(cfg.search_domains, *domain);
                    }
                }
            } else if (keyword == "search") {
                cfg.search_domains.clear();
                for (size_t i = 1; i < fields.size(); ++i) {
                    if (const optional<string> domain = normalize_domain(fields[i].view())) {
                        add_unique(cfg.search_domains, *domain);
                    }
                }
            } else if (keyword == "options") {
                for (size_t i = 1; i < fields.size(); ++i) {
                    apply_option(cfg, fields[i].view());
                }
            } else if (keyword == "sortlist") {
                string text;
                for (size_t i = 1; i < fields.size(); ++i) {
                    if (!text.empty()) {
                        text.push_back(' ');
                    }
                    text += fields[i];
                }
                const vector<pair<ip_address, ip_address>> entries = dns_system_config::parse_sortlist(text.view());
                for (const auto& entry: entries) {
                    cfg.sortlist.push_back(entry);
                }
            }
        }
    }

#ifdef NEFORCE_PLATFORM_WINDOWS
    string narrow_ascii(const wstring& text) {
        string result;
        result.reserve(text.size());
        for (size_t i = 0; i < text.size(); ++i) {
            const auto code = static_cast<uint32_t>(text[i]);
            result.push_back(code < 128 ? static_cast<char>(code) : '?');
        }
        return result;
    }

    uint64_t digest_config(const dns_system_config& cfg) noexcept {
        uint64_t hash = constants::fnv_offset_basis64;
        for (const auto& item: cfg.nameservers) {
            digest_append(hash, item.view());
        }
        digest_append(hash, "|domains|");
        for (const auto& item: cfg.search_domains) {
            digest_append(hash, item.view());
        }
        return hash;
    }

    void append_registry_ip_list(const registry_key& key, const wchar_t* name, vector<string>& out) {
        if (!key.has_value(name)) {
            return;
        }
        string raw;
        try {
            raw = narrow_ascii(key.get_string_value(name));
        } catch (...) {
            return;
        }
        const vector<string> tokens = raw.split(list_separators, true);
        for (const auto& token: tokens) {
            if (const optional<string> address = normalize_ip_text(token.view())) {
                add_unique(out, *address);
            }
        }
    }

    void append_registry_domain_list(const registry_key& key, const wchar_t* name, vector<string>& out) {
        if (!key.has_value(name)) {
            return;
        }
        string raw;
        try {
            raw = narrow_ascii(key.get_string_value(name));
        } catch (...) {
            return;
        }
        const vector<string> tokens = raw.split(list_separators, true);
        for (const auto& token: tokens) {
            if (const optional<string> domain = normalize_domain(token.view())) {
                add_unique(out, *domain);
            }
        }
    }

    void collect_registry_entry(const registry_key& key, dns_system_config& cfg, bool& has_nameserver) {
        const size_t before = cfg.nameservers.size();
        append_registry_ip_list(key, L"NameServer", cfg.nameservers);
        if (cfg.nameservers.size() == before) {
            append_registry_ip_list(key, L"DhcpNameServer", cfg.nameservers);
        }
        if (cfg.nameservers.size() > before) {
            has_nameserver = true;
        }
        append_registry_domain_list(key, L"SearchList", cfg.search_domains);
        append_registry_domain_list(key, L"Domain", cfg.search_domains);
        append_registry_domain_list(key, L"DhcpDomain", cfg.search_domains);
    }
#endif
} // namespace


optional<dns_system_config> dns_system_config::from_resolv_conf(const path& file_path) {
    file stream(file_path, false, file_access::read);
    if (!stream.is_opened()) {
        return none;
    }

    const string content = stream.read();
    dns_system_config cfg;
    cfg.source_path = file_path;
    parse_resolv_conf_text(content, cfg);
    cfg.content_digest_ = fnv_hash_string64(content.data(), content.size());
    cfg.has_snapshot_ = true;
    return optional<dns_system_config>{move(cfg)};
}

optional<dns_system_config> dns_system_config::load_platform() {
#ifdef NEFORCE_PLATFORM_WINDOWS
    dns_system_config cfg;
    bool has_nameserver = false;
    try {
        registry_key parameters;
        parameters.open(registry_key::root_key::local_machine(),
                        L"SYSTEM\\CurrentControlSet\\Services\\Tcpip\\Parameters", KEY_READ);
        collect_registry_entry(parameters, cfg, has_nameserver);

        try {
            const registry_key interfaces = parameters.open_sub_key(L"Interfaces", KEY_READ);
            const vector<wstring> names = interfaces.enum_sub_key_names();
            for (const auto& name: names) {
                try {
                    const registry_key interface_key = interfaces.open_sub_key(name, KEY_READ);
                    collect_registry_entry(interface_key, cfg, has_nameserver);
                    // NOLINTNEXTLINE(bugprone-empty-catch)
                } catch (...) {
                    // IGNORE
                }
            }
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // ignore
        }
    } catch (...) {
        return none;
    }

    if (!has_nameserver) {
        return none;
    }

    cfg.source_path = path{R"(registry:HKLM\SYSTEM\CurrentControlSet\Services\Tcpip\Parameters)"};
    cfg.from_registry_ = true;
    cfg.content_digest_ = digest_config(cfg);
    cfg.has_snapshot_ = true;
    return optional<dns_system_config>{move(cfg)};
#else
    return from_resolv_conf(path("/etc/resolv.conf"));
#endif
}

bool dns_system_config::reload_if_changed() {
#ifdef NEFORCE_PLATFORM_WINDOWS
    if (from_registry_) {
        const optional<dns_system_config> loaded = load_platform();
        if (!loaded.has_value()) {
            return false;
        }
        if (has_snapshot_ && loaded->content_digest_ == content_digest_) {
            return false;
        }
        *this = move(*loaded);
        return true;
    }
#endif
    if (source_path.empty()) {
        return false;
    }

    file stream(source_path, false, file_access::read);
    if (!stream.is_opened()) {
        return false;
    }

    const string content = stream.read();
    if (has_snapshot_ && fnv_hash_string64(content.data(), content.size()) == content_digest_) {
        return false;
    }

    optional<dns_system_config> loaded = from_resolv_conf(source_path);
    if (!loaded.has_value()) {
        return false;
    }
    *this = move(*loaded);
    return true;
}

vector<pair<ip_address, ip_address>> dns_system_config::parse_sortlist(const string_view text) {
    vector<pair<ip_address, ip_address>> result;
    const vector<string> fields = split_fields(text);
    for (const auto& field: fields) {
        const string_view token = field.view();
        const size_t slash = token.find('/');
        const string_view address_text = slash == string_view::npos ? token : token.substr(0, slash);

        const optional<ip_address> address = parse_ip(address_text);
        if (!address.has_value()) {
            continue;
        }

        optional<ip_address> mask;
        if (slash == string_view::npos) {
            mask = make_mask(address->is_ipv6(), address->is_ipv6() ? 128 : 32);
        } else {
            const string_view mask_text = token.substr(slash + 1);
            uint32_t prefix = 0;
            if (parse_unsigned(mask_text, prefix)) {
                mask = make_mask(address->is_ipv6(), prefix);
            } else if (const optional<ip_address> dotted = parse_ip(mask_text)) {
                if (dotted->address_family() == address->address_family()) {
                    mask = dotted;
                }
            }
        }

        if (!mask.has_value()) {
            continue;
        }
        result.push_back(pair<ip_address, ip_address>{*address, *mask});
    }
    return result;
}

NEFORCE_END_DNS__
NEFORCE_END_NAMESPACE__
