/**
 * @example smtp_mail.cpp
 * @brief SMTP 邮件发送示例
 *
 * 演示 smtp_client 的核心功能：
 * - 连接到 SMTP 服务器
 * - TLS 加密（STARTTLS / 隐式 TLS）
 * - 用户认证（PLAIN / LOGIN）
 * - 发送 TEXT/HTML 邮件
 * - 抄送/密送支持
 * - 自定义邮件头
 */

#include <NeForce/core/file/file.hpp>
#include <NeForce/core/system/console.hpp>
#include <NeForce/network/smtp/smtp_client.hpp>
#include <NeForce/network/ssl/ssl_context.hpp>

using namespace neforce;
using namespace neforce::dns;
using namespace neforce::smtp;

int main() {
    println("=== SMTP Client Example ===\n");

    // 读取QQ邮箱授权码
    path auth_path = path::current_executable_path() / "../../../../tests/resource/authcode";
    file auth_file(auth_path.lexically_normal());
    println(auth_file.file_path());
    string auth_code = auth_file.read();
    printfln("Authorization code loaded ({} chars)", auth_code.size());

    // QQ邮箱SMTP配置
    const string smtp_host = "smtp.qq.com";
    const ports smtp_port(587u);
    const string smtp_user = "1737900250@qq.com";
    const string smtp_from = "1737900250@qq.com";
    const string smtp_to = "1737900250@qq.com"; // 发给自己

    try {
        smtp_client smtp;
        reactor ctx;
        dns_resolver resolver{dns_resolver::config{}, ctx, true};

        // 连接到SMTP服务器（使用STARTTLS）
        printfln("Connecting to {}:{}...", smtp_host, static_cast<uint16_t>(smtp_port));
        ssl_context ssl(ssl_method::tls_client);
        smtp.connect(smtp_host, smtp_port, "nexusforce.local", tls_mode::starttls, &resolver, &ssl,
                     smtp_host);
        println("TLS active: " + to_string(smtp.is_tls_active()));

        // 认证
        println("Authenticating...");
        smtp.authenticate(smtp_user, auth_code, auth_method::login);

        // 构建邮件
        smtp_message msg;
        msg.from = smtp_from;
        msg.to = {smtp_to};
        msg.subject = "Hello from NexusForce SMTP Client";
        msg.body = "<h1>Hello!</h1>"
                   "<p>This email was sent using <b>NexusForce</b> SMTP client.</p>"
                   "<p>Features demonstrated:</p>"
                   "<ul>"
                   "<li>STARTTLS encryption</li>"
                   "<li>LOGIN authentication</li>"
                   "<li>HTML email format</li>"
                   "</ul>";
        msg.is_html = true;

        // 发送
        println("Sending email...");
        smtp.send(msg);
        println("Email sent successfully!");

        smtp.disconnect();
    } catch (const ssl_exception& e) {
        eprintfln("SSL error: {} ({})", e.what(), e.code().value());
        return 1;
    } catch (const smtp_exception& e) {
        eprintfln("SMTP error: {} ({})", e.what(), e.code().value());
        return 1;
    } catch (const exception& e) {
        eprintfln("error: {}", e.what());
        return 1;
    }

    return 0;
}
