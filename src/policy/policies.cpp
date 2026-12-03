// src/policy/policies.cpp — the four concrete policies. Spec §5.2.

#include "policy/policies.h"

#include <string>
#include <utility>

// ---- AllowlistPolicy --------------------------------------------------------

AllowlistPolicy::AllowlistPolicy(const std::vector<std::string>& programs)
    : programs_(programs.begin(), programs.end()) {}

Decision AllowlistPolicy::evaluate(const CommandRequest& req) {
    if (programs_.count(req.program) > 0) {
        return Decision::allow("'" + req.program + "' is on the allowlist", name());
    }
    return Decision::deny("'" + req.program + "' is not on the allowlist", name());
}

// ---- ArgumentPatternPolicy --------------------------------------------------

ArgumentPatternPolicy::ArgumentPatternPolicy(std::vector<std::string> patterns)
    : patterns_(std::move(patterns)) {}

Decision ArgumentPatternPolicy::evaluate(const CommandRequest& req) {
    const std::string line = req.command_line();
    for (const std::string& p : patterns_) {
        if (p.empty()) continue;                       // every string contains ""
        if (line.find(p) != std::string::npos) {
            return Decision::deny("command contains forbidden pattern \"" + p + "\"", name());
        }
    }
    return Decision::allow("no forbidden pattern found", name());
}

// ---- ConfirmPolicy ----------------------------------------------------------

ConfirmPolicy::ConfirmPolicy(const std::vector<std::string>& programs)
    : programs_(programs.begin(), programs.end()) {}

Decision ConfirmPolicy::evaluate(const CommandRequest& req) {
    if (programs_.count(req.program) > 0) {
        return Decision::ask("'" + req.program + "' needs your confirmation", name());
    }
    return Decision::allow("'" + req.program + "' does not need confirmation", name());
}

// ---- RateLimitPolicy --------------------------------------------------------

RateLimitPolicy::RateLimitPolicy(std::size_t max_commands, double window_seconds, const Clock& clock)
    : max_(max_commands), window_(window_seconds), clock_(clock) {}

Decision RateLimitPolicy::evaluate(const CommandRequest& /*req*/) {
    const double now = clock_.now_seconds();

    // Timestamps are pushed in time order, so the oldest is at the front.
    // A timestamp s is still inside the window while now - s < window_.
    while (!times_.empty() && now - times_.front() >= window_) {
        times_.pop();
    }

    if (times_.size() >= max_) {                       // also covers max_ == 0
        return Decision::deny("rate limit: " + std::to_string(max_) + " commands per " +
                                  std::to_string(window_) + " s",
                              name());
    }

    times_.push(now);                                  // only allowed requests are recorded
    return Decision::allow("within the rate limit", name());
}

std::size_t RateLimitPolicy::tracked() const noexcept { return times_.size(); }
