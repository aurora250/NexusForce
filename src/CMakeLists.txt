include(${CMAKE_CURRENT_SOURCE_DIR}/../cmake/NexusForceCompilerOptions.cmake)

# coroutine context switch: hand-written assembly on every target.
# Windows uses MASM / armasm64 under MSVC and GNU-syntax assembly under clang-cl.
set(NEXUSFORCE_CORO_ASM_SOURCES "")
if(WIN32)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        enable_language(ASM)
        if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64)$")
            set(NEXUSFORCE_CORO_ASM_SOURCES
                    ${CMAKE_CURRENT_SOURCE_DIR}/core/async/coroutine/fiber/asm/context_x86_64_win64.s)
        elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$")
            set(NEXUSFORCE_CORO_ASM_SOURCES
                    ${CMAKE_CURRENT_SOURCE_DIR}/core/async/coroutine/fiber/asm/context_aarch64_win64.s)
        endif()
    elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64)$")
        enable_language(ASM_MASM)
        set(NEXUSFORCE_CORO_ASM_SOURCES
                ${CMAKE_CURRENT_SOURCE_DIR}/core/async/coroutine/fiber/asm/context_x86_64_msvc.asm)
        set_source_files_properties(${NEXUSFORCE_CORO_ASM_SOURCES} PROPERTIES LANGUAGE ASM_MASM)
    elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$")
        enable_language(ASM_MARMASM)
        set(NEXUSFORCE_CORO_ASM_SOURCES
                ${CMAKE_CURRENT_SOURCE_DIR}/core/async/coroutine/fiber/asm/context_aarch64_msvc.asm)
        set_source_files_properties(${NEXUSFORCE_CORO_ASM_SOURCES} PROPERTIES LANGUAGE ASM_MARMASM)
    endif()
else()
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64)$")
        enable_language(ASM)
        set(NEXUSFORCE_CORO_ASM_SOURCES
                ${CMAKE_CURRENT_SOURCE_DIR}/core/async/coroutine/fiber/asm/context_x86_64_sysv.S)
    elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$")
        enable_language(ASM)
        set(NEXUSFORCE_CORO_ASM_SOURCES
                ${CMAKE_CURRENT_SOURCE_DIR}/core/async/coroutine/fiber/asm/context_aarch64_aapcs64.S)
    elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(riscv64)")
        enable_language(ASM)
        set(NEXUSFORCE_CORO_ASM_SOURCES
                ${CMAKE_CURRENT_SOURCE_DIR}/core/async/coroutine/fiber/asm/context_riscv64_lp64d.S)
    elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(loongarch64)")
        enable_language(ASM)
        set(NEXUSFORCE_CORO_ASM_SOURCES
                ${CMAKE_CURRENT_SOURCE_DIR}/core/async/coroutine/fiber/asm/context_loongarch64_lp64d.S)
    endif()
endif()

# collect source files
set(CPP_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/compress/lz4_compress.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/compress/zlib_compress.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/compress/zstd_compress.cpp

        ${CMAKE_CURRENT_SOURCE_DIR}/core/async/coroutine/async_scope.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/async/coroutine/fiber/frame.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/async/coroutine/fiber/context.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/async/coroutine/fiber/stack.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/async/coroutine/cancellation.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/async/coroutine/frame_alloc.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/async/coroutine/task.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/async/execution/executor.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/async/execution/heap_timer.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/async/execution/reactor.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/async/execution/runtime.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/async/execution/serial_executor.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/async/execution/thread_pool.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/async/execution/timer_scheduler.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/async/io/registered_buffer.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/async/io/stream.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/io/io_error.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/encoding/base32.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/encoding/base64.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/encoding/percent.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/crypto/asn1.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/crypto/bigint.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/crypto/curve25519.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/crypto/digest.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/crypto/ecc.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/crypto/ed448.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/crypto/key.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/crypto/pem.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/crypto/rsa.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/crypto/signature.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/crypto/x509.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/crypto/x509_store.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/crypto/crl.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/crypto/ocsp.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/encrypt/aes128.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/encrypt/aes256.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/encrypt/aes_gcm.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/encrypt/chacha20_poly1305.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/exception/crash_dump.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/exception/crash_dump_elf.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/exception/debug.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/exception/error_category.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/exception/error_code.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/exception/exception.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/exception/exception_ptr.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/exception/terminate.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/file/env/env_builder.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/file/env/env_parser.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/file/env/env_value.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/file/file.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/file/file_async.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/file/file_diff.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/file/file_info.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/file/file_locker.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/file/file_mapper.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/file/file_watcher.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/file/filesystem.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/file/ini/ini_builder.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/file/ini/ini_parser.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/file/ini/ini_value.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/file/json/json_builder.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/file/json/json_parser.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/file/json/json_value.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/file/md/markdown_builder.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/file/md/markdown_parser.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/file/md/markdown_value.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/file/mermaid/mermaid.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/file/path.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/file/path_tree.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/file/rotating_file.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/file/temp_file.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/file/toml/toml_builder.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/file/toml/toml_parser.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/file/toml/toml_value.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/file/yaml/yaml_builder.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/file/yaml/yaml_parser.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/file/yaml/yaml_value.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/hash/blake2.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/hash/blake3.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/hash/city_hash.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/hash/hmac.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/hash/md5.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/hash/murmur.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/hash/sha1.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/hash/sha256.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/hash/sha384.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/hash/sha512.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/hash/shake256.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/hash/wyhash.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/hash/xxhash.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/kdf/bcrypt.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/kdf/hkdf.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/memory/memory_pool.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/numeric/random/engine.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/numeric/random/lcg.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/numeric/random/mt.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/numeric/random/pcg.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/numeric/random/secret.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/reflect/registry.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/serialize/binary_serializer.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/serialize/json_serializer.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/string/codepoint.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/string/regex.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/string/string.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/string/to_numerics.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/string/to_string.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/string/width.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/sync/condition_variable.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/sync/futex.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/sync/mutex.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/sync/named_mutex.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/sync/notification.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/sync/semaphore.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/sync/waitable_event.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/system/cmdline.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/system/console.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/system/daemon.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/system/dynamic_library.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/system/environment.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/system/hardware.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/system/io_queue.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/system/pipe.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/system/process.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/system/process_watcher.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/system/pseudo_terminal.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/system/registry_key.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/system/share_memory.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/system/signal.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/system/stacktrace.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/system/stacktrace_dwarf.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/system/sysinfo.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/thread/lazy_thread.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/thread/this_thread.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/thread/thread.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/thread/thread_exit_notifier.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/thread/thread_exit_register.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/time/clocks.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/time/datetime.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/time/hardware_counter.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/time/tsc.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/typeinfo/check_type.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/utility/any.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/utility/hexadecimal.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/utility/uuid.cpp

        ${CMAKE_CURRENT_SOURCE_DIR}/db/database_pool.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/db/db_config.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/db/mysql/mysql_connect.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/db/mysql/mysql_prepared_result.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/db/mysql/mysql_prepared_statement.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/db/mysql/mysql_result.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/db/pgsql/pgsql_connect.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/db/pgsql/pgsql_prepared_statement.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/db/pgsql/pgsql_result.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/db/redis/redis_connect.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/db/redis/redis_result.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/db/sql_builder.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/db/sqlite/sqlite_connect.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/db/sqlite/sqlite_prepared_statement.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/db/sqlite/sqlite_result.cpp

        ${CMAKE_CURRENT_SOURCE_DIR}/logging/file_sink.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/logging/log_sink.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/logging/logger.cpp

        ${CMAKE_CURRENT_SOURCE_DIR}/network/dns/dns_cache.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/dns/dns_message.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/dns/dns_resolver.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/dns/dns_server_pool.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/dns/dns_system_config.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/dns/dns_update.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/dns/dns_zone_transfer.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/dns/dnssec.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/ftp/ftp_client.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/ftp/ftp_data_channel.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/ftp/ftp_list_parser.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/ftp/ftp_protocol.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/ftp/ftp_server.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/ftp/ftp_session.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/ftp/ftp_socket.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/filter/csrf_filter.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/filter/health_check.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/filter/http_filter.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/filter/http_security.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/filter/oidc_filter.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/filter/rate_limiter.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/filter/redis_cache.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/filter/redis_rate_limiter.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/filter/request_validator.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/grpc/grpc.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/http2/http2_client.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/http2/http2_connection.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/http2/http2_protocol.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/http3/http3_client.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/http3/http3_protocol.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/http3/http3_server.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/http3/http3_transport.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/http3/qpack.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/http3/quic_connection.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/http3/quic_crypto.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/http3/quic_packet_protection.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/http3/quic_protocol.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/http3/quic_recovery.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/http3/quic_tls13.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/http3/quic_udp_transport.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/http_auth.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/http_cache.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/http_client.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/http_client_message.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/http_client_pool.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/http_compress.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/http_constants.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/http_metrics.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/http_range.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/http_router.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/http_server.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/http_server_message.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/http_session.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/multipart_parser.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/proxy/load_balancer.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/proxy/reverse_proxy.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/proxy/websocket_proxy.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/session_store.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/session_store_redis.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/websocket/websocket.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/websocket/websocket_client.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/http/websocket/websocket_deflate.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/icmp/icmp_message.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/icmp/icmp_ping.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/icmp/icmp_socket.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/icmp/icmp_traceroute.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/ip_socket.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/smtp/smtp_socket.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/smtp/smtp_client.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/smtp/smtp_session.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/smtp/smtp_server.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/smtp/smtp_security.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/smtp/smtp_queue.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/smtp/smtp_relay.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/smtp/smtp_mime.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/smtp/smtp_transport_policy.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/socket_base.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/ssl/sni_manager.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/ssl/ssl_acceptor.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/ssl/tls_connection.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/ssl/tls_crypto.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/ssl/dtls_record.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/ssl/dtls_connection.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/ssl/dtls13_record.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/ssl/dtls13_connection.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/ssl/ssl_context.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/ssl/ssl_exception.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/ssl/ssl_session_cache.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/ssl/ssl_socket.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/ssl/ssl_stream.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/ssl/tls/tls_session.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/ssl/tls/tls_types.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/tcp/tcp_acceptor.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/tcp/tcp_client.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/tcp/tcp_server.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/tcp/tcp_socket.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/udp_socket.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/util/arp.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/util/ip_address.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/util/mac_address.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/util/mail_address.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/util/network_exception.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/util/ports.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/network/util/url.cpp

        ${CMAKE_CURRENT_SOURCE_DIR}/plugin/plugin_manager.cpp

        ${CMAKE_CURRENT_SOURCE_DIR}/tui/application.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/chart/canvas_chart.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/chart/chart.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/component/animation.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/component/approve_prompt.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/component/collapsible.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/component/component.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/component/composer.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/component/containers.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/component/dropdown.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/component/hoverable.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/component/log_view.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/component/menu.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/component/modal.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/component/motion.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/component/output_block.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/component/radiobox.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/component/renderer.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/component/resizable_split.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/component/scroll_view.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/component/select_list.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/component/slider.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/component/status_indicator.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/component/streaming_text.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/component/text_area.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/component/text_input.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/component/toggle.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/component/tool_card.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/component/tool_runner.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/component/virtual_list.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/component/window.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/dom/canvas.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/dom/code_block.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/dom/diff.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/dom/element.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/dom/gauge.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/dom/graph.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/dom/highlight.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/dom/latex.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/dom/layout.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/dom/markdown.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/dom/paragraph.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/dom/scroll_indicator.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/dom/spinner.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/dom/style.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/dom/table.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/dom/text_layout.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/dom/theme.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/dom/theme_palettes.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/event_dispatcher.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/focus_manager.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/headless.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/image.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/input.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/input_parser.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/keymap.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/reconciler.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/recorder.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/renderer.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/screen.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/selection.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tui/terminal_protocol.cpp
)

# clang-cl 19 在 jump-threading 遍上对 TCP 客户端的协程 resume 崩溃
if(WIN32 AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/network/tcp/tcp_client.cpp
            PROPERTIES COMPILE_OPTIONS "$<$<CONFIG:Debug>:/Od>$<$<NOT:$<CONFIG:Debug>>:/O1>")
endif()

# Clang 19 的 SVE 目标会错误编译 bigint/rsa 定长常数时间循环，这两个文件固定使用 ARMv8.2 基线；
# GCC 同目标同样保守处理。
if(NOT APPLE AND
        ((CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "GNU") OR
         CMAKE_CXX_COMPILER_ID STREQUAL "GNU") AND
        CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$" AND
        NEXUSFORCE_SIMD_LEVEL MATCHES "^SVE")
    set_source_files_properties(
            ${CMAKE_CURRENT_SOURCE_DIR}/core/crypto/bigint.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/core/crypto/rsa.cpp
            PROPERTIES COMPILE_OPTIONS "-march=armv8.2-a")
endif()

# 按模块拆分源文件
set(NEXUSFORCE_MODULES core logging db compress network plugin tui)

set(NEXUSFORCE_SHARED_OBJECT_TARGETS "")
set(NEXUSFORCE_STATIC_OBJECT_TARGETS "")
set(NEXUSFORCE_SHARED_OBJECTS "")
set(NEXUSFORCE_STATIC_OBJECTS "")
set(NEXUSFORCE_COMPONENT_TARGETS "")
set(_nf_partitioned_count 0)

foreach(_module IN LISTS NEXUSFORCE_MODULES)
    set(_module_sources "")
    foreach(_source IN LISTS CPP_SOURCES)
        if(_source MATCHES "/${_module}/")
            list(APPEND _module_sources "${_source}")
        endif()
    endforeach()
    if(NOT _module_sources)
        message(FATAL_ERROR "NexusForce: no sources found for module '${_module}'")
    endif()
    list(LENGTH _module_sources _module_count)
    math(EXPR _nf_partitioned_count "${_nf_partitioned_count} + ${_module_count}")

    string(SUBSTRING "${_module}" 0 1 _first)
    string(TOUPPER "${_first}" _first)
    string(SUBSTRING "${_module}" 1 -1 _rest)
    set(_name "${_first}${_rest}")

    add_library(NexusForce${_name}SharedObjects OBJECT ${_module_sources})
    add_library(NexusForce${_name}StaticObjects OBJECT ${_module_sources})
    set_target_properties(NexusForce${_name}SharedObjects PROPERTIES FOLDER "src/shared")
    set_target_properties(NexusForce${_name}StaticObjects PROPERTIES FOLDER "src/static")

    if(_module STREQUAL "tui" AND CMAKE_SYSTEM_PROCESSOR MATCHES "riscv64" AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        # GCC 14 的 RVV vsetvl 遍在 chart.cpp 上触发 ICE，TUI 无向量热点，直接关闭向量代码生成
        include(CheckCXXCompilerFlag)
        check_cxx_compiler_flag("-mno-vector" _nexusforce_has_mno_vector)
        if(_nexusforce_has_mno_vector)
            target_compile_options(NexusForce${_name}SharedObjects PRIVATE -mno-vector)
            target_compile_options(NexusForce${_name}StaticObjects PRIVATE -mno-vector)
        endif()
    endif()

    list(APPEND NEXUSFORCE_SHARED_OBJECT_TARGETS NexusForce${_name}SharedObjects)
    list(APPEND NEXUSFORCE_STATIC_OBJECT_TARGETS NexusForce${_name}StaticObjects)
    list(APPEND NEXUSFORCE_SHARED_OBJECTS $<TARGET_OBJECTS:NexusForce${_name}SharedObjects>)
    list(APPEND NEXUSFORCE_STATIC_OBJECTS $<TARGET_OBJECTS:NexusForce${_name}StaticObjects>)

    add_library(NexusForce${_name} STATIC $<TARGET_OBJECTS:NexusForce${_name}StaticObjects>)
    if(_module STREQUAL "network")
        set(_component net)
    else()
        set(_component "${_module}")
    endif()
    add_library(NexusForce::${_component} ALIAS NexusForce${_name})
    set_target_properties(NexusForce${_name} PROPERTIES EXPORT_NAME ${_component})
    list(APPEND NEXUSFORCE_COMPONENT_TARGETS NexusForce${_name})
endforeach()

list(LENGTH CPP_SOURCES _nf_total_count)
if(NOT _nf_partitioned_count EQUAL _nf_total_count)
    message(FATAL_ERROR "NexusForce: ${_nf_total_count} sources but only ${_nf_partitioned_count} assigned to modules")
endif()

if(NEXUSFORCE_CORO_ASM_SOURCES)
    foreach(_lib IN ITEMS NexusForceCoreSharedObjects NexusForceCoreStaticObjects)
        target_sources(${_lib} PRIVATE ${NEXUSFORCE_CORO_ASM_SOURCES})
    endforeach()
endif()

# link relay between modules
target_link_libraries(NexusForceLogging PUBLIC NexusForceCore)
target_link_libraries(NexusForceDb PUBLIC NexusForceCore)
target_link_libraries(NexusForceCompress PUBLIC NexusForceCore)
target_link_libraries(NexusForceNetwork PUBLIC NexusForceCore NexusForceLogging NexusForceDb NexusForceCompress)
target_link_libraries(NexusForcePlugin PUBLIC NexusForceCore)
target_link_libraries(NexusForceTui PUBLIC NexusForceCore)

# simple share / static library
add_library(NexusForce SHARED ${NEXUSFORCE_SHARED_OBJECTS})
add_library(NexusForce::NexusForce ALIAS NexusForce)

add_library(NexusForceStatic STATIC ${NEXUSFORCE_STATIC_OBJECTS})
add_library(NexusForce::NexusForceStatic ALIAS NexusForceStatic)

set(NEXUSFORCE_COMPILE_TARGETS ${NEXUSFORCE_SHARED_OBJECT_TARGETS} ${NEXUSFORCE_STATIC_OBJECT_TARGETS})
set(NEXUSFORCE_MONOLITHIC_TARGETS NexusForce NexusForceStatic)
set(NEXUSFORCE_LINK_TARGETS ${NEXUSFORCE_MONOLITHIC_TARGETS} ${NEXUSFORCE_COMPONENT_TARGETS})
set(NEXUSFORCE_LIB_TARGETS ${NEXUSFORCE_COMPILE_TARGETS} ${NEXUSFORCE_LINK_TARGETS})

set(_nf_static_def_targets ${NEXUSFORCE_STATIC_OBJECT_TARGETS} ${NEXUSFORCE_COMPONENT_TARGETS})
foreach(_lib IN LISTS _nf_static_def_targets)
    target_compile_definitions(${_lib} PUBLIC NEFORCE_STATIC)
endforeach()
target_compile_definitions(NexusForceStatic PUBLIC NEFORCE_STATIC)

if(WIN32)
    foreach(_lib IN LISTS NEXUSFORCE_SHARED_OBJECT_TARGETS)
        target_compile_definitions(${_lib} PRIVATE NEFORCE_DLLEXPORTS)
    endforeach()
endif()


if(WIN32 OR UNIX)
    set_target_properties(${NEXUSFORCE_SHARED_OBJECT_TARGETS} PROPERTIES POSITION_INDEPENDENT_CODE ON)
endif()

# include helper functions
include(${CMAKE_CURRENT_SOURCE_DIR}/../cmake/NexusForceHelperFunctions.cmake)

nexusforce_define_both(PUBLIC
        $<$<CONFIG:Debug>:NEFORCE_STATE_DEBUG>
        NEXUSFORCE_VERSION_MAJOR=${NEXUSFORCE_VERSION_MAJOR}
        NEXUSFORCE_VERSION_MINOR=${NEXUSFORCE_VERSION_MINOR}
        NEXUSFORCE_VERSION_PATCH=${NEXUSFORCE_VERSION_PATCH}
        NEXUSFORCE_VERSION="${NEXUSFORCE_VERSION}"
)

if(NEXUSFORCE_USING_INTEL_TSX)
    nexusforce_define_both(PUBLIC NEFORCE_USING_INTEL_TSX)
endif()

if(NEXUSFORCE_USING_AES_NI)
    nexusforce_define_both(PUBLIC NEFORCE_USING_AES_NI)
endif()

if(NEXUSFORCE_USING_PCLMUL)
    nexusforce_define_both(PUBLIC NEFORCE_USING_PCLMUL)
endif()

if(NEXUSFORCE_USING_VAES)
    nexusforce_define_both(PUBLIC NEFORCE_USING_VAES)
endif()

if(NEXUSFORCE_USING_SQLCIPHER)
    nexusforce_define_both(PUBLIC NEFORCE_USING_SQLCIPHER)
endif()


# compile settings
if(WIN32 OR UNIX)
    set_target_properties(${NEXUSFORCE_LIB_TARGETS} PROPERTIES
            CXX_STANDARD ${CMAKE_CXX_STANDARD}
            CXX_STANDARD_REQUIRED ON
            CXX_EXTENSIONS OFF
    )
    set_target_properties(${NEXUSFORCE_LINK_TARGETS} PROPERTIES LINKER_LANGUAGE CXX)
    set_target_properties(NexusForce PROPERTIES
            VERSION ${NEXUSFORCE_VERSION}
            SOVERSION ${NEXUSFORCE_VERSION_MAJOR}
    )
endif()

set_target_properties(${NEXUSFORCE_LINK_TARGETS} PROPERTIES DEBUG_POSTFIX "d")
set_target_properties(NexusForce PROPERTIES FOLDER "src/shared")
set_target_properties(NexusForceStatic PROPERTIES FOLDER "src/static")
set_target_properties(${NEXUSFORCE_COMPONENT_TARGETS} PROPERTIES FOLDER "src/static/components")


# index header files
foreach(_lib IN LISTS NEXUSFORCE_LIB_TARGETS)
    target_include_directories(${_lib}
            PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
            PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}
    )
endforeach()


# compile options
foreach(_lib IN LISTS NEXUSFORCE_LIB_TARGETS)
    nexusforce_compiler_options(${_lib})
endforeach()

# Release 时对库目标启用 LTO
include(CheckIPOSupported)
check_ipo_supported(RESULT _nexusforce_ipo_supported OUTPUT _nexusforce_ipo_output LANGUAGES CXX)
if(_nexusforce_ipo_supported)
    foreach(_lib IN LISTS NEXUSFORCE_LIB_TARGETS)
        set_property(TARGET ${_lib} PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
    endforeach()

    # 静态库内的 LTO 目标文件要求链接它的消费者同样启用 LTO
    if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
        set(_nexusforce_ipo_link_option "$<$<CONFIG:Release>:/LTCG>")
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        set(_nexusforce_ipo_link_option "$<$<CONFIG:Release>:-flto=thin>")
    elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 10)
        set(_nexusforce_ipo_link_option "$<$<CONFIG:Release>:-flto=auto>")
    else()
        set(_nexusforce_ipo_link_option "$<$<CONFIG:Release>:-flto>")
    endif()
    foreach(_lib IN LISTS NEXUSFORCE_COMPONENT_TARGETS)
        target_link_options(${_lib} INTERFACE ${_nexusforce_ipo_link_option})
    endforeach()
    target_link_options(NexusForceStatic INTERFACE ${_nexusforce_ipo_link_option})
    message(STATUS "NexusForce: Release LTO enabled for library targets")
else()
    message(STATUS "NexusForce: IPO/LTO is not supported by this toolchain, skipped")
endif()

if(MSVC)
    foreach(_lib IN LISTS NEXUSFORCE_LINK_TARGETS)
        target_compile_options(${_lib} INTERFACE /utf-8)
    endforeach()
endif()


# link system libraries
include(${CMAKE_CURRENT_SOURCE_DIR}/../cmake/NexusForceSystemLibraries.cmake)


# thirdparty relay
include(${CMAKE_CURRENT_SOURCE_DIR}/../cmake/NexusForceThirdParty.cmake)


if(NEXUSFORCE_ENABLE_LOCALE)
    foreach(_lib IN ITEMS NexusForceCoreSharedObjects NexusForceCoreStaticObjects)
        target_sources(${_lib} PRIVATE
                ${CMAKE_CURRENT_SOURCE_DIR}/core/locale/locale.cpp
                ${CMAKE_CURRENT_SOURCE_DIR}/core/locale/locale_data.cpp
                ${CMAKE_CURRENT_SOURCE_DIR}/core/locale/locale_fallback.cpp
                ${CMAKE_CURRENT_SOURCE_DIR}/core/locale/locale_tables.cpp
        )
    endforeach()
    nexusforce_define_both(PUBLIC NEFORCE_SUPPORT_LOCALE)
else()
    message(STATUS "locale component disabled - its sources and the ICU probe are skipped")
endif()

message(STATUS "")


# global allocator override
# note: explicitly link NexusForceMemoryPoolOverrideStatic if you need to be unified across the whole process
if(NEXUSFORCE_MEMORY_POOL_GLOBAL_OVERRIDE)
    add_library(NexusForceMemoryPoolOverride OBJECT ${CMAKE_CURRENT_SOURCE_DIR}/core/memory/new.cpp)
    target_link_libraries(NexusForceMemoryPoolOverride PUBLIC NexusForce::NexusForce)
    target_compile_definitions(NexusForceMemoryPoolOverride PRIVATE NEFORCE_USING_MEMORY_POOL_OVERRIDE)
    set_target_properties(NexusForceMemoryPoolOverride PROPERTIES FOLDER "src/static/override")
    nexusforce_compiler_options(NexusForceMemoryPoolOverride)

    add_library(NexusForceMemoryPoolOverrideStatic STATIC $<TARGET_OBJECTS:NexusForceMemoryPoolOverride>)
    target_link_libraries(NexusForceMemoryPoolOverrideStatic PUBLIC NexusForce::NexusForce)
    target_compile_definitions(NexusForceMemoryPoolOverrideStatic INTERFACE NEFORCE_USING_MEMORY_POOL_OVERRIDE)

    set_target_properties(NexusForceMemoryPoolOverrideStatic PROPERTIES
            FOLDER "src/static/override"
            DEBUG_POSTFIX "d")
endif()


# install libraries
install(TARGETS NexusForce NexusForceStatic ${NEXUSFORCE_COMPONENT_TARGETS}
        EXPORT NexusForceTargets

        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}

        INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)

if(NEXUSFORCE_MEMORY_POOL_GLOBAL_OVERRIDE)
    install(TARGETS NexusForceMemoryPoolOverrideStatic
            EXPORT NexusForceTargets
            ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    )
endif()
