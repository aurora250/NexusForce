#include <NeForce/tui/component/animation.hpp>
NEFORCE_BEGIN_NAMESPACE__
NEFORCE_BEGIN_TUI__

animator::animator(float* value, const float to, const milliseconds dur, easing::function easing_fn,
                   const milliseconds delay) :
value_(value),
from_(value_ != nullptr ? *value_ : 0.0F),
to_(to),
duration_(dur),
delay_(delay),
easing_fn_(move(easing_fn)) {}

bool animator::on_animation(const milliseconds delta) {
    if (done_) {
        return false;
    }
    if (value_ == nullptr) {
        done_ = true;
        return false;
    }

    if (!started_) {
        delay_ -= delta;
        if (delay_.count() > 0) {
            return true;
        }
        started_ = true;
    }

    elapsed_ += delta;
    if (elapsed_ >= duration_) {
        *value_ = to_;
        done_ = true;
        return false;
    }

    const float t = static_cast<float>(elapsed_.count()) / static_cast<float>(duration_.count());
    const float eased_t = easing_fn_(t < 0.0F ? 0.0F : (t > 1.0F ? 1.0F : t));
    *value_ = from_ + (to_ - from_) * eased_t;
    return true;
}

void animator::reset(const float to, const milliseconds dur) {
    from_ = (value_ != nullptr) ? *value_ : from_;
    to_ = to;
    duration_ = dur;
    elapsed_ = milliseconds{0};
    done_ = false;
    started_ = false;
}

NEFORCE_END_TUI__
NEFORCE_END_NAMESPACE__
