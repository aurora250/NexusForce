#include <NeForce/core/io/io_error.hpp>
NEFORCE_BEGIN_NAMESPACE__

namespace {
    class io_error_category final : public error_category {
    public:
        NEFORCE_NODISCARD const char* name() const noexcept override { return "io"; }

        NEFORCE_NODISCARD string message(const int32_t ev) const override {
            switch (static_cast<io_errc>(ev)) {
                case io_errc::end_of_stream:
                    return "end of stream";
                case io_errc::would_block:
                    return "operation would block";
                case io_errc::interrupted:
                    return "operation interrupted";
                case io_errc::timed_out:
                    return "operation timed out";
                case io_errc::canceled:
                    return "operation canceled";
                case io_errc::broken_pipe:
                    return "broken pipe";
                case io_errc::not_open:
                    return "object is not open";
                case io_errc::invalid_argument:
                    return "invalid argument";
                case io_errc::message_too_large:
                    return "message too large";
                case io_errc::no_progress:
                    return "operation made no progress";
                case io_errc::protocol_error:
                    return "protocol error";
                case io_errc::unexpected_eof:
                    return "unexpected end of stream";
                default:
                    return "unknown I/O error";
            }
        }
    };
} // namespace

const error_category& io_category() noexcept {
    static io_error_category category;
    return category;
}

NEFORCE_END_NAMESPACE__
