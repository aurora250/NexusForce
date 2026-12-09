#ifndef NEFORCE_TESTS_TUI_HELPER_HPP__
#define NEFORCE_TESTS_TUI_HELPER_HPP__
#include <NeForce/core/async/execution/reactor.hpp>
#include <NeForce/core/async/execution/serial_executor.hpp>
#include <NeForce/tui/component/component.hpp>
#include <NeForce/tui/events.hpp>
#include <NeForce/tui/input_parser.hpp>
namespace test {
    using namespace neforce;
    using namespace neforce::tui;

    inline key_event make_key(const key_event::type type, const key_modifier mods = key_modifier::none) {
        key_event e;
        e.key = type;
        e.mods = mods;
        return e;
    }

    inline key_event make_char(const char32_t ch, const key_modifier mods = key_modifier::none) {
        key_event e;
        e.key = key_event::type::printable;
        e.cp = codepoint{ch};
        e.mods = mods;
        return e;
    }

    inline key_event make_printable(const char ch) {
        key_event e;
        e.key = key_event::type::printable;
        e.cp = codepoint(static_cast<uint32_t>(ch));
        return e;
    }

    inline mouse_event make_mouse(const mouse_action action) {
        mouse_event e;
        e.x = 4;
        e.y = 7;
        e.button = mouse_button::left;
        e.action = action;
        return e;
    }

    struct host_root : component<> {
        element render() override {
            if (child_count() == 0) {
                return element::empty();
            }
            elements parts;
            for (size_t i = 0; i < child_count(); ++i) {
                parts.push_back(child_at(i)->render());
            }
            return element::vbox(move(parts));
        }

        template <typename T>
        state<T>& make_state(T initial) {
            return this->create_state<T>(_NEFORCE move(initial));
        }

        void bind(serial_executor& s, reactor& c) {
            strand_ = &s;
            ctx_ = &c;
        }
    };

    struct component_host : component<> {
        element render() override {
            if (child_count() == 0) {
                return element::empty();
            }
            return child_at(0)->render();
        }

        template <typename T>
        state<T>& make_state(T initial) {
            return this->create_state<T>(_NEFORCE move(initial));
        }
    };

    struct fixed_root : component<> {
        element content = element::empty();

        element render() override { return content; }

        template <typename T>
        state<T>& make_state(T initial) {
            return this->create_state<T>(_NEFORCE move(initial));
        }

        void bind(serial_executor& s, reactor& c) {
            strand_ = &s;
            ctx_ = &c;
        }
    };

    struct leaf_component : component<> {
        string label = "leaf";
        int key_calls = 0;
        int mouse_calls = 0;
        bool consume_keys = false;
        bool leaf_focusable = true;
        key_event::type last_key = key_event::type::unknown;
        int last_mouse_x = -1;

        element render() override { return element::text(label); }

        bool on_key(const key_event& e) override {
            ++key_calls;
            last_key = e.key;
            return consume_keys;
        }

        bool on_mouse(const mouse_event& e) override {
            ++mouse_calls;
            last_mouse_x = e.x;
            return true;
        }

        NEFORCE_NODISCARD bool focusable() const override { return leaf_focusable; }

        void bind(serial_executor& s, reactor& c) {
            strand_ = &s;
            ctx_ = &c;
        }

        component_base* adopt(unique_ptr<component_base> child) {
            component_base* raw = child.get();
            add_child(move(child));
            return raw;
        }

        template <typename T>
        state<T>& make_state(T initial) {
            return this->create_state<T>(_NEFORCE move(initial));
        }
    };

    struct test_component : component<> {
        int render_count = 0;

        element render() override {
            ++render_count;
            return element::text("hello");
        }

        template <typename T>
        state<T>& create_public_state(serial_executor& s, reactor& c, T initial) {
            strand_ = &s;
            ctx_ = &c;
            return this->create_state<T>(_NEFORCE move(initial));
        }
    };

    struct parser_runner {
        input_parser parser;
        vector<parsed_input> events;

        void feed_bytes(const char* bytes, const size_t len) {
            for (size_t i = 0; i < len; ++i) {
                parsed_input in;
                if (parser.feed(static_cast<byte_t>(bytes[i]), in)) {
                    events.push_back(in);
                }
            }
            parsed_input pending;
            if (parser.flush(pending)) {
                events.push_back(pending);
            }
        }

        void feed_string(const string_view text) { feed_bytes(text.data(), text.size()); }

        NEFORCE_NODISCARD size_t size() const noexcept { return events.size(); }

        NEFORCE_NODISCARD const parsed_input& at(const size_t i) const { return events[i]; }

        NEFORCE_NODISCARD bool only_key(const key_event::type t) const {
            return events.size() == 1 && events[0].type == parsed_input::kind::key && events[0].key.key == t;
        }
    };
} // namespace test
#endif // NEFORCE_TESTS_TUI_HELPER_HPP__
