// SPDX-License-Identifier: MIT
// The music, as data. Each track is a set of chords plus a way of playing them.
#pragma once
#include <array>
#include <span>

namespace audio {

struct Chord { int root; std::array<int, 5> notes; std::array<int, 3> next; }; // MIDI notes; where it may go

struct Track {
    const char* id;    // stored in settings; never change it
    const char* title;
    std::span<const Chord> chords;
    float bpm;
    int steps, bars;   // sixteenths per bar, bars per chord when calm
    float gain;        // evens out loudness between tracks
    // pads: sawtooth share (the rest is a sine), glassiness, filter in Hz and how far it wanders
    float saw, glass, filter, wander;
    float bass, throb; // level; how much it pulses even when calm
    float bells, bell_ratio, bell_length;
    // plucked figure: how much of it plays when calm, level, decay, octave shift, note order
    float pluck_floor, pluck, pluck_decay;
    int pluck_octave;
    std::array<int, 8> figure;
    float wind, kick;  // airy noise; heartbeat drum once there is action
};

std::span<const Track> tracks();

} // namespace audio
