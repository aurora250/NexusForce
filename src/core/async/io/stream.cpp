#include <NeForce/core/async/io/stream.hpp>
NEFORCE_BEGIN_NAMESPACE__
#ifdef NEFORCE_STANDARD_20

task<result<size_t>> async_read(stream& s, memory_view<char> buffer, cancellation_slot slot) {
    size_t total = 0;
    while (total < buffer.size()) {
        const auto attempt = s.try_read_some(memory_view<char>(buffer.data() + total, buffer.size() - total));
        if (attempt) {
            if (*attempt == 0) {
                co_return total;
            }
            total += *attempt;
            continue;
        }
        if (attempt.error() != errc::operation_would_block && attempt.error() != errc::operation_not_supported) {
            co_return unexpected(attempt.error());
        }
        const auto read =
                co_await s.async_read_some(memory_view<char>(buffer.data() + total, buffer.size() - total), slot);
        if (!read) {
            co_return unexpected(read.error());
        }
        if (*read == 0) {
            co_return total;
        }
        total += *read;
    }
    co_return total;
}

task<result<size_t>> async_read(stream& s, memory_view<char> buffer) {
    return async_read(s, buffer, cancellation_slot{});
}

task<result<size_t>> async_read(stream& s, mutable_buffers& bufs, cancellation_slot slot) {
    size_t total = 0;
    for (size_t i = 0; i < bufs.size(); ++i) {
        const auto& buffer = bufs[i];
        const auto read = co_await async_read(s, memory_view<char>(buffer.data(), buffer.size()), slot);
        if (!read) {
            co_return unexpected(read.error());
        }
        total += *read;
        if (*read < buffer.size()) {
            co_return total;
        }
    }
    co_return total;
}

task<result<size_t>> async_read(stream& s, mutable_buffers& bufs) { return async_read(s, bufs, cancellation_slot{}); }

task<result<size_t>> async_read(stream& s, dynamic_buffer& buf, const size_t n, cancellation_slot slot) {
    auto region = buf.prepare(n);
    const auto read = co_await async_read(s, region, slot);
    if (!read) {
        co_return unexpected(read.error());
    }
    buf.commit(*read);
    co_return *read;
}

task<result<size_t>> async_read(stream& s, dynamic_buffer& buf, const size_t n) {
    return async_read(s, buf, n, cancellation_slot{});
}

task<result<size_t>> async_write(stream& s, memory_view<const char> buffer, cancellation_slot slot) {
    size_t total = 0;
    while (total < buffer.size()) {
        const auto attempt = s.try_write_some(memory_view<const char>(buffer.data() + total, buffer.size() - total));
        if (attempt) {
            if (*attempt == 0) {
                co_return total;
            }
            total += *attempt;
            continue;
        }
        if (attempt.error() != errc::operation_would_block && attempt.error() != errc::operation_not_supported) {
            co_return unexpected(attempt.error());
        }
        const auto written = co_await s.async_write_some(
                memory_view<const char>(buffer.data() + total, buffer.size() - total), slot);
        if (!written) {
            co_return unexpected(written.error());
        }
        if (*written == 0) {
            co_return total;
        }
        total += *written;
    }
    co_return total;
}

task<result<size_t>> async_write(stream& s, memory_view<const char> buffer) {
    return async_write(s, buffer, cancellation_slot{});
}

task<result<size_t>> async_write(stream& s, const_buffers& bufs, cancellation_slot slot) {
    size_t total = 0;
    for (size_t i = 0; i < bufs.size(); ++i) {
        const auto& buffer = bufs[i];
        const auto written = co_await async_write(s, memory_view<const char>(buffer.data(), buffer.size()), slot);
        if (!written) {
            co_return unexpected(written.error());
        }
        total += *written;
    }
    co_return total;
}

task<result<size_t>> async_write(stream& s, const_buffers& bufs) { return async_write(s, bufs, cancellation_slot{}); }

#endif
NEFORCE_END_NAMESPACE__
