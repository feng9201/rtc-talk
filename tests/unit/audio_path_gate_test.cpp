// Copyright (c) 2026 rtc-rk-win contributors.
/** @file audio_path_gate_test.cpp
 *  @brief Make-before-break audio gating, volume and stale-path rejection.
 */
#include "rtc_client/media/audio_path_gate.h"
#include <limits>
#include "test.h"
int main() {
  return TestMain([] {
    rtc_client::media::AudioPathGate gate;
    const auto old_path = gate.Add(), next_path = gate.Add();
    CHECK(old_path && next_path && *old_path != *next_path);
    CHECK(!gate.Add());
    CHECK(gate.Gain(*old_path) == 0 && gate.Gain(*next_path) == 0);
    CHECK(gate.Select(*old_path));
    CHECK(gate.SetMasterGain(0.4));
    CHECK(gate.Gain(*old_path) == 0.4 && gate.Gain(*next_path) == 0);
    CHECK(!gate.Select(999));
    CHECK(gate.Gain(*old_path) == 0.4);
    CHECK(!gate.SetMasterGain(std::numeric_limits<double>::quiet_NaN()));
    CHECK(!gate.SetMasterGain(std::numeric_limits<double>::infinity()));
    CHECK(!gate.SetMasterGain(-0.1) && !gate.SetMasterGain(1.1));
    CHECK(gate.Gain(*old_path) == 0.4);
    CHECK(gate.Select(*next_path));
    CHECK(gate.Gain(*old_path) == 0 && gate.Gain(*next_path) == 0.4);
    CHECK(gate.Silence(*old_path));
    CHECK(gate.Gain(*next_path) == 0.4);
    CHECK(!gate.Silence(999));
    CHECK(gate.Silence(*next_path));
    CHECK(gate.Gain(*next_path) == 0);
    CHECK(gate.Select(*next_path));
    CHECK(gate.SetMasterGain(0));
    CHECK(gate.Gain(*next_path) == 0);
    CHECK(gate.Remove(*old_path));
    const auto replacement = gate.Add();
    CHECK(replacement && *replacement != *old_path);
    CHECK(!gate.Select(*old_path) && !gate.Remove(*old_path));
    CHECK(gate.SetMasterGain(0.25));
    CHECK(gate.Gain(*replacement) == 0 && gate.Gain(*next_path) == 0.25);
    CHECK(gate.Remove(*next_path));
    CHECK(gate.Gain(*replacement) == 0);
    CHECK(gate.Select(*replacement) && gate.Gain(*replacement) == 0.25);
    CHECK(!gate.Remove(0) && !gate.Select(0));
  });
}
