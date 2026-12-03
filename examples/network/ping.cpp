/**
 * @example ping.cpp
 * @brief ICMP Ping/Traceroute 示例
 *
 * 演示 ICMP 组件：
 * - ICMP Echo Ping 与统计
 * - 网络路径追踪（Traceroute）
 * - RTT、TTL、丢包率
 *
 * @note Linux 需要 root/CAP_NET_RAW，Windows 需要管理员权限
 */

#include <NeForce/core/system/console.hpp>
#include <NeForce/network/icmp/icmp_ping.hpp>
#include <NeForce/network/icmp/icmp_traceroute.hpp>
#include <NeForce/network/util/ip_address.hpp>

using namespace neforce;
using namespace neforce::icmp;

int main() {
    const string target = "8.8.8.8";
    auto dest = ip_address::parse(target);
    if (!dest) {
        printfln("Failed to parse address: {}", target);
        return 1;
    }

    icmp_socket sock;
    try {
        sock.open();
    } catch (const exception& e) {
        printfln("Failed to open ICMP socket: {}", e.what());
        return 1;
    }

    icmp_ping ping(sock);
    ping_options ping_config;
    ping_config.count = 4;
    ping_config.timeout = milliseconds(2000);
    ping_config.payload_size = 32;
    const auto report = ping.run(*dest, ping_config);

    printfln("=== Ping {} ===", target);
    for (size_t index = 0; index < report.replies.size(); ++index) {
        const auto& result = report.replies[index];
        if (result.success) {
            printfln("{} bytes from {}: icmp_seq={} ttl={} time={}ms", result.reply_size, result.responder.to_string(),
                     index + 1, result.reply_ttl, result.rtt.count());
        } else if (result.error.has_value()) {
            printfln("icmp_seq={} error: {} (type={} code={})", index + 1, result.error->message,
                     static_cast<int>(result.error->type), result.error->code);
        } else {
            printfln("Request timeout for icmp_seq={}", index + 1);
        }
    }
    printfln("--- {} ping statistics ---", target);
    printfln("{} transmitted, {} received, {:.1f}% loss, min/avg/max = {}/{}/{} ms", report.statistics.sent,
             report.statistics.received, report.statistics.loss_percent, report.statistics.min_rtt.count(),
             report.statistics.avg_rtt.count(), report.statistics.max_rtt.count());

    printfln("=== Traceroute to {} ===", target);
    icmp_traceroute tracer(sock);
    traceroute_options trace_config;
    trace_config.max_hops = 8;
    trace_config.probes_per_hop = 2;
    trace_config.probe_timeout = milliseconds(1000);
    const auto trace = tracer.run(*dest, trace_config);
    for (size_t index = 0; index < trace.hops.size(); ++index) {
        const auto& hop = trace.hops[index];
        printf("{}  ", index + 1);
        if (!hop.address.is_valid()) {
            println("* * *");
        } else {
            printf("{}  ", hop.address.to_string());
            for (const auto& rtt: hop.rtt) {
                if (rtt < milliseconds(0)) {
                    print("*  ");
                } else {
                    printf("{}ms  ", rtt.count());
                }
            }
            if (hop.error.has_value()) {
                printf("[{}]", hop.error->message);
            } else if (hop.reached) {
                print("(reached)");
            }
            println("");
        }
    }

    printfln("Traceroute reached: {}", trace.reached);
    return 0;
}
