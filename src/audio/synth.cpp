// SPDX-License-Identifier: MIT
#include "synth.hpp"

namespace audio {
using sim::kTau;

namespace {

float hz(float midi) { return 440 * std::exp2((midi - 69) / 12); }
float approach(float v, float goal, float k) { return v + (goal - v) * k; }
void advance(float& phase, float step) { phase += step; if (phase >= 1) phase -= std::floor(phase); }

// Sawtooth with its corner rounded off, so high notes do not alias.
float saw(float p, float step) {
    float v = 2 * p - 1;
    if (p < step) { float t = p / step; v -= t + t - t * t - 1; }
    else if (p > 1 - step) { float t = (p - 1) / step; v -= t * t + t + t + 1; }
    return v;
}

} // namespace

Synth::Synth(int rate, uint64_t seed) : dt_(1.0f / float(rate)), rate_(rate), rng_(seed) {
    constexpr float ms[8] = {31.7f, 37.1f, 41.9f, 47.3f, 53.9f, 61.7f, 71.3f, 83.9f};
    for (size_t i = 0; i < 8; ++i) line_[i].assign(size_t(ms[i] * 0.001f * float(rate) * 1.35f), 0.0f);
}

int Synth::voices() const {
    int n = 0;
    for (auto& v : voices_) n += v.on;
    return n;
}

// --- effects --------------------------------------------------------------------------------

void Synth::play(Sfx s, float gain, float pan) {
    // The same sound several times within a few milliseconds only gets louder, not richer.
    float& quiet = quiet_until_[size_t(s)];
    if (clock_ < quiet || gain < 0.01f) return;
    quiet = clock_ + (s == Sfx::Shot ? 0.03f : 0.045f);

    auto start = [&](Voice v) {
        v.on = true;
        v.gain *= gain;
        v.pan = std::clamp(pan, -1.0f, 1.0f) * 0.75f;
        const float detune = rng_.range(0.94f, 1.06f);
        v.f0 *= detune;
        v.f1 *= detune;
        auto loud = [](const Voice& x) { return x.on ? x.gain * (1 - x.age / x.life) : 0.0f; };
        Voice* slot = &voices_[0];
        for (Voice& x : voices_) if (loud(x) < loud(*slot)) slot = &x;
        if (loud(*slot) <= v.gain) *slot = v;
    };
    // f: pitch sweep, c: filter sweep, tone/noise: mix, fm and ratio: metallic colour, drive: grit
    switch (s) {
    case Sfx::Shot:
        start({.life = 0.13f, .gain = 0.26f, .f0 = 900, .f1 = 170, .tone = 0.7f, .noise = 0.5f, .fm = 1.5f, .ratio = 0.5f, .drive = 1, .c0 = 5200, .c1 = 700});
        break;
    case Sfx::Hit:
        start({.life = 0.16f, .gain = 0.3f, .f0 = 420, .f1 = 190, .tone = 0.6f, .noise = 0.7f, .fm = 3, .ratio = 2.76f, .drive = 1, .c0 = 6000, .c1 = 900});
        break;
    case Sfx::Launch:
        start({.life = 1.1f, .gain = 0.34f, .f0 = 90, .f1 = 210, .tone = 0.2f, .noise = 1, .c0 = 700, .c1 = 3200, .attack = 0.05f, .curve = 3});
        break;
    case Sfx::Blast:
        start({.life = 1.0f, .gain = 0.62f, .f0 = 120, .f1 = 32, .tone = 0.9f, .noise = 0.9f, .drive = 2, .c0 = 3000, .c1 = 120, .curve = 5});
        break;
    case Sfx::BigBlast:
        start({.life = 2.6f, .gain = 0.9f, .f0 = 85, .f1 = 24, .tone = 1, .noise = 0.9f, .drive = 2.5f, .c0 = 4200, .c1 = 70, .curve = 4.5f});
        start({.life = 1.3f, .gain = 0.3f, .f0 = 300, .f1 = 60, .tone = 0.4f, .noise = 1, .fm = 4, .ratio = 1.41f, .c0 = 7000, .c1 = 400});
        break;
    case Sfx::Tear:
        start({.life = 0.7f, .gain = 0.36f, .f0 = 260, .f1 = 95, .tone = 0.8f, .noise = 0.6f, .fm = 6, .ratio = 3.37f, .drive = 1.5f, .c0 = 5000, .c1 = 500});
        break;
    case Sfx::IceBreak:
        start({.life = 0.9f, .gain = 0.34f, .f0 = 1500, .f1 = 900, .tone = 0.35f, .noise = 0.8f, .fm = 5, .ratio = 2.41f, .c0 = 9000, .c1 = 1400, .curve = 6});
        start({.life = 0.6f, .gain = 0.34f, .f0 = 130, .f1 = 50, .tone = 1, .noise = 0.3f, .c0 = 900, .c1 = 150});
        break;
    case Sfx::RockBreak:
        start({.life = 0.9f, .gain = 0.55f, .f0 = 95, .f1 = 40, .tone = 0.7f, .noise = 1, .drive = 1.5f, .c0 = 1700, .c1 = 180, .curve = 5});
        break;
    case Sfx::Ram:
        start({.life = 0.4f, .gain = 0.5f, .f0 = 150, .f1 = 60, .tone = 0.9f, .noise = 0.6f, .fm = 2.5f, .ratio = 1.73f, .drive = 2, .c0 = 2600, .c1 = 200});
        break;
    case Sfx::Flare:
        start({.life = 0.9f, .gain = 0.24f, .f0 = 600, .f1 = 300, .tone = 0.1f, .noise = 1, .c0 = 7500, .c1 = 2500, .attack = 0.01f, .curve = 3});
        break;
    case Sfx::Mine:
        start({.life = 0.25f, .gain = 0.3f, .f0 = 220, .f1 = 110, .tone = 1, .noise = 0.1f, .fm = 1, .ratio = 1.5f, .c0 = 1800, .c1 = 500});
        break;
    case Sfx::Boost:
        start({.life = 0.95f, .gain = 0.42f, .f0 = 60, .f1 = 130, .tone = 0.5f, .noise = 1, .drive = 1, .c0 = 400, .c1 = 2600, .attack = 0.03f, .curve = 3});
        break;
    case Sfx::Ignite:
        start({.life = 0.6f, .gain = 0.24f, .f0 = 80, .f1 = 80, .tone = 0.1f, .noise = 1, .c0 = 500, .c1 = 2200, .attack = 0.08f, .curve = 3});
        break;
    case Sfx::Crush: // crackling and crunching, sinking into a groan
        start({.life = 0.9f, .gain = 0.55f, .f0 = 210, .f1 = 48, .tone = 0.5f, .noise = 0.25f, .fm = 7, .ratio = 1.37f, .drive = 2, .c0 = 3800, .c1 = 500, .curve = 3, .crackle = 95});
        start({.life = 1.5f, .gain = 0.42f, .f0 = 700, .f1 = 90, .tone = 0.12f, .noise = 0.1f, .fm = 9, .ratio = 2.71f, .c0 = 7500, .c1 = 1200, .attack = 0.05f, .curve = 3, .crackle = 60});
        start({.life = 2.4f, .gain = 0.62f, .f0 = 95, .f1 = 21, .tone = 1, .noise = 0.05f, .fm = 2.2f, .ratio = 0.5f, .drive = 1.5f, .c0 = 900, .c1 = 90, .attack = 0.03f, .curve = 3});
        break;
    case Sfx::Inferno: // a blast of fire: whoosh, roar, crackling embers
        start({.life = 1.3f, .gain = 0.75f, .f0 = 110, .f1 = 38, .tone = 0.35f, .noise = 1, .drive = 1.8f, .c0 = 3600, .c1 = 260, .attack = 0.035f, .curve = 3.5f});
        start({.life = 2.3f, .gain = 0.50f, .f0 = 60, .f1 = 36, .tone = 0.3f, .noise = 1, .c0 = 1100, .c1 = 160, .attack = 0.16f, .curve = 3});
        start({.life = 2.0f, .gain = 0.22f, .f0 = 300, .f1 = 200, .tone = 0, .noise = 0.12f, .c0 = 6500, .c1 = 2600, .attack = 0.2f, .curve = 2.5f, .crackle = 38});
        break;
    case Sfx::PackAmmo:
        start({.life = 0.5f, .gain = 0.24f, .f0 = 587, .f1 = 587, .tone = 1, .fm = 1, .ratio = 2, .c0 = 5000, .c1 = 2000});
        start({.life = 0.7f, .gain = 0.2f, .f0 = 880, .f1 = 880, .tone = 1, .fm = 1, .ratio = 2, .c0 = 5000, .c1 = 2000, .attack = 0.09f});
        break;
    case Sfx::PackRepair:
        start({.life = 0.9f, .gain = 0.24f, .f0 = 440, .f1 = 440, .tone = 1, .fm = 0.7f, .ratio = 3, .c0 = 5000, .c1 = 2000});
        start({.life = 1.2f, .gain = 0.2f, .f0 = 659, .f1 = 659, .tone = 1, .fm = 0.7f, .ratio = 3, .c0 = 5000, .c1 = 2000, .attack = 0.14f});
        break;
    case Sfx::PackSpecial: // a rising chord
        start({.life = 0.6f, .gain = 0.2f, .f0 = 392, .f1 = 392, .tone = 1, .fm = 1.4f, .ratio = 2, .c0 = 6000, .c1 = 2500});
        start({.life = 0.9f, .gain = 0.2f, .f0 = 587, .f1 = 587, .tone = 1, .fm = 1.4f, .ratio = 2, .c0 = 6000, .c1 = 2500, .attack = 0.10f});
        start({.life = 1.4f, .gain = 0.2f, .f0 = 988, .f1 = 988, .tone = 1, .fm = 1.4f, .ratio = 2, .c0 = 7000, .c1 = 2500, .attack = 0.22f});
        break;
    case Sfx::Seed:
        start({.life = 1.0f, .gain = 0.4f, .f0 = 240, .f1 = 55, .tone = 1, .noise = 0.2f, .fm = 3, .ratio = 0.5f, .drive = 1, .c0 = 2400, .c1 = 400, .attack = 0.01f, .curve = 3});
        break;
    case Sfx::Well: // everything sinks towards it, for as long as it stays open
        start({.life = 4.2f, .gain = 0.55f, .f0 = 75, .f1 = 28, .tone = 1, .noise = 0.25f, .fm = 2.5f, .ratio = 0.5f, .drive = 1.5f, .c0 = 700, .c1 = 120, .attack = 0.35f, .curve = 1.2f});
        start({.life = 0.9f, .gain = 0.35f, .f0 = 900, .f1 = 60, .tone = 0.6f, .noise = 0.5f, .fm = 5, .ratio = 1.41f, .c0 = 6000, .c1 = 300, .curve = 4});
        break;
    case Sfx::Charge:
        start({.life = 1.0f, .gain = 0.26f, .f0 = 170, .f1 = 1250, .tone = 1, .noise = 0.1f, .fm = 1.2f, .ratio = 1.5f, .c0 = 1500, .c1 = 7000, .attack = 0.25f, .curve = 0.8f});
        break;
    case Sfx::Beam:
        start({.life = 0.9f, .gain = 0.6f, .f0 = 1400, .f1 = 70, .tone = 0.8f, .noise = 0.8f, .fm = 5, .ratio = 1.01f, .drive = 2, .c0 = 7500, .c1 = 300, .curve = 4});
        start({.life = 1.4f, .gain = 0.45f, .f0 = 90, .f1 = 30, .tone = 1, .noise = 0.4f, .drive = 2, .c0 = 1500, .c1 = 90, .curve = 4});
        break;
    case Sfx::Throw:
        start({.life = 0.9f, .gain = 0.6f, .f0 = 65, .f1 = 150, .tone = 0.8f, .noise = 0.9f, .drive = 1.5f, .c0 = 500, .c1 = 2400, .attack = 0.03f, .curve = 3});
        break;
    case Sfx::Emp:
        start({.life = 1.2f, .gain = 0.45f, .f0 = 1800, .f1 = 45, .tone = 0.8f, .noise = 0.3f, .fm = 6, .ratio = 1.37f, .drive = 1, .c0 = 7500, .c1 = 200, .curve = 3.5f, .crackle = 70});
        start({.life = 1.6f, .gain = 0.35f, .f0 = 110, .f1 = 40, .tone = 1, .fm = 2, .ratio = 0.5f, .c0 = 900, .c1 = 100, .curve = 3});
        break;
    case Sfx::Overheat:
        start({.life = 0.6f, .gain = 0.26f, .f0 = 330, .f1 = 110, .tone = 0.6f, .noise = 0.6f, .fm = 2, .ratio = 1.01f, .c0 = 3000, .c1 = 600});
        break;
    case Sfx::LockTick: start({.life = 0.05f, .gain = 0.13f, .f0 = 990, .f1 = 990, .tone = 1, .c0 = 6000, .c1 = 6000}); break;
    case Sfx::LockDone: start({.life = 0.28f, .gain = 0.17f, .f0 = 1480, .f1 = 1480, .tone = 1, .fm = 0.5f, .ratio = 2, .c0 = 7000, .c1 = 7000, .curve = 3}); break;
    case Sfx::Warning: start({.life = 0.12f, .gain = 0.2f, .f0 = 740, .f1 = 620, .tone = 1, .fm = 1, .ratio = 1, .c0 = 5000, .c1 = 3000, .curve = 3}); break;
    case Sfx::Fuse: start({.life = 0.07f, .gain = 0.24f, .f0 = 1180, .f1 = 1120, .tone = 1, .fm = 0.8f, .ratio = 2, .c0 = 7000, .c1 = 4000}); break;
    case Sfx::Alarm:
        start({.life = 0.22f, .gain = 0.15f, .f0 = 392, .f1 = 392, .tone = 1, .fm = 1.6f, .ratio = 1, .c0 = 2600, .c1 = 1600, .attack = 0.01f, .curve = 2});
        start({.life = 0.5f, .gain = 0.13f, .f0 = 311, .f1 = 311, .tone = 1, .fm = 1.6f, .ratio = 1, .c0 = 2600, .c1 = 1200, .attack = 0.24f, .curve = 2});
        break;
    case Sfx::Click: start({.life = 0.06f, .gain = 0.2f, .f0 = 520, .f1 = 420, .tone = 1, .noise = 0.1f, .c0 = 3000, .c1 = 1500}); break;
    case Sfx::Count: break;
    }
}

void Synth::effects(float& l, float& r) {
    for (Voice& v : voices_) {
        if (!v.on) continue;
        float t = v.age / v.life;
        if (t >= 1) { v.on = false; continue; }
        float env = std::min(1.0f, v.age / v.attack) * (std::exp(-v.curve * t) - std::exp(-v.curve)) ;
        float f = v.f0 * std::exp2(t * std::log2(v.f1 / v.f0));
        advance(v.phase, f * dt_);
        advance(v.mod, f * v.ratio * dt_);
        float x = v.tone * std::sin(kTau * v.phase + v.fm * (1 - t) * std::sin(kTau * v.mod));
        x += v.noise * (2 * rng_.uniform() - 1);
        if (v.crackle > 0 && rng_.uniform() < v.crackle * dt_) x += rng_.range(-1, 1) * 26;
        // State variable low-pass, stable for cutoffs below about a sixth of the sample rate.
        float cut = 2 * std::sin(sim::kPi * std::min(v.c0 + (v.c1 - v.c0) * std::sqrt(t), 0.16f * float(rate_)) * dt_);
        v.low += cut * v.band;
        v.band += cut * (x - v.low - 1.1f * v.band);
        x = v.low * env * v.gain;
        if (v.drive > 0) x = std::tanh(x * (1 + v.drive)) / (1 + 0.45f * v.drive);
        l += x * (1 - std::max(0.0f, v.pan));
        r += x * (1 + std::min(0.0f, v.pan));
        v.age += dt_;
    }
    // Own engine: rumble and a soft whine that follow the throttle. Fire: irregular crackle.
    const float push = scene.engine * 0.55f + scene.boost;
    engine_ = approach(engine_, push, 12 * dt_);
    if (engine_ > 0.001f) {
        float n = 2 * rng_.uniform() - 1;
        engine_low_[0] = approach(engine_low_[0], n, (0.012f + 0.05f * engine_) * 48000 * dt_);
        engine_low_[1] = approach(engine_low_[1], engine_low_[0], 0.05f);
        advance(engine_phase_, (52 + 34 * engine_) * dt_);
        float x = (engine_low_[1] * 1.6f + 0.16f * std::sin(kTau * engine_phase_)) * engine_ * 0.32f;
        l += x * (1 - 0.6f * std::max(0.0f, scene.engine_pan));
        r += x * (1 + 0.6f * std::min(0.0f, scene.engine_pan));
    }
    fire_ = approach(fire_, scene.fire, 4 * dt_);
    if (fire_ > 0.001f) {
        float spark = rng_.uniform() < 0.0012f ? rng_.range(-1, 1) : 0.0f;
        fire_low_ = approach(fire_low_, spark * 14 + (2 * rng_.uniform() - 1) * 0.25f, 0.09f);
        l += fire_low_ * fire_ * 0.12f;
        r += fire_low_ * fire_ * 0.12f;
    }
}

// --- music ----------------------------------------------------------------------------------

void Synth::begin_track() {
    playing_ = wanted_;
    for (Pad& p : pads_) p = {};
    for (Bell& b : bells_) b = {};
    for (Pluck& p : plucks_) p = {};
    chord_ = step_ = 0;
    step_time_ = 0;
    kick_age_ = 9;
    if (playing_ < 0) return;
    next_chord();
    bass_freq_ = bass_goal_;
}

void Synth::next_chord() {
    const Track& t = tracks()[size_t(playing_)];
    chord_ = t.chords[size_t(chord_)].next[size_t(rng_.below(3))];
    const Chord& c = t.chords[size_t(chord_)];
    pads_[size_t(pad_)].goal = 0;
    pad_ ^= 1;
    Pad& p = pads_[size_t(pad_)];
    p.goal = 1;
    for (size_t i = 0; i < 5; ++i) {
        notes_[i] = c.notes[i];
        p.freq[i] = hz(float(c.notes[i]));
        for (float& ph : p.phase[i]) ph = rng_.uniform();
    }
    bass_goal_ = hz(float(c.root < 33 ? c.root + 12 : c.root));
    bars_left_ = action_ > 0.5f ? 2 : t.bars + rng_.below(2);
}

void Synth::on_sixteenth() {
    const Track& t = tracks()[size_t(playing_)];
    if (step_ == 0 && --bars_left_ < 0) next_chord();
    // Bells: rare, high, and always from the current chord.
    if (step_ % 4 == 0 && rng_.chance(t.bells * (1 - 0.55f * action_))) {
        Bell& b = bells_[size_t(bell_at_++ % 4)];
        b = {hz(float(notes_[size_t(rng_.below(5))] + 12 * (1 + rng_.below(2)))), 0, 0, 0, rng_.range(0.4f, 1), rng_.range(-0.8f, 0.8f)};
    }
    // Plucked figure: its density and brightness follow the fight.
    const float busy = std::max(action_, t.pluck_floor);
    const bool strong = step_ % 4 == 0 || step_ % 16 == 6 || step_ % 16 == 14;
    if (busy > 0.12f && rng_.chance(strong ? 0.35f + busy * 0.65f : busy * 0.55f)) {
        Pluck& p = plucks_[size_t(pluck_at_++ % 6)];
        const int note = notes_[size_t(t.figure[size_t(step_ % 8)])] + t.pluck_octave + (rng_.chance(0.2f) ? 12 : 0);
        p = {hz(float(note)), 0, 0, strong ? 1.0f : 0.6f, (step_ & 1) ? 0.5f : -0.5f, 0};
    }
    if (step_ % 4 == 0) pulse_ = 1;
    if (step_ % 8 == 0 || (action_ > 0.6f && step_ % 8 == 6)) { kick_age_ = 0; kick_phase_ = 0; }
    step_ = (step_ + 1) % t.steps;
}

void Synth::music(float& l, float& r, float& send_l, float& send_r) {
    action_ = approach(action_, scene.action, (scene.action > action_ ? 0.6f : 0.12f) * dt_);
    if (playing_ != wanted_) {
        fade_ -= 0.9f * dt_;
        if (fade_ <= 0 || playing_ < 0) { fade_ = 0; begin_track(); }
    } else {
        fade_ = std::min(1.0f, fade_ + 1.2f * dt_);
    }
    if (playing_ < 0) return;
    const Track& t = tracks()[size_t(playing_)];
    float ol = 0, or_ = 0, sl = 0, sr = 0;

    step_time_ -= dt_;
    if (step_time_ <= 0) { step_time_ += 60 / t.bpm / 4; on_sixteenth(); }
    advance(sweep_, 0.031f * dt_);

    const float drift = std::sin(kTau * sweep_);
    const float cut = std::min(0.9f, kTau * (t.filter + t.wander * drift + 1100 * action_) * dt_);
    for (Pad& p : pads_) {
        p.level = approach(p.level, p.goal, (p.goal > p.level ? 0.55f : 0.4f) * dt_);
        if (p.level < 0.0005f && p.goal == 0) continue;
        float in[2] = {};
        for (size_t i = 0; i < 5; ++i)
            for (size_t k = 0; k < 2; ++k) {
                float step = p.freq[i] * (k ? 1.0028f : 0.9974f) * dt_;
                advance(p.phase[i][k], step);
                float v = 0;
                if (t.saw > 0) v += t.saw * saw(p.phase[i][k], step);
                if (t.saw < 1) {
                    float bend = t.glass > 0 ? t.glass * (0.65f + 0.35f * drift) * std::sin(2 * kTau * p.phase[i][k]) : 0.0f;
                    v += (1 - t.saw) * 0.75f * std::sin(kTau * p.phase[i][k] + bend);
                }
                in[k] += v * 0.8f;
                in[1 - k] += v * 0.35f;
            }
        for (int c = 0; c < 2; ++c) {
            p.low[c][0] = approach(p.low[c][0], in[c], cut);
            p.low[c][1] = approach(p.low[c][1], p.low[c][0], cut);
        }
        const float g = 0.055f * p.level;
        ol += p.low[0][1] * g; or_ += p.low[1][1] * g;
        sl += p.low[0][1] * g * 0.7f; sr += p.low[1][1] * g * 0.7f;
    }

    bass_freq_ = approach(bass_freq_, bass_goal_, 3 * dt_);
    advance(bass_phase_, bass_freq_ * dt_);
    pulse_ *= 1 - 5 * dt_;
    const float throb = std::max(action_, t.throb);
    float b = std::sin(kTau * bass_phase_);
    b = (b + 0.28f * std::sin(2 * kTau * bass_phase_)) * t.bass * (1 - 0.55f * throb + 0.75f * throb * pulse_);
    if (t.kick > 0 && kick_age_ < 0.5f) {
        kick_age_ += dt_;
        advance(kick_phase_, (44 + 95 * std::exp(-28 * kick_age_)) * dt_);
        b += std::sin(kTau * kick_phase_) * std::exp(-9 * kick_age_) * t.kick * 0.24f * std::clamp(action_ * 1.5f - 0.15f, 0.0f, 1.0f);
    }
    ol += b; or_ += b;

    if (t.wind > 0)
        for (int c = 0; c < 2; ++c) { // noise through a slowly wandering resonance, different on each side
            float f = kTau * (520 + 330 * std::sin(kTau * (sweep_ * 2 + 0.27f * float(c))) + 500 * action_) * dt_;
            wind_low_[c] += f * wind_band_[c];
            wind_band_[c] += f * ((2 * rng_.uniform() - 1) - wind_low_[c] - 0.35f * wind_band_[c]);
            float v = wind_band_[c] * t.wind * 0.035f;
            (c ? or_ : ol) += v;
            (c ? sr : sl) += v * 0.5f;
        }

    for (Bell& x : bells_) {
        if (x.age > 8) continue;
        advance(x.phase, x.freq * dt_);
        advance(x.mod, x.freq * t.bell_ratio * dt_);
        float env = std::min(1.0f, x.age / 0.004f) * std::exp(-t.bell_length * x.age);
        float v = std::sin(kTau * x.phase + 1.4f * std::exp(-4 * x.age) * std::sin(kTau * x.mod)) * env * x.gain * 0.05f;
        x.age += dt_;
        ol += v * (1 - x.pan) * 0.5f; or_ += v * (1 + x.pan) * 0.5f;
        sl += v * 1.3f; sr += v * 1.3f;
    }
    const float busy = std::max(action_, t.pluck_floor);
    for (Pluck& x : plucks_) {
        if (x.age > 1.6f) continue;
        float step = x.freq * dt_;
        advance(x.phase, step);
        float env = std::min(1.0f, x.age / 0.003f) * std::exp(-t.pluck_decay * x.age);
        x.low = approach(x.low, saw(x.phase, step), std::min(0.9f, kTau * (300 + 2600 * busy * env) * dt_));
        float v = x.low * env * x.gain * t.pluck * std::min(1.0f, busy * 1.6f);
        x.age += dt_;
        ol += v * (1 - x.pan); or_ += v * (1 + x.pan);
        sl += v * 0.5f; sr += v * 0.5f;
    }
    const float g = fade_ * fade_ * t.gain;
    l += ol * g; r += or_ * g; send_l += sl * g; send_r += sr * g;
}

// --- mix ------------------------------------------------------------------------------------

void Synth::render(float* out, int frames) {
    for (int n = 0; n < frames; ++n) {
        clock_ += dt_;
        float ml = 0, mr = 0, sl = 0, sr = 0, el = 0, er = 0;
        music(ml, mr, sl, sr);
        effects(el, er);

        // Reverb. Mixing the lines with a Householder matrix keeps the energy; the gain sets the decay.
        const float fx = effects_volume * 0.16f;
        const float in_l = sl * music_volume + el * fx, in_r = sr * music_volume + er * fx;
        std::array<float, 8> tap;
        float sum = 0;
        for (size_t i = 0; i < 8; ++i) sum += tap[i] = line_[i][at_[i]];
        for (size_t i = 0; i < 8; ++i) {
            damp_[i] = approach(damp_[i], tap[i] - sum * 0.25f, 0.42f);
            line_[i][at_[i]] = damp_[i] * 0.87f + ((i & 1) ? in_r : in_l) + 1e-20f;
            if (++at_[i] == line_[i].size()) at_[i] = 0;
        }
        const float wet_l = (tap[0] + tap[2] - tap[4] + tap[6]) * 0.42f, wet_r = (tap[1] - tap[3] + tap[5] + tap[7]) * 0.42f;

        float ch[2] = {ml * music_volume + el * effects_volume + wet_l, mr * music_volume + er * effects_volume + wet_r};
        for (int c = 0; c < 2; ++c) { // remove any offset
            float y = ch[c] - dc_x_[c] + (1 - 40 * dt_) * dc_y_[c];
            dc_x_[c] = ch[c];
            dc_y_[c] = y;
            ch[c] = y;
        }
        // Limiter: duck fast, recover slowly, then a soft ceiling for whatever slips through.
        float peak = std::max(std::abs(ch[0]), std::abs(ch[1]));
        float want = peak > 0.8f ? 0.8f / peak : 1.0f;
        limit_ = want < limit_ ? approach(limit_, want, 0.02f) : approach(limit_, want, 3 * dt_);
        for (int c = 0; c < 2; ++c) out[2 * n + c] = 0.97f * std::tanh(ch[c] * limit_ * 1.05f);
    }
}

} // namespace audio
