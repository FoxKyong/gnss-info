/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "satellite_output.h"

namespace model {

SatelliteOutputPolicy::Action SatelliteOutputPolicy::step(const Input& in) {
    if (!in.allowed) {
        return Action::None;
    }
    if (state_ == State::Requested) {
        if (in.gsv_since_request) {
            state_ = State::Enabled;
            attempts_ = 0;
            return Action::Enabled;
        }
        if (in.now_ms - last_request_ms_ < kWaitMs) {
            return Action::None;
        }
        if (attempts_ >= kAttempts) {
            state_ = State::NoResponse;
            return Action::GaveUp;
        }
    }
    if (state_ == State::NoResponse || !in.sentences_missing || total_ >= kMaxPerRun) {
        return Action::None;
    }
    return Action::Send;
}

void SatelliteOutputPolicy::sent(uint64_t now_ms) {
    ++attempts_;
    ++total_;
    last_request_ms_ = now_ms;
    state_ = State::Requested;
}

}  // namespace model
