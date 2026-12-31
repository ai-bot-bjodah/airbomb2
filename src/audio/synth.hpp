// SPDX-License-Identifier: MIT
// Everything you hear is computed here; there are no audio files.
#pragma once
#include "sim/math.hpp"
#include "tracks.hpp"
#include <array>
#include <vector>

namespace audio {

enum class Sfx : uint8_t {
    Shot, Hit, Launch, Blast, BigBlast, Tear, IceBreak, RockBreak, Ram, Flare, Mine, Boost, Ignite, Crush, Inferno,
    PackAmmo, PackRepair, PackSpecial, Seed, Well, Charge, Beam, Throw, Emp, Overheat, LockTick, LockDone, Warning, Fuse, Alarm, Click, Count
};

struct Scene { // continuous sounds, updated by the game every frame
    float action = 0;  // 0 calm .. 1 heavy fighting; drives the music
    float engine = 0;  // own thrust
    float boost = 0;
    float fire = 0;    // something of ours is burning
    float engine_pan = 0;
};

class Synth {
public:
    explicit Synth(int rate = 48000, uint64_t seed = 1);
    void play(Sfx s, float gain = 1, float pan = 0); // pan -1 left .. +1 right
    void render(float* stereo, int frames);
    // Fades over to another track; -1 for none.
    void set_track(int index) { wanted_ = index; }
    int track() const { return wanted_; }
    int playing() const { return playing_; } // what can be heard right now
    Scene scene;
    float music_volume = 0.7f, effects_volume = 0.8f;
    int voices() const;

private:
    struct Voice {
        bool on = false;
        float age = 0, life = 0, gain = 0, pan = 0;
        float f0 = 0, f1 = 0, tone = 0, noise = 0, fm = 0, ratio = 1, drive = 0;
        float c0 = 0, c1 = 0, attack = 0.002f, curve = 5;
        float crackle = 0; // sharp random snaps per second
        float phase = 0, mod = 0, low = 0, band = 0;
    };
    struct Pad {
        std::array<float, 5> freq{};
        std::array<std::array<float, 2>, 5> phase{};
        float level = 0, goal = 0, low[2][2] = {};
    };
    struct Bell { float freq = 0, phase = 0, mod = 0, age = 9, gain = 0, pan = 0; };
    struct Pluck { float freq = 0, phase = 0, age = 9, gain = 0, pan = 0, low = 0; };

    void next_chord();
    void begin_track();
    void on_sixteenth();
    void music(float& l, float& r, float& send_l, float& send_r);
    void effects(float& l, float& r);

    float dt_;
    int rate_;
    sim::Rng rng_;
    // music
    int playing_ = -1, wanted_ = 0;
    float fade_ = 0, wind_low_[2] = {}, wind_band_[2] = {}, kick_age_ = 9, kick_phase_ = 0;
    std::array<Pad, 2> pads_;
    int pad_ = 0, chord_ = 0, step_ = 0, bars_left_ = 0;
    std::array<int, 5> notes_{};
    float step_time_ = 0, action_ = 0, sweep_ = 0, bass_freq_ = 36.7f, bass_goal_ = 36.7f, bass_phase_ = 0, pulse_ = 0;
    std::array<Bell, 4> bells_;
    std::array<Pluck, 6> plucks_;
    int bell_at_ = 0, pluck_at_ = 0;
    // reverb: eight delay lines feeding each other
    std::array<std::vector<float>, 8> line_;
    std::array<size_t, 8> at_{};
    std::array<float, 8> damp_{};
    // effects
    std::array<Voice, 28> voices_;
    std::array<float, size_t(Sfx::Count)> quiet_until_{};
    float clock_ = 0, engine_ = 0, engine_low_[2] = {}, engine_phase_ = 0, fire_ = 0, fire_low_ = 0;
    float limit_ = 1, dc_x_[2] = {}, dc_y_[2] = {};
};

} // namespace audio
