#ifndef NEFORCE_CORE_STRING_REGEX_ENGINE_BRIDGE_SRC__
#define NEFORCE_CORE_STRING_REGEX_ENGINE_BRIDGE_SRC__
#include <NeForce/core/atomic/atomic.hpp>
#include "engine_compiler.hpp"
#include "engine_parser.hpp"
#include "engine_vm.hpp"
NEFORCE_BEGIN_NAMESPACE__

struct regex_program;
struct regex_match;

regex_program* regex_compile(const char* pattern, size_t length, uint32_t options, int* error_code,
                             size_t* error_offset, char* message, size_t message_size);

void regex_free(regex_program* program) noexcept;

int regex_capture_count(const regex_program* program) noexcept;

void regex_analysis_of(const regex_program* program, bool* nested, bool* risk) noexcept;

int regex_group_index(const regex_program* program, const char* name, size_t length) noexcept;

regex_match* regex_match_create(const regex_program* program);

void regex_match_free(regex_match* data) noexcept;

int regex_exec(const regex_program* program, const char* subject, size_t length, size_t start_offset, uint32_t options,
               regex_match* data);

const size_t* regex_ovector(const regex_match* data) noexcept;

struct fixed_match_element {
    bool is_class = false;
    uint8_t literal = 0;
    uint16_t class_index = 0;
};

struct regex_program {
    int references = 1;
    vector<instruction> code;
    vector<char_class> classes;
    int capture_count = 0;
    int loop_count = 0;
    uint32_t options = 0;
    bool has_nested_quantifier = false;
    bool may_backtrack_exponentially = false;
    vector<string> names;
    bool anchored_start = false;
    bool has_start_bitmap = false;
    int required_count = 0;
    int start_run_class = -1;
    int start_run_literal = -1;
    uint8_t start_bitmap[32] = {};
    uint8_t required_masks[2][32] = {};
    uint8_t required_lut[256] = {};
    uint8_t required_full = 0;
    bool literal_valid = false;
    vector<char> literal_bytes;
    string pattern;
    bool simple_run_valid = false;
    int simple_run_class = -1;
    int simple_run_minimum = 1;
    bool fixed_match_valid = false;
    uint8_t fixed_width = 0;
    fixed_match_element fixed_match[32] = {};
    vector<node> nodes;
    int32_t root = -1;
    bump_arena arena;
    atomic<int> analysis_state{0};
};

inline bool node_contains_repeat(const vector<node>& nodes, const int32_t index) {
    const node& entry = nodes[static_cast<size_t>(index)];

    if (entry.type == node::kind::repeat) {
        return true;
    }

    for (const int32_t child: entry.children) {
        if (node_contains_repeat(nodes, child)) {
            return true;
        }
    }

    return false;
}

inline bool node_has_nested_repeat(const vector<node>& nodes, const int32_t index) {
    const node& entry = nodes[static_cast<size_t>(index)];

    if (entry.type == node::kind::repeat) {
        for (const int32_t child: entry.children) {
            if (node_contains_repeat(nodes, child)) {
                return true;
            }
        }
        return false;
    }

    for (const int32_t child: entry.children) {
        if (node_has_nested_repeat(nodes, child)) {
            return true;
        }
    }

    return false;
}

inline void apply_compiler_result(compiler& builder, regex_program* const program) {
    program->code = move(builder.code);
    program->loop_count = builder.loop_count;
    program->has_nested_quantifier = builder.nested_quantifier_;
    program->may_backtrack_exponentially = builder.exponential_risk_;
    program->required_count = builder.required_count_;
    program->required_full = 0;
    program->start_run_class = builder.start_run_class_;
    program->start_run_literal = builder.start_run_literal_;
    memory_copy(program->required_masks, builder.required_masks_, sizeof(program->required_masks));

    for (size_t bucket = 0; bucket < sizeof(program->required_lut); ++bucket) {
        program->required_lut[bucket] = 0;
    }

    if (program->required_count > 0) {
        program->required_full = static_cast<uint8_t>((1U << program->required_count) - 1U);

        for (int mask = 0; mask < program->required_count; ++mask) {
            const auto bit = static_cast<uint8_t>(1U << mask);

            for (size_t bucket = 0; bucket < sizeof(program->required_masks[0]); ++bucket) {
                auto remaining = static_cast<uintptr_t>(program->required_masks[mask][bucket]);

                while (remaining != 0) {
                    const auto offset = static_cast<size_t>(countr_zero(remaining));
                    program->required_lut[bucket * 8 + offset] |= bit;
                    remaining &= remaining - 1U;
                }
            }
        }
    }

    program->anchored_start = builder.start_anchored_;
    program->has_start_bitmap = builder.start_valid_ && !builder.start_anchored_;

    if (program->has_start_bitmap) {
        memory_copy(program->start_bitmap, builder.start_bits_.bits, sizeof(program->start_bitmap));
    }
}

inline void compile_program_full(regex_program* const program) {
    for (char_class& cls: program->classes) {
        if (!cls.ascii_ready) {
            cls.build_ascii();
        }
    }

    compiler builder(program->nodes, program->classes, program->capture_count);
    builder.configure(program->options);
    builder.compile(program->root);
    apply_compiler_result(builder, program);
}

inline void regex_ensure_analysis(regex_program* const program) {
    if (program == nullptr || program->analysis_state.load(memory_order_acquire) == 2) {
        return;
    }

    for (;;) {
        const int state = program->analysis_state.load(memory_order_acquire);

        if (state == 2) {
            return;
        }

        if (state == 1) {
            continue;
        }

        int expected = 0;

        if (!program->analysis_state.compare_exchange_strong(expected, 1)) {
            continue;
        }

        try {
            compile_program_full(program);
            program->analysis_state.store(2, memory_order_release);
        } catch (...) {
            program->analysis_state.store(0, memory_order_release);
            throw;
        }

        return;
    }
}

// The precheck is a single lookup per byte through a byte-to-class map, so it stays cheaper than the scan it
// avoids even for short subjects, and it keeps pathological patterns from spending their whole step budget.
NEFORCE_NODISCARD inline bool regex_required_present(const regex_program* program, const char* subject,
                                                     const size_t length, const size_t start_offset) noexcept {
    if (program == nullptr || program->required_count == 0) {
        return true;
    }

    if (start_offset >= length) {
        return false;
    }

    const uint8_t* const lut = program->required_lut;
    const uint8_t full = program->required_full;
    uint8_t found = 0;

    for (size_t position = start_offset; position < length; ++position) {
        found |= lut[static_cast<uint8_t>(subject[position])];

        if (found == full) {
            return true;
        }
    }

    return false;
}

NEFORCE_NODISCARD inline bool start_bit_set(const regex_program* program, const unsigned char byte) noexcept {
    return (program->start_bitmap[byte >> 3] & static_cast<uint8_t>(1U << (byte & 7U))) != 0;
}

struct regex_match {
    vector<size_t> ovector;
};

inline bool collect_literal_bytes(const vector<node>& nodes, const int32_t index, vector<char>& out) {
    const node& entry = nodes[static_cast<size_t>(index)];

    if (entry.type == node::kind::literal) {
        if (entry.caseless || entry.code_point > 0xFFU) {
            return false;
        }

        out.push_back(static_cast<char>(entry.code_point));
        return true;
    }

    if (entry.type == node::kind::concat) {
        for (const int32_t child: entry.children) {
            if (!collect_literal_bytes(nodes, child, out)) {
                return false;
            }
        }

        return true;
    }

    return false;
}

inline bool append_fixed_element(const vector<node>& nodes, const vector<char_class>& classes, const int32_t index,
                                 fixed_match_element* const out, uint8_t& width) {
    const node& entry = nodes[static_cast<size_t>(index)];

    switch (entry.type) {
        case node::kind::literal:
            if (entry.caseless || entry.code_point > 0xFFU || width >= 32U) {
                return false;
            }

            out[width].is_class = false;
            out[width].literal = static_cast<uint8_t>(entry.code_point);
            ++width;
            return true;
        case node::kind::char_class:
            if (entry.class_index < 0 || entry.class_index > 0xFFFF || width >= 32U) {
                return false;
            }

            out[width].is_class = true;
            out[width].class_index = static_cast<uint16_t>(entry.class_index);
            ++width;
            return true;
        case node::kind::repeat:
            if (entry.minimum <= 0 || entry.minimum != entry.maximum || entry.children.empty()) {
                return false;
            }

            for (int32_t count = 0; count < entry.minimum; ++count) {
                if (!append_fixed_element(nodes, classes, entry.children[0], out, width)) {
                    return false;
                }
            }
            return true;
        case node::kind::concat:
            for (const int32_t child: entry.children) {
                if (!append_fixed_element(nodes, classes, child, out, width)) {
                    return false;
                }
            }
            return true;
        case node::kind::capture:
        case node::kind::group:
        case node::kind::atomic:
            return !entry.children.empty() && append_fixed_element(nodes, classes, entry.children[0], out, width);
        default:
            return false;
    }
}

inline void detect_fast_paths(const vector<node>& nodes, const vector<char_class>& classes, const int32_t root,
                              const uint32_t options, regex_program* const program) {
    if ((options & (opt_caseless | opt_utf | opt_ucp | opt_firstline)) == 0U) {
        vector<char> literal;

        if (collect_literal_bytes(nodes, root, literal) && !literal.empty()) {
            program->literal_valid = true;
            program->literal_bytes = move(literal);
        }
    }

    if ((options & (opt_utf | opt_firstline)) == 0U) {
        const node& top = nodes[static_cast<size_t>(root)];

        if (top.type == node::kind::repeat && top.minimum >= 1 && top.maximum < 0 &&
            top.mode != node::repeat_mode::lazy && !top.children.empty()) {
            const node& child = nodes[static_cast<size_t>(top.children[0])];

            if (child.type == node::kind::char_class && child.class_index >= 0) {
                program->simple_run_valid = true;
                program->simple_run_class = child.class_index;
                program->simple_run_minimum = top.minimum;
            }
        }

        uint8_t width = 0;
        fixed_match_element elements[32];

        if (append_fixed_element(nodes, classes, root, elements, width) && width > 0U) {
            program->fixed_match_valid = true;
            program->fixed_width = width;

            for (uint8_t index = 0; index < width; ++index) {
                program->fixed_match[index] = elements[index];
            }
        }
    }
}

inline regex_program* regex_compile(const char* pattern, const size_t length, const uint32_t options, int* error_code,
                                    size_t* error_offset, char* message, const size_t message_size) {
    if (error_code != nullptr) {
        *error_code = 0;
    }
    if (error_offset != nullptr) {
        *error_offset = 0;
    }

    try {
        if ((options & ~accepted_options) != 0U) {
            throw compile_failure{err_unsupported_option, 0};
        }

        parser parsed(pattern, length, options);
        const int32_t root = parsed.parse();
        const bool nested = node_has_nested_repeat(parsed.nodes, root);

        if (nested) {
            for (char_class& cls: parsed.classes) {
                cls.build_ascii();
            }
        }
        compiler builder(parsed.nodes, parsed.classes, parsed.capture_count);
        builder.configure(options);

        if (nested) {
            builder.compile(root);
        } else {
            builder.compile_minimal(root);
        }

        auto* program = new regex_program;
        program->pattern.assign(pattern, length);
        program->classes = move(parsed.classes);
        program->capture_count = parsed.capture_count;
        program->names = move(parsed.names);
        program->nodes = move(parsed.nodes);
        program->root = root;
        program->arena = parsed.take_arena();
        program->options = options;
        apply_compiler_result(builder, program);
        program->analysis_state.store(nested ? 2 : 0, memory_order_release);
        detect_fast_paths(program->nodes, program->classes, root, options, program);

        if (program->simple_run_valid || program->fixed_match_valid) {
            for (char_class& cls: program->classes) {
                cls.build_ascii();
            }
        }
        return program;
    } catch (const compile_failure& failure) {
        if (error_code != nullptr) {
            *error_code = failure.code;
        }
        if (error_offset != nullptr) {
            *error_offset = failure.offset;
        }
        if (message != nullptr && message_size > 0) {
            const char* text = error_message(failure.code);
            string_copy(message, text, message_size - 1);
            message[message_size - 1] = '\0';
        }
        return nullptr;
    } catch (...) {
        if (error_code != nullptr) {
            *error_code = err_unsupported_feature;
        }
        if (message != nullptr && message_size > 0) {
            string_copy(message, error_message(err_unsupported_feature), message_size - 1);
            message[message_size - 1] = '\0';
        }
        return nullptr;
    }
}

struct program_cache_slot {
    uint32_t options = 0;
    regex_program* program = nullptr;
    unsigned long long stamp = 0;
};

struct program_cache {
    static constexpr size_t capacity = 8;

    program_cache_slot slots[capacity];
    unsigned long long clock = 0;

    ~program_cache() {
        for (program_cache_slot& slot: slots) {
            if (slot.program != nullptr) {
                regex_free(slot.program);
                slot.program = nullptr;
            }
        }
    }
};

inline program_cache& program_cache_of() noexcept {
    thread_local program_cache cache;
    return cache;
}

inline regex_program* regex_compile_cached(const char* pattern, const size_t length, const uint32_t options,
                                           int* error_code, size_t* error_offset, char* message,
                                           const size_t message_size) {
    program_cache& cache = program_cache_of();
    ++cache.clock;

    for (program_cache_slot& slot: cache.slots) {
        if (slot.program != nullptr && slot.options == options && slot.program->pattern.length() == length &&
            memory_compare(slot.program->pattern.data(), pattern, length) == 0) {
            slot.stamp = cache.clock;
            ++slot.program->references;
            return slot.program;
        }
    }

    regex_program* program = regex_compile(pattern, length, options, error_code, error_offset, message, message_size);

    if (program == nullptr) {
        return nullptr;
    }

    program_cache_slot* victim = &cache.slots[0];

    for (program_cache_slot& slot: cache.slots) {
        if (slot.program == nullptr) {
            victim = &slot;
            break;
        }

        if (slot.stamp < victim->stamp) {
            victim = &slot;
        }
    }

    if (victim->program != nullptr) {
        regex_free(victim->program);
    }

    victim->options = options;
    victim->program = program;
    victim->stamp = cache.clock;
    ++program->references;

    return program;
}

inline void regex_free(regex_program* program) noexcept {
    if (program == nullptr || --program->references > 0) {
        return;
    }

    delete program;
}

inline int regex_group_index(const regex_program* program, const char* const name, const size_t length) noexcept {
    if (program == nullptr || name == nullptr || length == 0) {
        return -1;
    }

    for (size_t index = 1; index < program->names.size(); ++index) {
        const string& candidate = program->names[index];

        if (candidate.size() == length && memory_compare(candidate.data(), name, length) == 0) {
            return static_cast<int>(index);
        }
    }

    return -1;
}

inline void regex_analysis_of(const regex_program* program, bool* const nested, bool* const risk) noexcept {
    if (nested != nullptr) {
        *nested = program != nullptr && program->has_nested_quantifier;
    }

    if (risk != nullptr) {
        *risk = program != nullptr && program->may_backtrack_exponentially;
    }
}

inline int regex_capture_count(const regex_program* program) noexcept {
    return program != nullptr ? program->capture_count : 0;
}

struct exec_context {
    match_state state;
    regex_match match;
};

inline exec_context& exec_context_of() noexcept {
    thread_local exec_context context;
    return context;
}

inline void reset_offsets(vector<size_t>& values, const size_t count) {
    if (values.size() != count) {
        values.resize(count);
    }

    for (size_t index = 0; index < count; ++index) {
        values[index] = invalid_offset;
    }
}

inline regex_match* regex_match_create(const regex_program* program) {
    if (program == nullptr) {
        return nullptr;
    }

    regex_match& match = exec_context_of().match;

    const size_t slots = (static_cast<size_t>(program->capture_count) + 1) * 2;

    if (match.ovector.size() != slots) {
        match.ovector.resize(slots);
    }

    return &match;
}

inline void regex_match_free(regex_match* /*unused*/) noexcept {}

inline int regex_exec(const regex_program* program, const char* subject, const size_t length, const size_t start_offset,
                      const uint32_t options, regex_match* data) {
    if (program == nullptr || data == nullptr || subject == nullptr) {
        return match_result_nomatch;
    }

    const size_t capture_slots = (static_cast<size_t>(program->capture_count) + 1) * 2;

    match_state& state = exec_context_of().state;
    state.code = &program->code;
    state.classes = &program->classes;
    state.subject = subject;
    state.length = length;
    state.search_start = start_offset <= length ? start_offset : length;
    state.utf = (program->options & opt_utf) != 0;
    state.ucp = (program->options & opt_ucp) != 0;
    state.match_unset_backref = (program->options & opt_match_unset_backref) != 0;
    reset_offsets(state.slots, capture_slots);

    if (state.loops.size() != static_cast<size_t>(program->loop_count)) {
        state.loops.resize(static_cast<size_t>(program->loop_count));
    }

    for (size_t& loop: state.loops) {
        loop = 0;
    }

    state.undo_index.clear();
    state.undo_value.clear();
    state.frames.clear();
    state.calls.clear();
    state.active_call = -1;
    ssize_t steps = 0;
    state.steps = 0;
    state.error = 0;
    state.pruned = false;
    state.skip_to = invalid_offset;

    const bool anchored = (options & match_anchored) != 0;
    const bool end_anchored = (options & match_end_anchored) != 0;
    const bool first_line = (program->options & opt_firstline) != 0;
    const bool single_start = anchored || program->anchored_start;

    size_t start = start_offset <= length ? start_offset : length;

    if (program->anchored_start && start_offset != 0) {
        return match_result_nomatch;
    }

    while (!single_start || start == start_offset) {
        if (program->has_start_bitmap) {
            while (start < length && !start_bit_set(program, static_cast<unsigned char>(subject[start]))) {
                ++start;
            }

            if (start >= length) {
                break;
            }
        }

        if (program->start_run_class >= 0 && start < length) {
            const char_class& run_class = program->classes[static_cast<size_t>(program->start_run_class)];

            if (run_class.contains(static_cast<unsigned char>(subject[start]))) {
                size_t run_end = start;

                while (run_end < length && run_class.contains(static_cast<unsigned char>(subject[run_end]))) {
                    ++run_end;
                }

                if (run_end >= length || static_cast<unsigned char>(subject[run_end]) !=
                                                 static_cast<unsigned char>(program->start_run_literal)) {
                    start = run_end;
                    continue;
                }
            }
        }

        if (first_line) {
            bool stopped = false;

            for (size_t index = 0; index < start; ++index) {
                if (subject[index] == '\n') {
                    stopped = true;
                    break;
                }
            }

            if (stopped) {
                break;
            }
        }

        state.attempt_limit = steps + attempt_steps < maximum_steps ? steps + attempt_steps : maximum_steps;

        if (!state.utf || is_boundary(state, start)) {
            const size_t mark = state.undo_index.size();
            size_t end = 0;

            if (run(state, 0, start, end, steps, invalid_offset)) {
                if (!end_anchored || end == length) {
                    data->ovector.assign(capture_slots, invalid_offset);

                    int highest = 0;
                    for (size_t group = 0; group < capture_slots / 2; ++group) {
                        data->ovector[group * 2] = state.slots[group * 2];
                        data->ovector[group * 2 + 1] = state.slots[group * 2 + 1];

                        if (state.slots[group * 2] != invalid_offset) {
                            highest = static_cast<int>(group);
                        }
                    }

                    return highest + 1;
                }

                rollback(state, mark);
            } else if (state.error != 0) {
                return state.error;
            }

            if (state.pruned) {
                const size_t target = state.skip_to;
                state.pruned = false;
                state.skip_to = invalid_offset;

                if (target == invalid_offset || target <= start) {
                    break;
                }

                // (*SKIP) restarts the scan at the recorded position without an extra character step.
                start = target;
                continue;
            }
        }

        if (start >= length) {
            break;
        }

        size_t step = 1;

        if (state.utf) {
            uint32_t code_point = 0;
            const size_t used = decode_at(state, start, code_point);
            step = used == 0 ? 1 : used;
        }

        start += step;
    }

    return match_result_nomatch;
}

inline const size_t* regex_ovector(const regex_match* data) noexcept {
    return data != nullptr ? data->ovector.data() : nullptr;
}

NEFORCE_END_NAMESPACE__
#endif // NEFORCE_CORE_STRING_REGEX_ENGINE_BRIDGE_SRC__
