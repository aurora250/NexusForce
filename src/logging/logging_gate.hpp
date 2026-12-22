#ifndef NEFORCE_LOGGING_LOGGING_GATE_HPP__
#define NEFORCE_LOGGING_LOGGING_GATE_HPP__
#include "NeForce/core/sync/shared_mutex.hpp"
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_INNER__

void logging_gate_enter() noexcept;
void logging_gate_leave() noexcept;

class logging_gate_guard {
    bool enabled_;

public:
    explicit logging_gate_guard(const bool enabled = true) noexcept :
    enabled_(enabled) {
        if (enabled_) {
            logging_gate_enter();
        }
    }

    ~logging_gate_guard() {
        if (enabled_) {
            logging_gate_leave();
        }
    }

    logging_gate_guard(const logging_gate_guard&) = delete;
    logging_gate_guard& operator=(const logging_gate_guard&) = delete;
};

void flush_file_sinks_for_fork() noexcept;

NEFORCE_END_INNER__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_LOGGING_LOGGING_GATE_HPP__
