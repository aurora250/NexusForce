/**
 * @example ftp_server.cpp
 * @brief FTP 服务端示例
 *
 * 演示 ftp_server 与 ftp_session 的基本用法：
 * - 监听 IPv4 通配地址
 * - 虚拟根目录
 * - 匿名登录与 demo/demo 认证
 * - 单连接同步命令循环
 *
 * 运行后可用仓库的 ftp_client 示例或 curl 连接。
 */

#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/core/file/path.hpp>
#include <NeForce/core/system/console.hpp>
#include <NeForce/core/system/environment.hpp>
#include <NeForce/network/ftp/ftp_server.hpp>
using namespace neforce;
using namespace neforce::ftp;

int main() {
    const string port_text = environment::get("FTP_PORT");
    const uint16_t port_value = port_text.empty() ? static_cast<uint16_t>(2121)
                                                  : static_cast<uint16_t>(uinteger32::parse(port_text.view()).value());
    const ports port{port_value};

    const string root_text = environment::get("FTP_ROOT");
    const path root = root_text.empty() ? filesystem::temp_directory() / path{"nexusforce_ftp_root"} : path{root_text};
    if (!filesystem::create_directories(root) && !root.is_directory()) {
        printfln("Cannot create FTP root: {}", root.to_string());
        return 1;
    }

    ftp_session::config config;
    config.root = root;
    config.hostname = "nexusforce-ftp";
    config.allow_anonymous = true;
    config.enable_utf8 = true;
    config.max_file_size = 64_MB;

    ftp_server server;
    server.set_session_config(config);
    server.set_authenticator([](const string_view username, const string_view password, string& reason) {
        if (username == "demo" && password == "demo") {
            return true;
        }
        reason = "Use anonymous login or demo/demo";
        return false;
    });
    server.listen(ip_address::any(port));

    printfln("FTP server listening on port {} with root {}", port.value(), root.to_string());
    println("Anonymous login enabled; demo/demo also accepted. Press Ctrl+C to stop.");

    while (true) {
        try {
            auto session = server.accept();
            session.run();
            // NOLINTNEXTLINE(bugprone-empty-catch)
        } catch (const exception& e) {
            printfln("Session error: {}", e.what());
        }
    }
}
