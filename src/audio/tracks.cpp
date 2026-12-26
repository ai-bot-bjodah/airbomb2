// SPDX-License-Identifier: MIT
#include "tracks.hpp"

namespace audio {
namespace {

constexpr Chord kPerihelion[] = { // D minor, open and wistful
    {38, {50, 57, 60, 64, 65}, {1, 3, 5}}, {34, {53, 57, 60, 62, 69}, {2, 4, 0}}, {41, {48, 57, 60, 64, 67}, {3, 1, 6}},
    {36, {52, 55, 62, 64, 69}, {0, 5, 1}}, {31, {50, 53, 58, 60, 69}, {5, 0, 3}}, {33, {52, 55, 60, 62, 67}, {1, 0, 2}},
    {40, {50, 55, 59, 62, 66}, {5, 3, 0}},
};
constexpr Chord kSlowLight[] = { // F lydian, floating and bright
    {41, {53, 60, 64, 67, 71}, {1, 2, 3}}, {43, {55, 59, 62, 65, 69}, {0, 3, 2}}, {40, {52, 59, 62, 67, 71}, {3, 0, 1}},
    {45, {52, 57, 60, 64, 71}, {0, 1, 2}},
};
constexpr Chord kIronRain[] = { // E phrygian, tense and driving
    {40, {52, 55, 59, 62, 64}, {1, 2, 0}}, {41, {53, 57, 60, 64, 65}, {0, 3, 2}}, {38, {50, 53, 57, 60, 64}, {0, 1, 3}},
    {43, {50, 55, 59, 62, 65}, {1, 0, 2}},
};
constexpr Chord kLongOrbit[] = { // A dorian, restless in five
    {33, {57, 60, 64, 66, 71}, {1, 2, 3}}, {38, {54, 57, 60, 64, 69}, {0, 3, 2}}, {43, {55, 59, 62, 66, 69}, {3, 0, 1}},
    {40, {55, 59, 62, 66, 67}, {0, 1, 2}},
};
constexpr Chord kGlassTail[] = { // B minor and its bright neighbours
    {35, {54, 57, 61, 62, 66}, {1, 3, 2}}, {43, {54, 59, 62, 66, 69}, {2, 0, 3}}, {38, {54, 57, 61, 64, 69}, {3, 1, 0}},
    {40, {55, 59, 62, 66, 69}, {0, 2, 1}},
};
constexpr Chord kNoReturn[] = { // C sharp, dark clusters
    {37, {49, 56, 59, 62, 64}, {1, 2, 0}}, {38, {50, 54, 57, 61, 62}, {0, 2, 1}}, {35, {47, 54, 59, 61, 62}, {0, 1, 2}},
};

constexpr std::array<int, 8> kRolling{0, 2, 4, 1, 3, 2, 4, 3}, kClimb{0, 1, 2, 3, 4, 3, 2, 1}, kHammer{0, 0, 2, 0, 1, 0, 3, 2}, kLeaps{0, 3, 1, 4, 2, 4, 1, 3};

constexpr Track kTracks[] = {
    {.id = "perihelion", .title = "DUST OF PERIHELION", .chords = kPerihelion, .bpm = 76, .steps = 16, .bars = 3, .gain = 1.0f,
     .saw = 1, .glass = 0, .filter = 780, .wander = 330, .bass = 0.085f, .throb = 0, .bells = 0.24f, .bell_ratio = 3.5f, .bell_length = 1.1f,
     .pluck_floor = 0, .pluck = 0.14f, .pluck_decay = 7, .pluck_octave = 0, .figure = kRolling, .wind = 0, .kick = 0},
    {.id = "slow-light", .title = "SLOW LIGHT", .chords = kSlowLight, .bpm = 58, .steps = 16, .bars = 2, .gain = 0.92f,
     .saw = 0.12f, .glass = 0.5f, .filter = 1500, .wander = 500, .bass = 0.075f, .throb = 0, .bells = 0.5f, .bell_ratio = 2.0f, .bell_length = 0.7f,
     .pluck_floor = 0, .pluck = 0.10f, .pluck_decay = 4, .pluck_octave = 12, .figure = kClimb, .wind = 0.25f, .kick = 0},
    {.id = "iron-rain", .title = "IRON RAIN", .chords = kIronRain, .bpm = 104, .steps = 16, .bars = 4, .gain = 1.0f,
     .saw = 1, .glass = 0, .filter = 520, .wander = 200, .bass = 0.11f, .throb = 0.8f, .bells = 0.05f, .bell_ratio = 5.4f, .bell_length = 2.0f,
     .pluck_floor = 0.3f, .pluck = 0.17f, .pluck_decay = 11, .pluck_octave = -12, .figure = kHammer, .wind = 0.1f, .kick = 1},
    {.id = "long-orbit", .title = "THE LONG ORBIT", .chords = kLongOrbit, .bpm = 88, .steps = 20, .bars = 2, .gain = 1.6f,
     .saw = 0.55f, .glass = 0.2f, .filter = 700, .wander = 260, .bass = 0.085f, .throb = 0.25f, .bells = 0.12f, .bell_ratio = 3.0f, .bell_length = 1.2f,
     .pluck_floor = 0.42f, .pluck = 0.15f, .pluck_decay = 5, .pluck_octave = 0, .figure = kLeaps, .wind = 0, .kick = 0.5f},
    {.id = "glass-tail", .title = "GLASS TAIL", .chords = kGlassTail, .bpm = 68, .steps = 16, .bars = 2, .gain = 0.85f,
     .saw = 0, .glass = 1.6f, .filter = 2300, .wander = 900, .bass = 0.07f, .throb = 0, .bells = 0.38f, .bell_ratio = 4.24f, .bell_length = 0.9f,
     .pluck_floor = 0.15f, .pluck = 0.10f, .pluck_decay = 6, .pluck_octave = 12, .figure = kRolling, .wind = 0.1f, .kick = 0},
    {.id = "no-return", .title = "POINT OF NO RETURN", .chords = kNoReturn, .bpm = 50, .steps = 16, .bars = 3, .gain = 1.35f,
     .saw = 0.7f, .glass = 0.3f, .filter = 430, .wander = 260, .bass = 0.12f, .throb = 0.3f, .bells = 0.09f, .bell_ratio = 1.41f, .bell_length = 0.5f,
     .pluck_floor = 0, .pluck = 0.12f, .pluck_decay = 3.5f, .pluck_octave = -12, .figure = kLeaps, .wind = 1, .kick = 0.8f},
};

} // namespace

std::span<const Track> tracks() { return kTracks; }

} // namespace audio
