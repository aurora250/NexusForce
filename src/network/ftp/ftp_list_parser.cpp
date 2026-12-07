#include <NeForce/core/utility/packages.hpp>
#include <NeForce/network/ftp/ftp_list_parser.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_FTP__

namespace {
    bool next_token(const string_view line, size_t& pos, string_view& token) {
        while (pos < line.size() && line[pos] == ' ') {
            ++pos;
        }
        if (pos >= line.size()) {
            return false;
        }
        const size_t start = pos;
        while (pos < line.size() && line[pos] != ' ') {
            ++pos;
        }
        token = line.view(start, pos - start);
        return true;
    }

    byte_size parse_size(const string_view text) {
        uint64_t value = 0;
        if (text.empty()) {
            return {};
        }
        for (size_t i = 0; i < text.size(); ++i) {
            if (text[i] < '0' || text[i] > '9') {
                return {};
            }
            value = value * 10 + static_cast<uint64_t>(text[i] - '0');
        }
        return byte_size{value};
    }

    void apply_mlsx_fact(ftp_list_entry& entry, const string_view key, const string_view value) {
        if (key == "type") {
            entry.type = string{value};
            entry.is_directory = value == "dir";
            entry.is_symlink = value.starts_with("OS.unix=slink") || value.starts_with("OS.unix=symlink");
        } else if (key == "size") {
            entry.size = parse_size(value);
        } else if (key == "perm") {
            entry.permissions = string{value};
        } else if (key == "modify") {
            entry.modified = string{value};
        } else if (key == "unix.mode") {
            entry.permissions = string{value};
        } else if (key == "unix.owner") {
            entry.owner = string{value};
        } else if (key == "unix.group") {
            entry.group = string{value};
        }
    }

    ftp_list_entry parse_unix_list(const string_view line) {
        ftp_list_entry entry;
        entry.raw = string{line};
        entry.permissions = string{line.view(0, 1)};
        entry.is_directory = line[0] == 'd';
        entry.is_symlink = line[0] == 'l';

        size_t pos = 0;
        string_view tokens[8];
        for (size_t i = 0; i < 8; ++i) {
            if (!next_token(line, pos, tokens[i])) {
                return entry;
            }
        }

        entry.permissions = string{tokens[0]};
        entry.owner = string{tokens[2]};
        entry.group = string{tokens[3]};
        entry.size = parse_size(tokens[4]);
        entry.modified = string{tokens[5]} + " " + string{tokens[6]} + " " + string{tokens[7]};

        while (pos < line.size() && line[pos] == ' ') {
            ++pos;
        }
        entry.name = string{line.tail(pos)};
        if (entry.is_symlink) {
            const size_t arrow = entry.name.find(" -> ");
            if (arrow != string::npos) {
                entry.name = entry.name.head(arrow);
            }
        }
        return entry;
    }

    ftp_list_entry parse_dos_list(const string_view line) {
        ftp_list_entry entry;
        entry.raw = string{line};

        size_t pos = 0;
        string_view tokens[3];
        for (size_t i = 0; i < 3; ++i) {
            if (!next_token(line, pos, tokens[i])) {
                return entry;
            }
        }

        entry.modified = string{tokens[0]} + " " + string{tokens[1]};
        if (tokens[2] == "<DIR>") {
            entry.is_directory = true;
        } else {
            entry.size = parse_size(tokens[2]);
        }

        while (pos < line.size() && line[pos] == ' ') {
            ++pos;
        }
        entry.name = string{line.tail(pos)};
        return entry;
    }

    bool looks_like_unix_list(const string_view line) {
        if (line.empty()) {
            return false;
        }
        const char ch = line[0];
        return ch == '-' || ch == 'd' || ch == 'l' || ch == 'b' || ch == 'c' || ch == 'p' || ch == 's';
    }
} // namespace


ftp_list_entry parse_list_line(const string_view raw_line) {
    const string_view line = raw_line.trim_left();
    if (line.empty()) {
        return {};
    }
    if (line.starts_with("total ")) {
        return {};
    }
    if (line[0] >= '0' && line[0] <= '9') {
        return parse_dos_list(line);
    }
    if (looks_like_unix_list(line)) {
        return parse_unix_list(line);
    }
    return {};
}

vector<ftp_list_entry> parse_list(const string_view data) {
    vector<ftp_list_entry> entries;
    const auto own = string{data};
    const auto lines = own.split_line();
    for (const auto& line: lines) {
        if (line.empty()) {
            continue;
        }
        ftp_list_entry entry = parse_list_line(line.view());
        if (!entry.name.empty()) {
            entries.push_back(move(entry));
        }
    }
    return entries;
}

vector<string> parse_nlst(const string_view data) {
    vector<string> names;
    const auto own = string{data};
    const auto lines = own.split_line();
    for (const auto& line: lines) {
        if (!line.empty()) {
            names.push_back(line);
        }
    }
    return names;
}

ftp_list_entry parse_mlsx_line(const string_view raw_line) {
    ftp_list_entry entry;
    entry.raw = raw_line;

    const string_view line = raw_line.trim_left();
    size_t pos = 0;
    while (pos < line.size()) {
        if (line[pos] == ' ') {
            entry.name = string{line.tail(pos + 1)};
            return entry;
        }

        const size_t equals = line.find('=', pos);
        if (equals == string_view::npos) {
            return entry;
        }
        const size_t semicolon = line.find(';', equals + 1);
        if (semicolon == string_view::npos) {
            return entry;
        }
        apply_mlsx_fact(entry, line.view(pos, equals - pos), line.view(equals + 1, semicolon - equals - 1));
        pos = semicolon + 1;
    }
    return entry;
}

ftp_list_entry parse_mlst_response(const ftp_response& response) {
    const auto lines = response.message.split_line();
    for (const auto& line: lines) {
        const string_view trimmed = line.view().trim_left();
        if (trimmed.empty()) {
            continue;
        }
        if (!trimmed.contains('=') || !trimmed.contains(';')) {
            continue;
        }
        ftp_list_entry entry = parse_mlsx_line(trimmed);
        if (!entry.name.empty()) {
            return entry;
        }
    }
    return {};
}

NEFORCE_END_FTP__
NEFORCE_END_NAMESPACE__
