add_executable(NexusForceUnitTests
        main.cpp
        test_algorithm.cpp
        test_associative_container.cpp
        test_async.cpp
        test_async_compose.cpp
        test_async_completion.cpp
        test_async_adapters.cpp
        test_complex_config.cpp
        test_fiber.cpp
        test_compress.cpp
        test_crash_dump.cpp
        test_crypto_aes_gcm.cpp
        test_crypto_asn1.cpp
        test_crypto_bigint.cpp
        test_crypto_curve25519.cpp
        test_crypto_ecc.cpp
        test_crypto_key.cpp
        test_crypto_rsa.cpp
        test_crypto_sha384.cpp
        test_crypto_x509.cpp
        test_crypto_x509_store.cpp
        test_db.cpp
        test_dns.cpp
        test_dns_cache.cpp
        test_dns_edns.cpp
        test_dns_message.cpp
        test_dns_recursive.cpp
        test_dns_resolver_features.cpp
        test_dns_server_pool.cpp
        test_dns_system_config.cpp
        test_dns_update.cpp
        test_dns_zone_transfer.cpp
        test_dnssec.cpp
        test_encoding.cpp
        test_encrypt.cpp
        test_exception.cpp
        test_ftp.cpp
        test_file.cpp
        test_format.cpp
        test_functional.cpp
        test_hash.cpp
        test_http.cpp
        test_http_core_standards.cpp
        test_http2_standards.cpp
        test_http2_client_standards.cpp
        test_http2_push_priority.cpp
        test_quic_protocol_standards.cpp
        test_quic_connection_standards.cpp
        test_quic_crypto_standards.cpp
        test_quic_tls13_standards.cpp
        test_quic_packet_protection.cpp
        test_quic_recovery_standards.cpp
        test_quic_udp_handshake.cpp
        test_quic_udp_http3.cpp
        test_qpack_standards.cpp
        test_http3_standards.cpp
        test_http3_client_server.cpp
        test_grpc_p1_standards.cpp
        test_http_sse_streaming.cpp
        test_websocket_standards.cpp
        test_websocket_client_standards.cpp
        test_http_proxy_standards.cpp
        test_http_routing_standards.cpp
        test_iterator.cpp
        test_kdf.cpp
        test_icmp.cpp
        test_logging.cpp
        test_md.cpp
        test_memory.cpp
        test_byte_io.cpp
        test_memory_pool.cpp
        test_network.cpp
        test_smtp_security.cpp
        test_smtp_queue.cpp
        test_smtp_mime.cpp
        test_smtp_transport_policy.cpp
        test_network_ssl_tcp.cpp
        test_network_util.cpp
        test_nexusrsvp.cpp
        test_numeric.cpp
        test_plugin.cpp
        test_query.cpp
        test_random.cpp
        test_ranges.cpp
        test_regex.cpp
        test_reflect.cpp
        test_rotating_file.cpp
        test_simd.cpp
        test_sequence_container.cpp
        test_serialize.cpp
        test_simple_config.cpp
        test_string.cpp
        test_string_utils.cpp
        test_system.cpp
        test_time.cpp
        test_tui.cpp
        test_tui_motion.cpp
        test_tui_chart.cpp
        test_tui_component.cpp
        test_tui_diff.cpp
        test_tui_dom.cpp
        test_tui_highlight.cpp
        test_tui_image.cpp
        test_tui_terminal_protocol.cpp
        test_tui_input.cpp
        test_mermaid.cpp
        test_tui_latex.cpp
        test_tui_markdown.cpp
        test_tui_snapshot.cpp
        test_tui_theme.cpp
        test_tui_widgets.cpp
        test_tui_width.cpp
        test_utf.cpp
        test_util_container.cpp
        test_utility.cpp
)

target_link_libraries(NexusForceUnitTests PRIVATE NexusForce::NexusForce)

find_package(OpenSSL REQUIRED)
target_link_libraries(NexusForceUnitTests PRIVATE OpenSSL::SSL)
if(NEXUSFORCE_ENABLE_ZLIB)
    find_package(ZLIB REQUIRED)
    target_link_libraries(NexusForceUnitTests PRIVATE ZLIB::ZLIB)
endif()

if(MSVC)
    target_compile_options(NexusForceUnitTests PRIVATE /bigobj)
else()
    target_compile_options(NexusForceUnitTests PRIVATE -Wno-deprecated-declarations)
endif()
nexusforce_compiler_options(NexusForceUnitTests)
target_link_libraries(NexusForceUnitTests PRIVATE GTest::gtest)

# Real loadable plugin used to exercise plugin_manager end to end: the module
# exports the create_plugin / destroy_plugin entry points the manager resolves
# via dynamic_library. Its path is handed to the test as a compile definition.
add_library(NexusForceTestPlugin MODULE plugin_test_module.cpp)
target_link_libraries(NexusForceTestPlugin PRIVATE NexusForce::NexusForce)
nexusforce_compiler_options(NexusForceTestPlugin)
set_target_properties(NexusForceTestPlugin PROPERTIES
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib/$<CONFIG>/plugins"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<CONFIG>/plugins"
        PREFIX ""
        FOLDER "tests"
)
add_dependencies(NexusForceUnitTests NexusForceTestPlugin)
target_compile_definitions(NexusForceUnitTests PRIVATE NEFORCE_TEST_PLUGIN_PATH="$<TARGET_FILE:NexusForceTestPlugin>")

get_filename_component(NEFORCE_REGEX_CONFORMANCE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/../resource/regex_cases.txt" ABSOLUTE)
target_compile_definitions(NexusForceUnitTests PRIVATE NEFORCE_REGEX_CONFORMANCE_FILE="${NEFORCE_REGEX_CONFORMANCE_PATH}")


# Golden snapshots for the TUI module:
# compared by test_tui_snapshot.cpp and regenerated by running the suite with NEFORCE_UPDATE_SNAPSHOTS=1.
target_compile_definitions(NexusForceUnitTests PRIVATE
        NEFORCE_SNAPSHOT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/snapshots")

enable_testing()
add_test(NAME NexusForceUnitTests COMMAND NexusForceUnitTests)

add_executable(NexusForceStaticLinkTest
        main.cpp
        test_static_link.cpp
)
target_link_libraries(NexusForceStaticLinkTest PRIVATE NexusForce::NexusForceStatic GTest::gtest)
nexusforce_compiler_options(NexusForceStaticLinkTest)
add_test(NAME NexusForceStaticLinkTest COMMAND NexusForceStaticLinkTest)
set_target_properties(NexusForceStaticLinkTest PROPERTIES FOLDER "tests")

add_executable(NexusForceComponentLinkTest
        main.cpp
        test_component_link.cpp
)
target_link_libraries(NexusForceComponentLinkTest PRIVATE NexusForce::core NexusForce::logging NexusForce::net GTest::gtest)
nexusforce_compiler_options(NexusForceComponentLinkTest)
add_test(NAME NexusForceComponentLinkTest COMMAND NexusForceComponentLinkTest)
set_target_properties(NexusForceComponentLinkTest PROPERTIES FOLDER "tests")

nexusforce_reflect_scan(
    TARGET NexusForceUnitTests
    HEADERS ${CMAKE_CURRENT_SOURCE_DIR}/nexusrsvp_test_data
)
set_target_properties(NexusForceUnitTests PROPERTIES FOLDER "tests")
