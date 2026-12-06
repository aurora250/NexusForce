#include <NeForce/network/icmp/icmp_ping.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_ICMP__

namespace {
    void accumulate(ping_statistics& statistics, const ping_result& result) {
        ++statistics.sent;
        if (result.success) {
            ++statistics.received;
        } else if (result.status != icmp_status::timeout) {
            ++statistics.errors;
        }
    }

    void finalize(ping_statistics& statistics, const vector<ping_result>& replies) {
        statistics.loss_percent = statistics.sent == 0
                                          ? 0.0
                                          : 100.0 * static_cast<double>(statistics.sent - statistics.received) /
                                                    static_cast<double>(statistics.sent);
        bool first = true;
        double sum = 0.0;
        for (const auto& reply: replies) {
            if (!reply.success) {
                continue;
            }
            const auto value = static_cast<double>(reply.rtt.count());
            if (first) {
                statistics.min_rtt = reply.rtt;
                statistics.max_rtt = reply.rtt;
                first = false;
            } else {
                if (reply.rtt < statistics.min_rtt) {
                    statistics.min_rtt = reply.rtt;
                }
                if (reply.rtt > statistics.max_rtt) {
                    statistics.max_rtt = reply.rtt;
                }
            }
            sum += value;
        }
        if (statistics.received == 0) {
            statistics.avg_rtt = milliseconds(0);
            statistics.stddev_rtt = 0.0;
            return;
        }
        const double average = sum / static_cast<double>(statistics.received);
        statistics.avg_rtt = milliseconds(static_cast<int64_t>(average));
        double variance = 0.0;
        for (const auto& reply: replies) {
            if (reply.success) {
                const double difference = static_cast<double>(reply.rtt.count()) - average;
                variance += difference * difference;
            }
        }
        statistics.stddev_rtt = square_root(variance / static_cast<double>(statistics.received));
    }
} // namespace


icmp_ping::icmp_ping(icmp_socket& socket) noexcept :
socket_(&socket) {}

ping_result icmp_ping::ping(const ip_address& destination, const ping_options& options) {
    return socket_->ping(destination, options);
}

ping_report icmp_ping::run(const ip_address& destination, const ping_options& options) {
    if (options.count == 0) {
        NEFORCE_THROW_EXCEPTION(value_exception("Ping count must be greater than zero"));
    }
    ping_report report;
    report.destination = destination;
    report.replies.reserve(options.count);
    for (size_t index = 0; index < options.count; ++index) {
        const auto& current = options;
        report.replies.push_back(socket_->ping(destination, current));
        accumulate(report.statistics, report.replies.back());
        if (index + 1 < options.count && options.interval > milliseconds(0)) {
            this_thread::sleep_for(options.interval);
        }
    }
    finalize(report.statistics, report.replies);
    return report;
}

#ifdef NEFORCE_STANDARD_20
task<result<ping_report>> icmp_ping::async_run(ip_address destination, ping_options options, cancellation_slot slot) {
    if (options.count == 0) {
        co_return unexpected(make_error_code(errc::invalid_argument));
    }
    ping_report report;
    report.destination = destination;
    report.replies.reserve(options.count);
    for (size_t index = 0; index < options.count; ++index) {
        if (slot.is_cancelled()) {
            co_return unexpected(make_error_code(errc::operation_canceled));
        }
        auto current = options;
        const auto outcome = co_await socket_->async_ping(destination, move(current), slot);
        if (!outcome) {
            if (outcome.error() == errc::operation_canceled) {
                co_return unexpected(outcome.error());
            }
            co_return unexpected(outcome.error());
        }
        report.replies.push_back(*outcome);
        accumulate(report.statistics, report.replies.back());
        if (index + 1 < options.count && options.interval > milliseconds(0)) {
            co_await sleep_for(options.interval);
        }
    }
    finalize(report.statistics, report.replies);
    co_return report;
}
#endif

NEFORCE_END_ICMP__
NEFORCE_END_NAMESPACE__
