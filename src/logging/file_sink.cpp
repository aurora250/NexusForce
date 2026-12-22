#include <NeForce/core/exception/system_exception.hpp>
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/string/string.hpp>
#include <NeForce/logging/file_sink.hpp>
#include <NeForce/logging/logger.hpp>
#include <ctime>
#include "logging_gate.hpp"
NEFORCE_BEGIN_NAMESPACE__

namespace {
    vector<file_sink*>& live_file_sinks() {
        static auto* sinks = new vector<file_sink*>();
        return *sinks;
    }

    path resolve_log_filename(path filename) {
        if (!filename.is_absolute()) {
            filename = filename.absolute();
        }
        return filename;
    }
} // namespace


rotating_file::options file_sink::make_rotating_options(const byte_size max_file_size, const size_t max_files,
                                                        const bool enable_external_removal_check) {
    rotating_file::options options;
    options.max_bytes = max_file_size.bytes();
    options.max_files = max_files;
    options.naming = rotating_file::naming::dated;
    options.append = true;
    options.append_rotated = true;
    options.async_cleanup = true;
    options.max_files_includes_current = true;
    options.reopen_if_missing = enable_external_removal_check;
    options.date_provider = [this]() { return current_date_; };
    if (enable_date_rotation_) {
        options.rotation_policy = [this](uint64_t, uint64_t) {
            const seconds now_second(::time(nullptr));
            if (now_second == last_date_check_) {
                return false;
            }
            last_date_check_ = now_second;
            const string today = datetime::now().date().to_string();
            if (today == current_date_) {
                return false;
            }
            current_date_ = today;
            return true;
        };
    }
    return options;
}

file_sink::file_sink(path filename, const byte_size max_file_size, const bool enable_date_rotation,
                     const size_t max_files, const bool enable_external_removal_check) :
current_date_(enable_date_rotation ? datetime::now().date().to_string() : string{}),
enable_date_rotation_(enable_date_rotation),
writer_(resolve_log_filename(move(filename)),
        make_rotating_options(max_file_size, max_files, enable_external_removal_check)) {
    inner::logging_gate_guard gate;
    logger_registry::instance();
    live_file_sinks().push_back(this);
}

file_sink::~file_sink() {
    inner::logging_gate_guard gate;
    auto& sinks = live_file_sinks();
    for (size_t i = 0; i < sinks.size(); ++i) {
        if (sinks[i] == this) {
            sinks.erase(sinks.begin() + static_cast<ptrdiff_t>(i));
            break;
        }
    }
}

void file_sink::log(const log_event& event) {
    inner::logging_gate_guard gate;
    lock<mutex> lock(mutex_);
    format_event_into(event, format_buffer_);
    format_buffer_.push_back('\n');
    if (!writer_.write(format_buffer_.view())) {
        NEFORCE_THROW_EXCEPTION(file_exception("Failed to write log file"));
    }

    if (should_auto_flush()) {
        last_flush_ = steady_clock::now();
        if (!writer_.flush()) {
            NEFORCE_THROW_EXCEPTION(file_exception("Failed to flush log file"));
        }
    }
}

void file_sink::flush() {
    inner::logging_gate_guard gate;
    lock<mutex> lock(mutex_);
    if (!writer_.flush()) {
        NEFORCE_THROW_EXCEPTION(file_exception("Failed to flush log file"));
    }
}

NEFORCE_BEGIN_INNER__

void flush_file_sinks_for_fork() noexcept {
    for (auto* sink: live_file_sinks()) {
        try {
            sink->flush();
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (...) {
            // Fork preparation must not throw.
        }
    }
}

NEFORCE_END_INNER__

NEFORCE_END_NAMESPACE__
