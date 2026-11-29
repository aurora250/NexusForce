#include "NeForce/core/async/execution/runtime.hpp"
NEFORCE_BEGIN_NAMESPACE__

namespace {
    runtime::options& pending_default_options() {
        static runtime::options options{};
        return options;
    }

    reactor::options make_reactor_options(const runtime::options& opts) {
        reactor::options result{};
        result.kind = opts.backend;
        return result;
    }
} // namespace


runtime::runtime() :
runtime(options{}) {}

runtime::runtime(options opts) :
opts_(move(opts)),
reactor_(make_reactor_options(opts_)),
work_(make_unique<reactor::work>(reactor_)) {
    if (!pool_.start(opts_.worker_threads == 0 ? 4 : opts_.worker_threads)) {
        NEFORCE_THROW_EXCEPTION(value_exception("failed to start runtime worker pool"));
    }
    if (opts_.io_threads > 1) {
        reactor_.run_pool(opts_.io_threads - 1);
    }
}

runtime::~runtime() { stop(); }

any_executor runtime::get_executor() const { return any_executor(executor(const_cast<runtime&>(*this))); }

void runtime::run() { reactor_.run(); }

void runtime::stop() {
    if (stopped_.exchange(true, memory_order_acq_rel)) {
        return;
    }
    reactor_.stop();
    pool_.stop();
    work_.reset();
}

bool runtime::run_for(milliseconds d) {
    const int64_t ms = d.count() < 0 ? 0 : d.count();
    reactor_.schedule_timer(static_cast<uint64_t>(ms), [this] { stop(); });
    run();
    return true;
}

bool runtime::executor::schedule_at(time_point<steady_clock> when, function<void()> handler) const {
    const auto now = steady_clock::now();
    int64_t ms = 0;
    if (when > now) {
        ms = time_cast<milliseconds>(when - now).count();
    }
    auto* owner = owner_;
    owner->reactor_.schedule_timer(static_cast<uint64_t>(ms), [owner, handler = move(handler)]() mutable {
        static_cast<void>(owner->pool_.submit_task(move(handler)));
    });
    return true;
}

void configure_default_runtime(runtime::options opts) { pending_default_options() = opts; }

runtime& default_runtime() {
    static runtime instance(pending_default_options());
    return instance;
}

NEFORCE_END_NAMESPACE__
