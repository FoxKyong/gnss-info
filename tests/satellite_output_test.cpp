// SPDX-License-Identifier: GPL-3.0-or-later
// SatelliteOutputPolicy: when GNSS Info writes $PCAS03 to the receiver.

#include "satellite_output.h"

#include <cstdio>

namespace {

int checks = 0;
int failures = 0;

#define CHECK(cond)                                                                \
    do {                                                                           \
        ++checks;                                                                  \
        if (!(cond)) {                                                             \
            ++failures;                                                            \
            std::fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #cond); \
        }                                                                          \
    } while (0)

using Policy = model::SatelliteOutputPolicy;
using Action = Policy::Action;
using State = Policy::State;

Policy::Input missing(uint64_t now, bool gsv = false) {
    return {now, true, true, gsv};
}

// Step and, like the view model, send when told to.
Action run(Policy& p, const Policy::Input& in) {
    const Action a = p.step(in);
    if (a == Action::Send) {
        p.sent(in.now_ms);
    }
    return a;
}

void test_not_allowed() {
    // Replay or auto_satellite_output=no: never sends, whatever is missing.
    Policy p;
    for (uint64_t t = 0; t < 60000; t += 1000) {
        CHECK(p.step({t, false, true, false}) == Action::None);
    }
    CHECK(p.total_sent() == 0 && p.state() == State::Idle);
}

void test_nothing_missing() {
    Policy p;
    CHECK(p.step({1000, true, false, false}) == Action::None);
    CHECK(p.total_sent() == 0);
}

void test_enabled_after_first_attempt() {
    Policy p;
    CHECK(run(p, missing(10000)) == Action::Send);
    CHECK(p.state() == State::Requested && p.attempts() == 1);
    CHECK(run(p, missing(11000)) == Action::None);  // waiting, no second send
    CHECK(run(p, missing(12000, true)) == Action::Enabled);
    CHECK(p.state() == State::Enabled && p.total_sent() == 1);
    CHECK(run(p, {13000, true, false, false}) == Action::None);
}

void test_gives_up_after_two_attempts() {
    Policy p;
    CHECK(run(p, missing(0)) == Action::Send);
    CHECK(run(p, missing(Policy::kWaitMs - 1)) == Action::None);
    CHECK(run(p, missing(Policy::kWaitMs)) == Action::Send);
    CHECK(p.attempts() == 2);
    CHECK(run(p, missing(2 * Policy::kWaitMs)) == Action::GaveUp);
    CHECK(p.state() == State::NoResponse);
    for (uint64_t t = 3 * Policy::kWaitMs; t < 600000; t += 1000) {
        CHECK(p.step(missing(t)) == Action::None);  // final for this run
    }
    CHECK(p.total_sent() == 2);
}

void test_new_round_when_switched_off_again() {
    // Another app switches GSV off again: a new round, bounded per run.
    Policy p;
    uint64_t t = 0;
    int rounds = 0;
    for (; rounds < 10; ++rounds) {
        if (run(p, missing(t)) != Action::Send) {
            break;
        }
        CHECK(run(p, missing(t + 500, true)) == Action::Enabled);
        t += 60000;
    }
    CHECK(rounds == Policy::kMaxPerRun);
    CHECK(p.total_sent() == Policy::kMaxPerRun);
    CHECK(p.state() == State::Enabled);
    CHECK(p.attempts() == 0);
}

void test_send_refused_by_source() {
    // The source refused (e.g. replay): sent() not called, state unchanged.
    Policy p;
    CHECK(p.step(missing(0)) == Action::Send);
    CHECK(p.state() == State::Idle && p.total_sent() == 0);
}

}  // namespace

int main() {
    test_not_allowed();
    test_nothing_missing();
    test_enabled_after_first_attempt();
    test_gives_up_after_two_attempts();
    test_new_round_when_switched_off_again();
    test_send_refused_by_source();
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
