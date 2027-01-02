# AArch64 Windows fiber switching (TIB stack bounds, .pdata) is not implemented yet:
# building these tests there only produces a crash, so keep them off that platform.
set(NEXUSFORCE_FIBER_TEST_SOURCES
        core/async/coroutine/fiber/test_context.cpp
        core/async/coroutine/fiber/test_fiber_frame.cpp
        core/async/coroutine/fiber/test_stack.cpp
        core/async/coroutine/fiber/test_task.cpp
)
if(WIN32 AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(ARM64|arm64|aarch64|AARCH64)$")
    set(NEXUSFORCE_FIBER_TEST_SOURCES)
endif()

# MSVC 19.4x for ARM64 ICEs in the backend (C1001) while compiling the scalar SIMD
# comparison test at /O2; /O1 is enough to keep the test and dodges the compiler bug.
if(WIN32 AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(ARM64|arm64|aarch64|AARCH64)$" AND
        CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    set_source_files_properties(core/simd/test_types.cpp
            PROPERTIES COMPILE_OPTIONS "$<$<NOT:$<CONFIG:Debug>>:/O1>")
endif()

add_executable(NexusForceUnitTests
        main.cpp
        compress/test_lz4_compress.cpp
        compress/test_zlib_compress.cpp
        compress/test_zstd_compress.cpp
        core/algorithm/test_algorithm.cpp
        core/algorithm/test_compare.cpp
        core/algorithm/test_heap.cpp
        core/algorithm/test_iterator.cpp
        core/algorithm/test_leonardo_heap.cpp
        core/algorithm/test_merge.cpp
        core/algorithm/test_numeric.cpp
        core/algorithm/test_parallel.cpp
        core/algorithm/test_partition.cpp
        core/algorithm/test_permutation.cpp
        core/algorithm/test_remove.cpp
        core/algorithm/test_search.cpp
        core/algorithm/test_set.cpp
        core/algorithm/test_shift.cpp
        core/algorithm/test_shuffle.cpp
        core/algorithm/test_sort.cpp
        core/algorithm/test_type_erase.cpp
        ${NEXUSFORCE_FIBER_TEST_SOURCES}
        core/async/coroutine/fiber/test_await.cpp
        core/async/coroutine/fiber/test_config.cpp
        core/async/coroutine/fiber/test_frame.cpp
        core/async/coroutine/fiber/test_result_slot.cpp
        core/async/coroutine/test_async_scope.cpp
        core/async/coroutine/test_callback_awaiter.cpp
        core/async/coroutine/test_cancellation.cpp
        core/async/coroutine/test_channel.cpp
        core/async/coroutine/test_compose.cpp
        core/async/coroutine/test_coroutine.cpp
        core/async/coroutine/test_frame_alloc.cpp
        core/async/coroutine/test_generator.cpp
        core/async/coroutine/test_pool.cpp
        core/async/coroutine/test_select.cpp
        core/async/coroutine/test_sync_await.cpp
        core/async/coroutine/test_task.cpp
        core/async/coroutine/test_timer.cpp
        core/async/execution/test_any_executor.cpp
        core/async/execution/test_executor.cpp
        core/async/execution/test_heap_timer.cpp
        core/async/execution/test_reactor.cpp
        core/async/execution/test_runtime.cpp
        core/async/execution/test_serial_executor.cpp
        core/async/execution/test_thread_pool.cpp
        core/async/execution/test_work_guard.cpp
        core/async/future/test_adapters.cpp
        core/async/future/test_async.cpp
        core/async/future/test_future.cpp
        core/async/future/test_packaged_task.cpp
        core/async/future/test_promise.cpp
        core/async/io/test_process.cpp
        core/async/io/test_registered_buffer.cpp
        core/async/io/test_stream.cpp
        core/atomic/test_atomic.cpp
        core/atomic/test_atomic_base.cpp
        core/atomic/test_atomic_futex.cpp
        core/atomic/test_atomic_timed_wait.cpp
        core/atomic/test_atomic_wait.cpp
        core/atomic/test_memory_order.cpp
        core/config/test_c++config.cpp
        core/config/test_msvc_intrinsic.cpp
        core/config/test_version.cpp
        core/container/test_array.cpp
        core/container/test_bitmap.cpp
        core/container/test_bitset.cpp
        core/container/test_bloom_filter.cpp
        core/container/test_buffer_chain.cpp
        core/container/test_deque.cpp
        core/container/test_flat_hashtable.cpp
        core/container/test_flat_unordered_map.cpp
        core/container/test_flat_unordered_multimap.cpp
        core/container/test_flat_unordered_multiset.cpp
        core/container/test_flat_unordered_set.cpp
        core/container/test_hashtable.cpp
        core/container/test_list.cpp
        core/container/test_lock_free_queue.cpp
        core/container/test_lru_cache.cpp
        core/container/test_map.cpp
        core/container/test_multimap.cpp
        core/container/test_multiset.cpp
        core/container/test_priority_queue.cpp
        core/container/test_queue.cpp
        core/container/test_rb_tree.cpp
        core/container/test_set.cpp
        core/container/test_sparse_map.cpp
        core/container/test_sparse_multimap.cpp
        core/container/test_sparse_multiset.cpp
        core/container/test_sparse_set.cpp
        core/container/test_sparse_vector.cpp
        core/container/test_stack.cpp
        core/container/test_ttl_cache.cpp
        core/container/test_unordered_map.cpp
        core/container/test_unordered_multimap.cpp
        core/container/test_unordered_multiset.cpp
        core/container/test_unordered_set.cpp
        core/container/test_vector.cpp
        core/crypto/test_asn1.cpp
        core/crypto/test_ct_arith.cpp
        core/crypto/test_bigint.cpp
        core/crypto/test_bigint_conformance.cpp
        core/crypto/test_curve25519.cpp
        core/crypto/test_digest.cpp
        core/crypto/test_ecc.cpp
        core/crypto/test_ed448.cpp
        core/crypto/test_key.cpp
        core/crypto/test_pem.cpp
        core/crypto/test_rsa.cpp
        core/crypto/test_signature.cpp
        core/crypto/test_x509.cpp
        core/crypto/test_x509_store.cpp
        core/crypto/test_crl.cpp
        core/crypto/test_ocsp.cpp
        core/crypto/test_bigint_differential.cpp
        core/crypto/test_rsa_differential.cpp
        core/crypto/test_ecc_differential.cpp
        core/crypto/test_curve25519_ed448_differential.cpp
        core/crypto/test_asn1_pem_differential.cpp
        core/crypto/test_x509_differential.cpp
        core/crypto/test_x509_store_differential.cpp
        core/crypto/test_key_differential.cpp
        core/crypto/test_acvp_vectors.cpp
        core/crypto/test_cavp_aes.cpp
        core/crypto/test_cavp_sha.cpp
        core/crypto/test_wycheproof.cpp
        core/crypto/test_x509_limbo.cpp
        core/crypto/test_x509_pkits.cpp
        core/encoding/test_base32.cpp
        core/encoding/test_base64.cpp
        core/encoding/test_encoding_differential.cpp
        core/encoding/test_percent.cpp
        core/encrypt/test_aes128.cpp
        core/encrypt/test_aes256.cpp
        core/encrypt/test_aes_gcm.cpp
        core/encrypt/test_encrypt_differential.cpp
        core/encrypt/test_chacha20_poly1305.cpp
        core/exception/test_crash_dump.cpp
        core/exception/test_debug.cpp
        core/exception/test_errc.cpp
        core/exception/test_error_category.cpp
        core/exception/test_error_code.cpp
        core/exception/test_error_condition.cpp
        core/exception/test_exception.cpp
        core/exception/test_exception_ptr.cpp
        core/exception/test_source_location.cpp
        core/exception/test_system_exception.cpp
        core/exception/test_terminate.cpp
        core/file/env/test_env_builder.cpp
        core/file/env/test_env_parser.cpp
        core/file/env/test_env_value.cpp
        core/file/ini/test_ini_builder.cpp
        core/file/ini/test_ini_parser.cpp
        core/file/ini/test_ini_value.cpp
        core/file/json/test_json_builder.cpp
        core/file/json/test_json_parser.cpp
        core/file/json/test_json_value.cpp
        core/file/md/test_markdown_builder.cpp
        core/file/md/test_markdown_parser.cpp
        core/file/md/test_markdown_value.cpp
        core/file/mermaid/test_mermaid.cpp
        core/file/test_file.cpp
        core/file/test_file_async.cpp
        core/file/test_file_constants.cpp
        core/file/test_file_diff.cpp
        core/file/test_file_info.cpp
        core/file/test_file_locker.cpp
        core/file/test_file_mapper.cpp
        core/file/test_file_watcher.cpp
        core/file/test_filesystem.cpp
        core/file/test_path.cpp
        core/file/test_path_tree.cpp
        core/file/test_rotating_file.cpp
        core/file/test_temp_file.cpp
        core/file/toml/test_toml_builder.cpp
        core/file/toml/test_toml_parser.cpp
        core/file/toml/test_toml_value.cpp
        core/file/yaml/test_yaml_builder.cpp
        core/file/yaml/test_yaml_parser.cpp
        core/file/yaml/test_yaml_value.cpp
        core/functional/test_apply.cpp
        core/functional/test_bind.cpp
        core/functional/test_call_wrapper.cpp
        core/functional/test_function.cpp
        core/functional/test_functor.cpp
        core/functional/test_invoke.cpp
        core/functional/test_shared_function.cpp
        core/functional/test_signals.cpp
        core/functional/test_unique_function.cpp
        core/hash/test_blake2.cpp
        core/hash/test_blake3.cpp
        core/hash/test_city_hash.cpp
        core/hash/test_djb2.cpp
        core/hash/test_fnv.cpp
        core/hash/test_hash.cpp
        core/hash/test_md5.cpp
        core/hash/test_murmur.cpp
        core/hash/test_sha1.cpp
        core/hash/test_sha256.cpp
        core/hash/test_sha384.cpp
        core/hash/test_sha512.cpp
        core/hash/test_hash_differential.cpp
        core/hash/test_hmac.cpp
        core/hash/test_shake256.cpp
        core/hash/test_wyhash.cpp
        core/hash/test_xxhash.cpp
        core/interface/test_icharacter.cpp
        core/interface/test_icollector.cpp
        core/interface/test_icommon.cpp
        core/interface/test_iiterator.cpp
        core/interface/test_inumeric.cpp
        core/interface/test_iobject.cpp
        core/interface/test_ipackage.cpp
        core/interface/test_iqueryable.cpp
        core/interface/test_istringify.cpp
        core/io/test_byte_stream.cpp
        core/io/test_io_error.cpp
        core/iterator/ranges/test_chunk_view.cpp
        core/iterator/ranges/test_common_view.cpp
        core/iterator/ranges/test_concat_view.cpp
        core/iterator/ranges/test_core.cpp
        core/iterator/ranges/test_counted_view.cpp
        core/iterator/ranges/test_distinct_view.cpp
        core/iterator/ranges/test_drop_view.cpp
        core/iterator/ranges/test_drop_while_view.cpp
        core/iterator/ranges/test_element_view.cpp
        core/iterator/ranges/test_enumerate_view.cpp
        core/iterator/ranges/test_filter_view.cpp
        core/iterator/ranges/test_group_by_view.cpp
        core/iterator/ranges/test_iota_view.cpp
        core/iterator/ranges/test_join_view.cpp
        core/iterator/ranges/test_order_by_view.cpp
        core/iterator/ranges/test_ref_view.cpp
        core/iterator/ranges/test_repeat_view.cpp
        core/iterator/ranges/test_reverse_view.cpp
        core/iterator/ranges/test_scan_view.cpp
        core/iterator/ranges/test_slice_view.cpp
        core/iterator/ranges/test_sliding_view.cpp
        core/iterator/ranges/test_split_view.cpp
        core/iterator/ranges/test_subrange_view.cpp
        core/iterator/ranges/test_take_view.cpp
        core/iterator/ranges/test_take_while_view.cpp
        core/iterator/ranges/test_transform_view.cpp
        core/iterator/ranges/test_views.cpp
        core/iterator/ranges/test_zip_view.cpp
        core/iterator/test_insert_iterator.cpp
        core/iterator/test_iterator_traits.cpp
        core/iterator/test_move_iterator.cpp
        core/iterator/test_normal_iterator.cpp
        core/iterator/test_query.cpp
        core/iterator/test_ranges.cpp
        core/iterator/test_reverse_iterator.cpp
        core/kdf/test_bcrypt.cpp
        core/kdf/test_hkdf.cpp
        core/kdf/test_kdf_differential.cpp
        core/locale/test_locale.cpp
        core/memory/test_aligned_buffer.cpp
        core/memory/test_allocated_ptr.cpp
        core/memory/test_allocator_traits.cpp
        core/memory/test_bit.cpp
        core/memory/test_bounded_queue.cpp
        core/memory/test_buffer.cpp
        core/memory/test_bump_arena.cpp
        core/memory/test_byte_reader.cpp
        core/memory/test_byte_writer.cpp
        core/memory/test_construct.cpp
        core/memory/test_endian.cpp
        core/memory/test_hazard_ptr.cpp
        core/memory/test_memory.cpp
        core/memory/test_memory_pool.cpp
        core/memory/test_memory_view.cpp
        core/memory/test_new.cpp
        core/memory/test_secure_allocator.cpp
        core/memory/test_shared_ptr.cpp
        core/memory/test_standard_allocator.cpp
        core/memory/test_temporary_buffer.cpp
        core/memory/test_trace_memory.cpp
        core/memory/test_uninitialized.cpp
        core/memory/test_unique_ptr.cpp
        core/memory/test_weak_ptr.cpp
        core/numeric/random/test_bit_generator.cpp
        core/numeric/random/test_distribution.cpp
        core/numeric/random/test_engine.cpp
        core/numeric/random/test_lcg.cpp
        core/numeric/random/test_mt.cpp
        core/numeric/random/test_pcg.cpp
        core/numeric/random/test_secret.cpp
        core/numeric/random/test_xoroshiro.cpp
        core/numeric/test_constants.cpp
        core/numeric/test_int128.cpp
        core/numeric/test_math.cpp
        core/numeric/test_numeric_traits.cpp
        core/numeric/test_numeric_types.cpp
        core/numeric/test_random.cpp
        core/numeric/test_ratio.cpp
        core/numeric/test_static_numeric.cpp
        core/reflect/test_any.cpp
        core/reflect/test_enum.cpp
        core/reflect/test_function.cpp
        core/reflect/test_property.cpp
        core/reflect/test_reflect.cpp
        core/reflect/test_reflect_macros.cpp
        core/reflect/test_registry.cpp
        core/reflect/test_type.cpp
        core/serialize/test_binary_serializer.cpp
        core/serialize/test_json_serializer.cpp
        core/serialize/test_serialize_exception.cpp
        core/serialize/test_serializer_base.cpp
        core/simd/scalar/test_arithmetic.cpp
        core/simd/scalar/test_bitwise.cpp
        core/simd/scalar/test_block.cpp
        core/simd/scalar/test_bytes.cpp
        core/simd/scalar/test_compare.cpp
        core/simd/scalar/test_lane.cpp
        core/simd/scalar/test_memory.cpp
        core/simd/test_arithmetic.cpp
        core/simd/test_bitwise.cpp
        core/simd/test_block.cpp
        core/simd/test_bytes.cpp
        core/simd/test_compare.cpp
        core/simd/test_memory.cpp
        core/simd/test_types.cpp
        core/string/test_basic_string.cpp
        core/string/test_basic_string_view.cpp
        core/string/test_char_traits.cpp
        core/string/test_char_types.cpp
        core/string/test_charset.cpp
        core/string/test_codepoint.cpp
        core/string/test_format.cpp
        core/string/test_regex.cpp
        core/string/test_string.cpp
        core/string/test_string_builder.cpp
        core/string/test_string_view.cpp
        core/string/test_to_numerics.cpp
        core/string/test_to_string.cpp
        core/string/test_utf.cpp
        core/string/test_utf_iterator.cpp
        core/string/test_width.cpp
        core/sync/test_barrier.cpp
        core/sync/test_call_once.cpp
        core/sync/test_condition_variable.cpp
        core/sync/test_futex.cpp
        core/sync/test_latch.cpp
        core/sync/test_mutex.cpp
        core/sync/test_named_mutex.cpp
        core/sync/test_notification.cpp
        core/sync/test_semaphore.cpp
        core/sync/test_shared_mutex.cpp
        core/sync/test_waitable_event.cpp
        core/system/test_cmdline.cpp
        core/system/test_console.cpp
        core/system/test_daemon.cpp
        core/system/test_dynamic_library.cpp
        core/system/test_dynamic_library_import.cpp
        core/system/test_environment.cpp
        core/system/test_io_queue.cpp
        core/system/test_pipe.cpp
        core/system/test_process.cpp
        core/system/test_process_watcher.cpp
        core/system/test_pseudo_terminal.cpp
        core/system/test_registry_key.cpp
        core/system/test_share_memory.cpp
        core/system/test_signal.cpp
        core/system/test_stacktrace.cpp
        core/system/test_sysinfo.cpp
        core/thread/test_lazy_thread.cpp
        core/thread/test_scope_thread.cpp
        core/thread/test_this_thread.cpp
        core/thread/test_thread.cpp
        core/thread/test_thread_exit_notifier.cpp
        core/thread/test_thread_exit_register.cpp
        core/thread/test_thread_tracker.cpp
        core/time/test_clocks.cpp
        core/time/test_datetime.cpp
        core/time/test_duration.cpp
        core/time/test_hardware_counter.cpp
        core/time/test_scoped_timer.cpp
        core/time/test_time_point.cpp
        core/time/test_tsc.cpp
        core/typeinfo/test_check_type.cpp
        core/typeinfo/test_concepts.cpp
        core/typeinfo/test_type_traits.cpp
        core/typeinfo/test_types.cpp
        core/utility/test_any.cpp
        core/utility/test_byte_size.cpp
        core/utility/test_color.cpp
        core/utility/test_compressed_pair.cpp
        core/utility/test_deleter.cpp
        core/utility/test_expected.cpp
        core/utility/test_hexadecimal.cpp
        core/utility/test_integer_sequence.cpp
        core/utility/test_none.cpp
        core/utility/test_optional.cpp
        core/utility/test_packages.cpp
        core/utility/test_pair.cpp
        core/utility/test_reference_wrapper.cpp
        core/utility/test_scope.cpp
        core/utility/test_tuple.cpp
        core/utility/test_uuid.cpp
        core/utility/test_variant.cpp
        db/mysql/test_mysql_connect.cpp
        db/mysql/test_mysql_result.cpp
        db/pgsql/test_pgsql_connect.cpp
        db/pgsql/test_pgsql_result.cpp
        db/redis/test_redis_connect.cpp
        db/redis/test_redis_result.cpp
        db/sqlite/test_sqlite_connect.cpp
        db/test_db_config.cpp
        db/test_db_interface.cpp
        db/test_repository.cpp
        db/test_scope_transaction.cpp
        db/test_sql_builder.cpp
        db/test_sql_mapper.cpp
        logging/test_file_sink.cpp
        logging/test_log_event.cpp
        logging/test_log_formatter.cpp
        logging/test_log_sink.cpp
        logging/test_logger.cpp
        network/dns/test_dns_cache.cpp
        network/dns/test_dns_message.cpp
        network/dns/test_dns_resolver.cpp
        network/dns/test_dns_server_pool.cpp
        network/dns/test_dns_system_config.cpp
        network/dns/test_dns_update.cpp
        network/dns/test_dns_zone_transfer.cpp
        network/dns/test_dnssec.cpp
        network/ftp/test_ftp_async.cpp
        network/ftp/test_ftp_data_channel.cpp
        network/ftp/test_ftp_list_parser.cpp
        network/ftp/test_ftp_protocol.cpp
        network/ftp/test_ftp_session.cpp
        network/ftp/test_ftp_socket.cpp
        network/http/filter/test_csrf_filter.cpp
        network/http/filter/test_health_check.cpp
        network/http/filter/test_http_filter.cpp
        network/http/filter/test_http_security.cpp
        network/http/filter/test_oidc_filter.cpp
        network/http/filter/test_rate_limiter.cpp
        network/http/grpc/test_grpc.cpp
        network/http/http2/test_http2_client.cpp
        network/http/http2/test_http2_connection.cpp
        network/http/http2/test_http2_protocol.cpp
        network/http/http3/test_http3_client.cpp
        network/http/http3/test_http3_protocol.cpp
        network/http/http3/test_qpack.cpp
        network/http/http3/test_quic_tls_vectors.cpp
        network/http/http3/test_quic_connection.cpp
        network/http/http3/test_quic_crypto.cpp
        network/http/http3/test_quic_packet_protection.cpp
        network/http/http3/test_quic_protocol.cpp
        network/http/http3/test_quic_recovery.cpp
        network/http/http3/test_quic_tls13.cpp
        network/http/http3/test_quic_udp_transport.cpp
        network/http/proxy/test_load_balancer.cpp
        network/http/proxy/test_reverse_proxy.cpp
        network/http/proxy/test_websocket_proxy.cpp
        network/http/test_async_filter.cpp
        network/http/test_http3_public_api.cpp
        network/http/test_http_auth.cpp
        network/http/test_http_cache.cpp
        network/http/test_http_client.cpp
        network/http/test_http_client_message.cpp
        network/http/test_http_client_pool.cpp
        network/http/test_http_compress.cpp
        network/http/test_http_metrics.cpp
        network/http/test_http_constants.cpp
        network/http/test_http_range.cpp
        network/http/test_http_router.cpp
        network/http/test_http_server.cpp
        network/http/test_http_server_message.cpp
        network/http/test_http_session.cpp
        network/http/test_multipart_parser.cpp
        network/http/test_session_store.cpp
        network/http/websocket/test_websocket.cpp
        network/http/websocket/test_websocket_client.cpp
        network/http/websocket/test_websocket_deflate.cpp
        network/icmp/test_icmp_message.cpp
        network/icmp/test_icmp_ping.cpp
        network/icmp/test_icmp_socket.cpp
        network/smtp/test_smtp_mime.cpp
        network/smtp/test_smtp_queue.cpp
        network/smtp/test_smtp_relay.cpp
        network/smtp/test_smtp_security.cpp
        network/smtp/test_smtp_socket.cpp
        network/smtp/test_smtp_transport_policy.cpp
        network/ssl/test_sni_manager.cpp
        network/ssl/test_ssl_acceptor.cpp
        network/ssl/test_ssl_context.cpp
        network/ssl/test_ssl_socket.cpp
        network/ssl/test_ssl_stream.cpp
        network/ssl/test_tls_record_layer.cpp
        network/ssl/test_tls_residual.cpp
        network/ssl/test_dtls_record.cpp
        network/ssl/test_dtls13_record.cpp
        network/ssl/test_dtls_handshake.cpp
        network/ssl/test_tls_resumption.cpp
        network/ssl/test_tls_session.cpp
        network/ssl/test_tls_types.cpp
        network/ssl/test_dtls_record_differential.cpp
        network/ssl/test_tls_crypto_differential.cpp
        network/ssl/test_tls_acvp_kdf.cpp
        network/ssl/test_tls_handshake_malformed.cpp
        network/ssl/test_tls_session_differential.cpp
        network/tcp/test_tcp_acceptor.cpp
        network/tcp/test_tcp_client.cpp
        network/tcp/test_tcp_socket.cpp
        network/test_ip_socket.cpp
        network/test_socket_base.cpp
        network/test_udp_socket.cpp
        network/util/test_arp.cpp
        network/util/test_ip_address.cpp
        network/util/test_mac_address.cpp
        network/util/test_mail_address.cpp
        network/util/test_ports.cpp
        network/util/test_url.cpp
        plugin/test_iplugin.cpp
        plugin/test_plugin_entry.cpp
        plugin/test_plugin_manager.cpp
        tui/chart/test_chart.cpp
        tui/component/test_animation.cpp
        tui/component/test_approve_prompt.cpp
        tui/component/test_collapsible.cpp
        tui/component/test_component.cpp
        tui/component/test_composer.cpp
        tui/component/test_dropdown.cpp
        tui/component/test_hoverable.cpp
        tui/component/test_log_view.cpp
        tui/component/test_menu.cpp
        tui/component/test_modal.cpp
        tui/component/test_motion.cpp
        tui/component/test_output_block.cpp
        tui/component/test_radiobox.cpp
        tui/component/test_renderer.cpp
        tui/component/test_resizable_split.cpp
        tui/component/test_scroll_view.cpp
        tui/component/test_select_list.cpp
        tui/component/test_slider.cpp
        tui/component/test_status_indicator.cpp
        tui/component/test_streaming_text.cpp
        tui/component/test_text_area.cpp
        tui/component/test_text_input.cpp
        tui/component/test_toggle.cpp
        tui/component/test_tool_card.cpp
        tui/component/test_tool_runner.cpp
        tui/component/test_virtual_list.cpp
        tui/component/test_window.cpp
        tui/dom/test_code_block.cpp
        tui/dom/test_diff.cpp
        tui/dom/test_element.cpp
        tui/dom/test_gauge.cpp
        tui/dom/test_graph.cpp
        tui/dom/test_highlight.cpp
        tui/dom/test_latex.cpp
        tui/dom/test_layout.cpp
        tui/dom/test_linear_gradient.cpp
        tui/dom/test_markdown.cpp
        tui/dom/test_paragraph.cpp
        tui/dom/test_ref.cpp
        tui/dom/test_scroll_indicator.cpp
        tui/dom/test_spinner.cpp
        tui/dom/test_state.cpp
        tui/dom/test_style.cpp
        tui/dom/test_table.cpp
        tui/dom/test_text_layout.cpp
        tui/dom/test_theme.cpp
        tui/dom/test_theme_role.cpp
        tui/test_application.cpp
        tui/test_event_dispatcher.cpp
        tui/test_events.cpp
        tui/test_focus_manager.cpp
        tui/test_headless.cpp
        tui/test_image.cpp
        tui/test_input_parser.cpp
        tui/test_keymap.cpp
        tui/test_reconciler.cpp
        tui/test_recorder.cpp
        tui/test_renderer.cpp
        tui/test_screen.cpp
        tui/test_selection.cpp
        tui/test_terminal_protocol.cpp
)

target_link_libraries(NexusForceUnitTests PRIVATE NexusForce::NexusForce)
target_include_directories(NexusForceUnitTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_compile_definitions(NexusForceUnitTests PRIVATE NEFORCE_TEST_RESOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../resource")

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

if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_FLAGS MATCHES "--coverage")
    target_link_options(NexusForceUnitTests PRIVATE "-Wl,-u,__gcov_dump")
    target_sources(NexusForceUnitTests PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/coverage_flush.cpp
            ${PROJECT_SOURCE_DIR}/src/core/exception/crash_dump.cpp
            ${PROJECT_SOURCE_DIR}/src/core/exception/crash_dump_elf.cpp
            ${PROJECT_SOURCE_DIR}/src/core/exception/debug.cpp
            ${PROJECT_SOURCE_DIR}/src/core/exception/error_category.cpp
            ${PROJECT_SOURCE_DIR}/src/core/exception/error_code.cpp
            ${PROJECT_SOURCE_DIR}/src/core/exception/exception.cpp
            ${PROJECT_SOURCE_DIR}/src/core/exception/exception_ptr.cpp
            ${PROJECT_SOURCE_DIR}/src/core/exception/terminate.cpp)
endif()

if(NEXUSFORCE_ENABLE_POSTGRESQL)
    find_package(PostgreSQL QUIET)
    if(TARGET PostgreSQL::PostgreSQL)
        target_link_libraries(NexusForceUnitTests PRIVATE PostgreSQL::PostgreSQL)
    endif()
endif()
if(NEXUSFORCE_ENABLE_REDIS)
    find_package(hiredis CONFIG QUIET)
    if(TARGET hiredis::hiredis)
        target_link_libraries(NexusForceUnitTests PRIVATE hiredis::hiredis)
    endif()
endif()

# Real loadable plugin used to exercise plugin_manager end to end: the module
# exports the create_plugin / destroy_plugin entry points the manager resolves
# via dynamic_library. Its path is handed to the test as a compile definition.
add_library(NexusForceTestPlugin MODULE plugin/plugin_test_module.cpp)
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
target_compile_definitions(NexusForceUnitTests PRIVATE NEFORCE_SNAPSHOT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tui/snapshots")

get_filename_component(NEFORCE_VECTOR_ROOT_PATH "${CMAKE_CURRENT_SOURCE_DIR}/../resource/vectors" ABSOLUTE)
target_compile_definitions(NexusForceUnitTests PRIVATE NEFORCE_VECTOR_ROOT="${NEFORCE_VECTOR_ROOT_PATH}")
target_compile_definitions(NexusForceUnitTests PRIVATE NEFORCE_TLS_VECTOR_DIR="${NEFORCE_VECTOR_ROOT_PATH}")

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

target_sources(NexusForceUnitTests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/network/ssl/tls_crypto.cpp
        ${PROJECT_SOURCE_DIR}/src/network/ssl/dtls_connection.cpp
        ${PROJECT_SOURCE_DIR}/src/network/ssl/dtls_record.cpp
        ${PROJECT_SOURCE_DIR}/src/network/ssl/dtls13_record.cpp
        ${PROJECT_SOURCE_DIR}/src/network/ssl/dtls13_connection.cpp)

nexusforce_reflect_scan(
    TARGET NexusForceUnitTests
    HEADERS ${CMAKE_CURRENT_SOURCE_DIR}/core/reflect/nexusrsvp_test_data
)
set_target_properties(NexusForceUnitTests PROPERTIES FOLDER "tests")
