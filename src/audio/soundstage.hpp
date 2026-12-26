// SPDX-License-Identifier: MIT
#pragma once
#include "sim/world.hpp"
#include "synth.hpp"

namespace audio {

// Turns what happens in the arena into sound. `locals` has a bit for every ship flown here.
class Soundstage {
public:
    explicit Soundstage(int rate) : synth(rate) {}
    void tick(const sim::World& w, unsigned locals); // once per simulation step
    void idle();                                     // in menus and while paused
    Synth synth;

private:
    float heat_ = 0, tick_wait_ = 0, warn_wait_ = 0, alarm_wait_ = 0;
};

} // namespace audio
