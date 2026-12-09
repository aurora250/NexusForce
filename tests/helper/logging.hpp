#ifndef NEFORCE_TESTS_LOGGING_HELPER_HPP__
#define NEFORCE_TESTS_LOGGING_HELPER_HPP__
#include <NeForce/logging/logger.hpp>
namespace test {
    using namespace neforce;

    class mock_sink : public log_sink {
    public:
        vector<log_event> events;
        size_t flush_count = 0;

        void log(const log_event& event) override { events.push_back(event); }

        void flush() override { ++flush_count; }
    };

    inline auto root() { return logger_registry::instance().root_logger(); }
} // namespace test
#endif // NEFORCE_TESTS_LOGGING_HELPER_HPP__
