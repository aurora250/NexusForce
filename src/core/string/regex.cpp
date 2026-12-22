#include <NeForce/core/string/regex.hpp>
#include <NeForce/core/memory/memory.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <NeForce/core/utility/scope.hpp>
#include "regex/engine_bridge.hpp"
NEFORCE_BEGIN_NAMESPACE__

namespace {
    constexpr size_t maximum_initial_reserve = 1U << 18;
    bool literal_find(const regex_program* const program, const char* const subject, const size_t length,
                      const size_t start, size_t& position) {
        if (start >= length || program->literal_bytes.empty()) {
            return false;
        }

        const void* const found = memory_find_pattern(subject + start, length - start, program->literal_bytes.data(),
                                                      program->literal_bytes.size());

        if (found == nullptr) {
            return false;
        }

        position = static_cast<size_t>(static_cast<const char*>(found) - subject);
        return true;
    }

    bool simple_run_find(const regex_program* const program, const char* const subject, const size_t length,
                         const size_t start, size_t& first, size_t& last) {
        const char_class& cls = program->classes[static_cast<size_t>(program->simple_run_class)];
        size_t position = start;

        for (;;) {
            while (position < length && !cls.contains(static_cast<uint8_t>(subject[position]))) {
                ++position;
            }

            if (position >= length) {
                return false;
            }

            const size_t run_start = position;
            ++position;

            while (position < length && cls.contains(static_cast<uint8_t>(subject[position]))) {
                ++position;
            }

            if (position - run_start >= static_cast<size_t>(program->simple_run_minimum)) {
                first = run_start;
                last = position;
                return true;
            }

            if (position >= length) {
                return false;
            }
        }
    }

    bool simple_run_full_match(const regex_program* const program, const char* const subject, const size_t length) {
        if (length < static_cast<size_t>(program->simple_run_minimum)) {
            return false;
        }

        const char_class& cls = program->classes[static_cast<size_t>(program->simple_run_class)];

        for (size_t index = 0; index < length; ++index) {
            if (!cls.contains(static_cast<uint8_t>(subject[index]))) {
                return false;
            }
        }

        return true;
    }

    bool fixed_match_test(const regex_program* const program, const char* const subject, const size_t length) {
        if (length != static_cast<size_t>(program->fixed_width)) {
            return false;
        }

        for (size_t index = 0; index < length; ++index) {
            const fixed_match_element& element = program->fixed_match[index];

            if (element.is_class) {
                if (!program->classes[static_cast<size_t>(element.class_index)].contains(
                            static_cast<uint8_t>(subject[index]))) {
                    return false;
                }
            } else if (static_cast<uint8_t>(subject[index]) != element.literal) {
                return false;
            }
        }

        return true;
    }

    string replace_all_literal(const regex_program* const program, const string& str, const string_view fmt) {
        string result;
        result.reserve(str.length());
        const auto* const subject = str.data();
        const size_t length = str.length();
        const size_t literal_length = program->literal_bytes.size();
        size_t last_pos = 0;
        size_t start = 0;
        size_t position = 0;

        while (start < length && literal_find(program, subject, length, start, position)) {
            result.append(str, last_pos, position - last_pos);
            result.append(fmt);
            last_pos = position + literal_length;
            start = last_pos;
        }

        result.append(str, last_pos);
        return result;
    }

    string replace_all_simple_run(const regex_program* const program, const string& str, const string_view fmt) {
        string result;
        result.reserve(str.length());
        const auto* const subject = str.data();
        const size_t length = str.length();
        size_t last_pos = 0;
        size_t start = 0;
        size_t first = 0;
        size_t last = 0;

        while (start < length && simple_run_find(program, subject, length, start, first, last)) {
            result.append(str, last_pos, first - last_pos);
            result.append(fmt);
            last_pos = last;
            start = last;
        }

        result.append(str, last_pos);
        return result;
    }
} // namespace


match_result::match_result(const string& subject, const size_t pos, const size_t len, vector<string> groups,
                           vector<pair<size_t, size_t>> group_positions) :
position_(pos),
length_(len),
owner_(make_shared<string>(subject)),
subject_(owner_->view()) {
    assign_groups(group_positions);

    if (!groups.empty()) {
        if (groups_ == nullptr) {
            groups_ = new group_block;
            groups_->count = groups.size();
        }

        groups_->texts = move(groups);
    }
}

match_result::match_result(const string_view subject, const size_t pos, const size_t len, vector<string> groups,
                           vector<pair<size_t, size_t>> group_positions) :
position_(pos),
length_(len),
subject_(subject) {
    assign_groups(group_positions);

    if (!groups.empty()) {
        if (groups_ == nullptr) {
            groups_ = new group_block;
            groups_->count = groups.size();
        }

        groups_->texts = move(groups);
    }
}

match_result::match_result(const string_view subject, const size_t pos, const size_t len,
                           vector<pair<size_t, size_t>> group_positions) :
position_(pos),
length_(len),
subject_(subject) {
    assign_groups(group_positions);
}

const vector<string>& match_result::empty_texts() noexcept {
    static const vector<string> empty;
    return empty;
}

void match_result::assign_groups(const vector<pair<size_t, size_t>>& positions) {
    if (positions.empty()) {
        return;
    }

    groups_ = new group_block;
    groups_->count = positions.size();
    groups_->entries = positions;
}

void match_result::materialize_groups() const {
    if (!matched()) {
        return;
    }

    if (groups_ == nullptr) {
        groups_ = new group_block;
        groups_->count = 1;
    }

    if (!groups_->texts.empty()) {
        return;
    }

    const size_t count = groups_->count;
    groups_->texts.reserve(count);

    for (size_t index = 0; index < count; ++index) {
        const string_view group = (*this)[index];
        groups_->texts.emplace_back(group.data(), group.size());
    }
}

void match_result::attach_owner(const string& subject) {
    owner_ = make_shared<string>(subject);
    subject_ = owner_->view();
}

string match_result::format(const string_view fmt) const {
    if (!matched()) {
        return "";
    }

    string result;
    size_t i = 0;
    while (i < fmt.length()) {
        if (fmt[i] == '$' && i + 1 < fmt.length()) {
            const char next = fmt[i + 1];
            if (next == '$') {
                result += '$';
                i += 2;
            } else if (next == '&') {
                result += (*this)[0];
                i += 2;
            } else if (next == '`') {
                result += prefix();
                i += 2;
            } else if (next == '\'') {
                result += suffix();
                i += 2;
            } else if (next >= '0' && next <= '9') {
                const int group = next - '0';
                if (group < static_cast<int>(size())) {
                    result += (*this)[static_cast<size_t>(group)];
                }
                i += 2;
            } else if (next == '{') {
                size_t j = i + 2;
                while (j < fmt.length() && fmt[j] != '}') {
                    j++;
                }
                if (j < fmt.length()) {
                    const string_view group_ref = fmt.view(i + 2, j - (i + 2));
                    try {
                        const int group = integer32::parse(group_ref).value();
                        if (group >= 0 && group < static_cast<int>(size())) {
                            result += (*this)[static_cast<size_t>(group)];
                        }
                        // NOLINTNEXTLINE(bugprone-empty-catch)
                    } catch (...) {
                        // ignore
                    }
                    i = j + 1;
                } else {
                    result += '$';
                    i++;
                }
            } else {
                result += '$';
                i++;
            }
        } else {
            result += fmt[i];
            i++;
        }
    }
    return result;
}

void regex::compile(const string& pattern, const regex_option options) {
    reset();

    int error_code = 0;
    size_t error_offset = 0;
    char error_message[256] = {};

    code_ = regex_compile_cached(pattern.data(), pattern.length(), static_cast<uint32_t>(options), &error_code,
                                 &error_offset, error_message, sizeof(error_message));

    if (code_ == nullptr) {
        string message(error_message);
        message += " at offset ";
        message += to_string(error_offset);
        NEFORCE_THROW_EXCEPTION(regex_exception(message.data()));
    }

    capture_count_ = regex_capture_count(static_cast<const regex_program*>(code_));
    regex_analysis_of(static_cast<const regex_program*>(code_), &analysis_.has_nested_quantifier,
                      &analysis_.may_backtrack_exponentially);

    pattern_ = &static_cast<const regex_program*>(code_)->pattern;
    options_ = options;
}

match_result regex::do_match(const void* subject, const size_t length, const size_t start_offset,
                             const uint32_t options, const string& subject_str) const {
    auto* const program = const_cast<regex_program*>(static_cast<const regex_program*>(code_));
    regex_ensure_analysis(program);

    if (!regex_required_present(program, static_cast<const char*>(subject), length, start_offset)) {
        return {};
    }

    match_result result = do_match_borrowed(subject, length, start_offset, options, subject_str.view());

    if (result.matched()) {
        result.attach_owner(subject_str);
    }

    return result;
}

match_result regex::do_match_owned(const shared_ptr<string>& owner, const size_t length, const size_t start_offset,
                                   const uint32_t options) const {
    regex_ensure_analysis(const_cast<regex_program*>(static_cast<const regex_program*>(code_)));
    match_result result = do_match_borrowed(owner->data(), length, start_offset, options, owner->view());

    if (result.matched()) {
        result.owner_ = owner;
    }

    return result;
}

match_result regex::do_match_borrowed(const void* subject, const size_t length, const size_t start_offset,
                                      const uint32_t options, const string_view subject_view) const {
    constexpr auto unset_offset = numeric_traits<size_t>::max();

    if (code_ == nullptr) {
        NEFORCE_THROW_EXCEPTION(regex_exception("Uninitialized regex object"));
    }

    const auto* const subject_bytes = static_cast<const char*>(subject);

    auto* match_data = regex_match_create(static_cast<const regex_program*>(code_));

    if (match_data == nullptr) {
        NEFORCE_THROW_EXCEPTION(regex_exception("Failed to create match data"));
    }
    auto match_data_deleter = [match_data]() noexcept { regex_match_free(match_data); };
    const scope_exit<decltype(match_data_deleter)> match_data_guard(match_data_deleter);

    const int rc = regex_exec(static_cast<const regex_program*>(code_), subject_bytes, length, start_offset, options,
                              match_data);

    if (rc < 0) {
        if (rc == match_result_nomatch) {
            return {};
        }

        NEFORCE_THROW_EXCEPTION(regex_exception(rc == match_result_bad_utf
                                                        ? "Invalid UTF-8 sequence in subject"
                                                        : "Regular expression match limit exceeded"));
    }

    const size_t* const ovector = regex_ovector(match_data);

    if (rc <= 1) {
        return match_result{subject_view, ovector[0], ovector[1] - ovector[0], {}};
    }

    vector<pair<size_t, size_t>> group_positions;
    group_positions.reserve(static_cast<size_t>(rc));

    for (ptrdiff_t i = 0; i < rc; ++i) {
        if (ovector[i * 2] != unset_offset && ovector[i * 2 + 1] != unset_offset) {
            const size_t start = ovector[i * 2];
            group_positions.emplace_back(start, ovector[i * 2 + 1] - start);
        } else {
            group_positions.emplace_back(string::npos, 0);
        }
    }

    return match_result{subject_view, ovector[0], ovector[1] - ovector[0], move(group_positions)};
}

int regex::group_index(const string_view name) const noexcept {
    return regex_group_index(static_cast<const regex_program*>(code_), name.data(), name.size());
}

regex::regex(const string& pattern, const regex_option options) { compile(pattern, options); }

regex::regex(regex&& other) noexcept :
code_(other.code_),
pattern_(other.pattern_),
options_(other.options_),
capture_count_(other.capture_count_) {
    other.code_ = nullptr;
    other.pattern_ = nullptr;
    other.options_ = regex_option::none;
    other.capture_count_ = 0;
}

regex& regex::operator=(regex&& other) noexcept {
    if (addressof(other) == this) {
        return *this;
    }

    reset();

    code_ = other.code_;
    pattern_ = other.pattern_;
    options_ = other.options_;
    capture_count_ = other.capture_count_;

    other.code_ = nullptr;
    other.pattern_ = nullptr;
    other.options_ = regex_option::none;
    other.capture_count_ = 0;

    return *this;
}

regex::regex(const regex& other) {
    if (other.pattern_ != nullptr) {
        compile(other.pattern(), other.options_);
    }
}

regex& regex::operator=(const regex& other) {
    if (this != &other) {
        if (other.pattern_ != nullptr) {
            compile(other.pattern(), other.options_);
        } else {
            reset();
        }
    }
    return *this;
}

regex::~regex() { reset(); }

match_result regex::do_match(const string& str) const {
    return do_match(str.data(), str.length(), 0, match_anchored | match_end_anchored, str);
}

bool regex::match(const string& str) const {
    const auto* const program = static_cast<const regex_program*>(code_);

    if (program == nullptr) {
        NEFORCE_THROW_EXCEPTION(regex_exception("Uninitialized regex object"));
    }

    if (program->fixed_match_valid) {
        return fixed_match_test(program, str.data(), str.length());
    }

    if (program->literal_valid) {
        return str.length() == program->literal_bytes.size() &&
               memory_compare(str.data(), program->literal_bytes.data(), str.length()) == 0;
    }

    if (program->simple_run_valid) {
        return simple_run_full_match(program, str.data(), str.length());
    }

    regex_ensure_analysis(const_cast<regex_program*>(program));

    if (!regex_required_present(program, str.data(), str.length(), 0)) {
        return false;
    }

    return do_match_borrowed(str.data(), str.length(), 0, match_anchored | match_end_anchored, str.view()).matched();
}

match_result regex::search(const string& str, const size_t pos) const {
    const auto* const program = static_cast<const regex_program*>(code_);

    if (program == nullptr) {
        NEFORCE_THROW_EXCEPTION(regex_exception("Uninitialized regex object"));
    }

    size_t position = 0;

    if (program->literal_valid) {
        if (!literal_find(program, str.data(), str.length(), pos, position)) {
            return {};
        }

        match_result result{str.view(), position, program->literal_bytes.size()};
        result.attach_owner(str);
        return result;
    }

    if (program->simple_run_valid) {
        size_t last = 0;

        if (!simple_run_find(program, str.data(), str.length(), pos, position, last)) {
            return {};
        }

        match_result result{str.view(), position, last - position};
        result.attach_owner(str);
        return result;
    }

    return do_match(str.data(), str.length(), pos, 0, str);
}

vector<match_result> regex::find_all(const string& str) const {
    constexpr auto unset_offset = numeric_traits<size_t>::max();

    vector<match_result> results;
    const auto* const program = static_cast<const regex_program*>(code_);

    if (program == nullptr) {
        NEFORCE_THROW_EXCEPTION(regex_exception("Uninitialized regex object"));
    }

    const size_t length = str.length();

    if (program->literal_valid || program->simple_run_valid) {
        const auto owner = make_shared<string>(str);
        const string_view subject = owner->view();
        const size_t initial_reserve =
                length / 4 + 16 < maximum_initial_reserve ? length / 4 + 16 : maximum_initial_reserve;
        results.reserve(initial_reserve);
        size_t start = 0;
        size_t first = 0;
        size_t last = 0;

        if (program->literal_valid) {
            const size_t literal_length = program->literal_bytes.size();

            while (start < length && literal_find(program, owner->data(), length, start, first)) {
                results.emplace_back(subject, first, literal_length);
                results.back().owner_ = owner;
                start = first + literal_length;
            }
        } else {
            while (start < length && simple_run_find(program, owner->data(), length, start, first, last)) {
                results.emplace_back(subject, first, last - first);
                results.back().owner_ = owner;
                start = last;
            }
        }

        return results;
    }

    regex_ensure_analysis(const_cast<regex_program*>(program));

    if (!regex_required_present(program, str.data(), length, 0)) {
        return results;
    }

    const auto owner = make_shared<string>(str);
    const string_view subject = owner->view();
    const char* const bytes = owner->data();

    auto* const match_data = regex_match_create(program);

    if (match_data == nullptr) {
        NEFORCE_THROW_EXCEPTION(regex_exception("Failed to create match data"));
    }

    auto match_data_deleter = [match_data]() noexcept { regex_match_free(match_data); };
    const scope_exit<decltype(match_data_deleter)> match_data_guard(match_data_deleter);

    // Reserve for a typical match density so that dense subjects avoid a reallocation copy, while the cap keeps
    // large subjects from reserving address space they never touch.
    const size_t initial_reserve =
            length / 4 + 16 < maximum_initial_reserve ? length / 4 + 16 : maximum_initial_reserve;
    results.reserve(initial_reserve);

    size_t start_offset = 0;

    while (start_offset <= length) {
        const int rc = regex_exec(program, bytes, length, start_offset, 0, match_data);

        if (rc < 0) {
            if (rc == match_result_nomatch) {
                break;
            }

            NEFORCE_THROW_EXCEPTION(regex_exception(rc == match_result_bad_utf
                                                            ? "Invalid UTF-8 sequence in subject"
                                                            : "Regular expression match limit exceeded"));
        }

        const size_t* const ovector = regex_ovector(match_data);

        if (results.size() == results.capacity()) {
            const size_t consumed = start_offset > 0 ? start_offset : 1;
            const size_t density = length / consumed;
            const size_t limit = length + 8;
            size_t estimate = density > 0 ? results.size() * density + 16 : results.capacity() * 2;
            estimate = min(estimate, limit);
            if (estimate > results.capacity()) {
                results.reserve(estimate);
            }
        }

        results.emplace_back(subject, ovector[0], ovector[1] - ovector[0]);
        match_result& slot = results.back();

        if (rc > 1) {
            auto* const block = new match_result::group_block;
            block->count = static_cast<size_t>(rc);
            block->entries.reserve(static_cast<size_t>(rc));

            for (int group = 0; group < rc; ++group) {
                if (ovector[static_cast<ptrdiff_t>(group) * 2L] != unset_offset &&
                    ovector[static_cast<ptrdiff_t>(group) * 2L + 1L] != unset_offset) {
                    block->entries.emplace_back(ovector[static_cast<ptrdiff_t>(group) * 2L],
                                                ovector[static_cast<ptrdiff_t>(group) * 2L + 1L] -
                                                        ovector[static_cast<ptrdiff_t>(group) * 2L]);
                } else {
                    block->entries.emplace_back(string::npos, 0);
                }
            }

            slot.groups_ = block;
        }

        slot.owner_ = owner;
        start_offset = ovector[1] == ovector[0] ? ovector[0] + 1 : ovector[1];

        if (start_offset > length) {
            break;
        }
    }

    return results;
}

string regex::replace_first(const string& str, const string_view fmt) const {
    const auto result = search(str);
    if (!result.matched()) {
        return str;
    }

    string output;
    output.reserve(str.length() + fmt.length());

    output.append(str, 0, result.position());
    output.append(result.format(fmt));
    output.append(str, result.position() + result.length());

    return output;
}

string regex::replace_all(const string& str, const string_view fmt) const {
    string result;
    const auto* const subject = str.data();
    const size_t length = str.length();
    const auto* const program = static_cast<const regex_program*>(code_);

    if (program == nullptr) {
        NEFORCE_THROW_EXCEPTION(regex_exception("Uninitialized regex object"));
    }

    size_t last_pos = 0;
    size_t start_offset = 0;

    // A replacement without any "$" escape is copied verbatim, which avoids building one string per match.
    bool literal_format = true;

    for (size_t index = 0; index < fmt.length(); ++index) {
        if (fmt[index] == '$') {
            literal_format = false;
            break;
        }
    }

    if (literal_format) {
        if (program->literal_valid) {
            return replace_all_literal(program, str, fmt);
        }

        if (program->simple_run_valid) {
            return replace_all_simple_run(program, str, fmt);
        }
    }

    regex_ensure_analysis(const_cast<regex_program*>(program));

    if (!regex_required_present(program, subject, length, 0)) {
        return str;
    }

    while (start_offset <= length) {
        auto match = do_match_borrowed(subject, length, start_offset, 0, str.view());

        if (!match.matched()) {
            break;
        }

        result.append(str, last_pos, match.position() - last_pos);

        if (literal_format) {
            result.append(fmt);
        } else {
            result.append(match.format(fmt));
        }

        last_pos = match.position() + match.length();
        start_offset = last_pos + (match.length() == 0 ? 1 : 0);
    }

    result.append(str, last_pos);
    return result;
}

string regex::replace_all_callback(const string& str, function<string(const match_result&)> callback) const {
    string result;
    const auto* const subject = str.data();
    const size_t length = str.length();
    auto* const program = const_cast<regex_program*>(static_cast<const regex_program*>(code_));
    regex_ensure_analysis(program);
    size_t last_pos = 0;
    size_t start_offset = 0;

    if (!regex_required_present(program, subject, length, 0)) {
        return str;
    }

    while (start_offset <= length) {
        auto match = do_match_borrowed(subject, length, start_offset, 0, str.view());

        if (!match.matched()) {
            break;
        }

        result.append(str, last_pos, match.position() - last_pos);
        result.append(callback(match));

        last_pos = match.position() + match.length();
        start_offset = last_pos + (match.length() == 0 ? 1 : 0);
    }

    result.append(str, last_pos);
    return result;
}

vector<string> regex::split(const string& str, const int max_splits) const {
    vector<string> parts;
    const auto* const subject = str.data();
    const size_t length = str.length();
    const auto* const program = static_cast<const regex_program*>(code_);

    if (program == nullptr) {
        NEFORCE_THROW_EXCEPTION(regex_exception("Uninitialized regex object"));
    }

    size_t last_pos = 0;
    size_t start_offset = 0;
    int splits = 0;

    if (program->literal_valid) {
        size_t position = 0;

        while ((max_splits < 0 || splits < max_splits) &&
               literal_find(program, subject, length, start_offset, position)) {
            parts.push_back(str.substr(last_pos, position - last_pos));
            last_pos = position + program->literal_bytes.size();
            start_offset = last_pos;
            ++splits;
        }

        parts.push_back(str.tail(last_pos));
        return parts;
    }

    regex_ensure_analysis(const_cast<regex_program*>(program));

    if (!regex_required_present(program, subject, length, 0)) {
        parts.push_back(str);
        return parts;
    }

    while (start_offset <= length) {
        if (max_splits >= 0 && splits >= max_splits) {
            break;
        }

        auto match = do_match_borrowed(subject, length, start_offset, 0, str.view());

        if (!match.matched()) {
            break;
        }

        parts.push_back(str.substr(last_pos, match.position() - last_pos));

        if (match.size() > 1) {
            for (size_t index = 1; index < match.size(); ++index) {
                parts.emplace_back(match[index].data(), match[index].size());
            }
        }

        last_pos = match.position() + match.length();
        start_offset = last_pos + (match.length() == 0 ? 1 : 0);
        ++splits;
    }

    parts.push_back(str.tail(last_pos));
    return parts;
}

void regex::reset() noexcept {
    if (code_ != nullptr) {
        regex_free(static_cast<regex_program*>(code_));
    }
    code_ = nullptr;
    pattern_ = nullptr;
    options_ = regex_option::none;
    capture_count_ = 0;
}

void regex_iterator::find_next() {
    if (regex_ == nullptr || !regex_->valid() || subject_ == nullptr || next_pos_ > subject_->size()) {
        current_ = match_result{};
        done_ = true;
        return;
    }

    auto result = regex_->do_match_owned(subject_, subject_->size(), next_pos_, 0);
    if (result.matched()) {
        next_pos_ = result.position() + max(result.length(), static_cast<size_t>(1));
        if (next_pos_ > subject_->size()) {
            next_pos_ = subject_->size() + 1;
        }
        current_ = move(result);
    } else {
        current_ = match_result{};
        done_ = true;
    }
}

regex_iterator::regex_iterator(const regex* re, string str, const size_t pos) :
regex_(re),
subject_(make_shared<string>(move(str))),
next_pos_(pos),
done_(false) {
    if (re != nullptr) {
        regex_ensure_analysis(const_cast<regex_program*>(static_cast<const regex_program*>(re->code_)));
    }

    if (re == nullptr || !re->valid() ||
        !regex_required_present(static_cast<const regex_program*>(re->code_), subject_->data(), subject_->size(),
                                pos)) {
        done_ = true;
        return;
    }

    find_next();
}

regex_iterator& regex_iterator::operator++() {
    if (!done_) {
        find_next();
    }
    return *this;
}

bool regex_iterator::operator==(const regex_iterator& other) const noexcept {
    if (done_ && other.done_) {
        return true;
    }
    if (done_ || other.done_) {
        return false;
    }
    return regex_ == other.regex_ && subject_.get() == other.subject_.get() && next_pos_ == other.next_pos_;
}

void regex_token_iterator::find_next() {
    if (state_ == state::end) {
        current_ = "";
        return;
    }
    if (state_ == state::after_last) {
        current_ = "";
        state_ = state::end;
        return;
    }

    if (index_ < 0) {
        switch (state_) {
            case state::before_first: {
                if (match_iterator_ != end_iterator_) {
                    constexpr size_t start = 0;
                    const size_t end = match_iterator_->position();
                    current_ = (start < end) ? subject_.view(start, end - start) : "";
                    last_pos_ = match_iterator_->position() + match_iterator_->length();
                    ++match_iterator_;
                    state_ = state::between_matches;
                } else {
                    current_ = subject_.view();
                    state_ = state::after_last;
                }
                break;
            }
            case state::between_matches: {
                if (match_iterator_ != end_iterator_) {
                    const size_t start = last_pos_;
                    const size_t end = match_iterator_->position();
                    current_ = (start < end) ? subject_.view(start, end - start) : "";
                    last_pos_ = match_iterator_->position() + match_iterator_->length();
                    ++match_iterator_;
                } else {
                    if (last_pos_ < subject_.length()) {
                        current_ = subject_.view(last_pos_);
                    } else {
                        current_ = "";
                    }
                    state_ = state::after_last;
                }
                break;
            }
            default: {
                state_ = state::end;
                current_ = "";
                break;
            }
        }
        return;
    }

    switch (state_) {
        case state::before_first: {
            if (match_iterator_ != end_iterator_) {
                if (static_cast<size_t>(index_) < match_iterator_->size()) {
                    current_ = (*match_iterator_)[index_];
                } else {
                    current_ = "";
                }
                ++match_iterator_;
                state_ = state::between_matches;
            } else {
                state_ = state::end;
                current_ = "";
            }
            break;
        }
        case state::between_matches: {
            if (match_iterator_ != end_iterator_) {
                if (static_cast<size_t>(index_) < match_iterator_->size()) {
                    current_ = (*match_iterator_)[index_];
                } else {
                    current_ = "";
                }
                ++match_iterator_;
            } else {
                state_ = state::end;
            }
            break;
        }
        default: {
            state_ = state::end;
            current_ = "";
            break;
        }
    }
}

regex_token_iterator::regex_token_iterator(const regex* re, string str, const int index) :
regex_(re),
subject_(move(str)),
index_(index) {
    if (regex_ != nullptr && !subject_.empty()) {
        match_iterator_ = regex_->begin(subject_);
        end_iterator_ = regex_->end(subject_);

        if (index_ >= 0) {
            state_ = state::before_first;
            find_next();
        } else {
            if (match_iterator_ == end_iterator_) {
                current_ = subject_.view();
                state_ = state::after_last;
            } else {
                state_ = state::before_first;
                find_next();
            }
        }
    } else {
        state_ = state::end;
        current_ = "";
    }
}

regex_token_iterator& regex_token_iterator::operator++() {
    if (state_ != state::end) {
        find_next();
    }
    return *this;
}

bool regex_token_iterator::operator==(const regex_token_iterator& other) const noexcept {
    if (state_ == state::end && other.state_ == state::end) {
        return true;
    }
    if (state_ != other.state_) {
        return false;
    }

    return regex_ == other.regex_ && subject_ == other.subject_ && match_iterator_ == other.match_iterator_ &&
           index_ == other.index_ && last_pos_ == other.last_pos_;
}

NEFORCE_END_NAMESPACE__
