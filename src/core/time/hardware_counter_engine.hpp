#ifndef NEFORCE_SRC_CORE_TIME_COUNTER_ENGINE_HPP__
#define NEFORCE_SRC_CORE_TIME_COUNTER_ENGINE_HPP__
#include <NeForce/core/atomic/atomic.hpp>
#include <NeForce/core/numeric/numeric_traits.hpp>
#include <NeForce/core/sync/call_once.hpp>
#include <NeForce/core/thread/this_thread.hpp>
#include <NeForce/core/time/clocks.hpp>
#include <NeForce/core/time/duration.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_INNER__

namespace counter_detail {
    constexpr uint64_t ns_per_second = 1'000'000'000ULL;
    constexpr uint32_t sample_sleep_milliseconds = 10;
    constexpr int64_t min_sample_nanoseconds = 5'000'000;
    constexpr size_t sample_count = 5;
    constexpr size_t min_valid_samples = 3;
    constexpr uint64_t min_ticks_per_second = 100'000ULL;
    constexpr uint64_t max_ticks_per_second = 10'000'000'000ULL;

    inline bool make_sample_rate(const uint64_t ticks_start, const uint64_t ticks_end,
                                 const int64_t elapsed_nanoseconds, uint64_t& rate) noexcept {
        if (elapsed_nanoseconds < min_sample_nanoseconds) {
            return false;
        }
        if (ticks_end <= ticks_start) {
            return false;
        }
        const uint64_t ticks = ticks_end - ticks_start;
        if (ticks > numeric_traits<uint64_t>::max() / ns_per_second) {
            return false;
        }
        const uint64_t candidate = ticks * ns_per_second / static_cast<uint64_t>(elapsed_nanoseconds);
        if (candidate < min_ticks_per_second || candidate > max_ticks_per_second) {
            return false;
        }
        rate = candidate;
        return true;
    }

    inline bool summarize_samples(uint64_t* samples, const size_t count, uint64_t& rate) noexcept {
        if (count < min_valid_samples) {
            return false;
        }
        for (size_t index = 1; index < count; ++index) {
            const uint64_t value = samples[index];
            size_t position = index;
            while (position > 0 && samples[position - 1] > value) {
                samples[position] = samples[position - 1];
                --position;
            }
            samples[position] = value;
        }

        const uint64_t median = samples[count / 2];
        size_t consistent = 0;
        for (size_t index = 0; index < count; ++index) {
            const uint64_t difference = samples[index] > median ? samples[index] - median : median - samples[index];
            if (difference <= median / 100) {
                ++consistent;
            }
        }
        if (consistent < min_valid_samples) {
            return false;
        }
        rate = median;
        return true;
    }

    inline nanoseconds to_nanoseconds(const uint64_t ticks, const uint64_t ticks_per_second) noexcept {
        if (ticks_per_second == 0) {
            return nanoseconds(0);
        }

        constexpr auto max_nanoseconds = static_cast<uint64_t>(numeric_traits<int64_t>::max());
        const uint64_t seconds = ticks / ticks_per_second;
        if (seconds > max_nanoseconds / ns_per_second) {
            return nanoseconds(numeric_traits<int64_t>::max());
        }

        // Calibration bounds ticks_per_second, so remainder * ns_per_second cannot overflow uint64_t.
        const uint64_t remainder = ticks % ticks_per_second;
        const uint64_t total_nanoseconds = seconds * ns_per_second + (remainder * ns_per_second) / ticks_per_second;
        if (total_nanoseconds > max_nanoseconds) {
            return nanoseconds(numeric_traits<int64_t>::max());
        }
        return nanoseconds(static_cast<int64_t>(total_nanoseconds));
    }
} // namespace counter_detail


class counter_engine {
public:
    using detect_type = bool (*)() NEFORCE_NOEXCEPT17;
    using read_type = uint64_t (*)() NEFORCE_NOEXCEPT17;

    bool initialize(detect_type detect, read_type read) noexcept {
        call_once(init_flag_, [this, detect, read]() noexcept {
            uint64_t rate = 0;
            if (detect != nullptr && read != nullptr && detect() && calibrate(read, rate)) {
                ticks_per_second_.store(rate, memory_order_relaxed);
                available_.store(true, memory_order_release);
            }
        });
        return available_.load(memory_order_acquire);
    }

    NEFORCE_NODISCARD bool is_available() const noexcept { return available_.load(memory_order_acquire); }

    NEFORCE_NODISCARD uint64_t ticks_per_second() const noexcept {
        return ticks_per_second_.load(memory_order_relaxed);
    }

    NEFORCE_NODISCARD nanoseconds to_nanoseconds(const uint64_t ticks) const noexcept {
        return counter_detail::to_nanoseconds(ticks, ticks_per_second_.load(memory_order_relaxed));
    }

private:
    bool calibrate(read_type read, uint64_t& rate) noexcept {
        uint64_t samples[counter_detail::sample_count] = {};
        size_t valid = 0;
        for (size_t index = 0; index < counter_detail::sample_count; ++index) {
            const auto steady_start = steady_clock::now();
            const uint64_t ticks_start = read();
            this_thread::sleep_for_ms(counter_detail::sample_sleep_milliseconds);
            const auto steady_end = steady_clock::now();
            const uint64_t ticks_end = read();

            uint64_t sample = 0;
            const int64_t elapsed = (steady_end - steady_start).count();
            if (counter_detail::make_sample_rate(ticks_start, ticks_end, elapsed, sample)) {
                samples[valid++] = sample;
            }
        }
        return counter_detail::summarize_samples(samples, valid, rate);
    }

    once_flag init_flag_;
    atomic<bool> available_{false};
    atomic<uint64_t> ticks_per_second_{0};
};

NEFORCE_END_INNER__
NEFORCE_END_NAMESPACE__
#endif // NEFORCE_SRC_CORE_TIME_COUNTER_ENGINE_HPP__
