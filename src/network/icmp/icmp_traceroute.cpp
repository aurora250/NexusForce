#include <NeForce/network/icmp/icmp_traceroute.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_ICMP__

namespace {
    NEFORCE_NODISCARD traceroute_report make_report(const ip_address& destination, vector<traceroute_hop> hops) {
        traceroute_report report;
        report.destination = destination;
        if (!hops.empty()) {
            report.reached = hops.back().reached;
            report.error = hops.back().error;
        }
        report.hops = move(hops);
        return report;
    }
} // namespace


icmp_traceroute::icmp_traceroute(icmp_socket& socket) noexcept :
socket_(&socket) {}

traceroute_report icmp_traceroute::run(const ip_address& destination, const traceroute_options& options) {
    return make_report(destination, socket_->traceroute(destination, options));
}

#ifdef NEFORCE_STANDARD_20
task<result<traceroute_report>> icmp_traceroute::async_run(ip_address destination, traceroute_options options,
                                                           cancellation_slot slot) {
    auto outcome = co_await socket_->async_traceroute(destination, move(options), slot);
    if (!outcome) {
        co_return unexpected(outcome.error());
    }
    co_return make_report(destination, move(*outcome));
}
#endif

NEFORCE_END_ICMP__
NEFORCE_END_NAMESPACE__
