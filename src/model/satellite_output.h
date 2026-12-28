/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * When to ask the receiver to output satellite sentences again. Pure logic,
 * no I/O: the caller sends the command and reports what it sees.
 *
 *   Idle --(GSV missing)--> send, Requested
 *   Requested --(GSV seen after the request)--> Enabled
 *   Requested --(no GSV for kWaitMs, attempts left)--> send again
 *   Requested --(no GSV for kWaitMs, no attempts left)--> NoResponse (final)
 *   Enabled --(GSV missing again)--> a new round of attempts
 *
 * At most kMaxPerRun commands per run, so the app never keeps fighting
 * another program that switches the sentences off.
 */

#pragma once

#include <cstdint>

namespace model {

class SatelliteOutputPolicy {
public:
    enum class State { Idle, Requested, Enabled, NoResponse };
    enum class Action { None, Send, Enabled, GaveUp };

    static constexpr int kAttempts = 2;
    static constexpr uint64_t kWaitMs = 4000;
    static constexpr int kMaxPerRun = 6;

    struct Input {
        uint64_t now_ms{0};
        bool allowed{true};             // config on, live receiver (not a replay)
        bool sentences_missing{false};  // data arrives but no GSV
        bool gsv_since_request{false};  // a GSV arrived after last_request_ms()
    };

    // Decide what to do now. After Action::Send the caller sends the command
    // and calls sent() if it went out.
    Action step(const Input& in);
    void sent(uint64_t now_ms);

    State state() const { return state_; }
    int attempts() const { return attempts_; }
    int total_sent() const { return total_; }
    uint64_t last_request_ms() const { return last_request_ms_; }

private:
    State state_{State::Idle};
    int attempts_{0};  // in the current round
    int total_{0};
    uint64_t last_request_ms_{0};
};

}  // namespace model
