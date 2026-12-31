// SPDX-License-Identifier: MIT
#pragma once
#include "convex.hpp"
#include "tuning.hpp"

namespace sim {

enum class Rock : uint8_t { Comet, Meteor };

// The seams a rock will break along. They follow from its outline and seed alone, so they can be
// drawn as cracks long before it breaks.
struct Fracture {
    std::array<Outline, 4> piece; // in the rock's own frame
    int pieces = 0;
    struct Seam { Vec2 from, to; uint8_t id = 0; };
    std::array<Seam, 3> seam;
    int seams = 0;
};

struct Comet { // comets and meteors
    Rock rock = Rock::Comet;
    int id = 0;
    int family = 0;       // pieces of the same rock share this and ignore each other at first
    float apart = 0;      // seconds since it broke off
    Vec2 pos, vel;        // pos is the centre of mass
    float angle = 0, spin = 0, hp = 0, age = 0;
    Outline outline;      // convex, around the centre of mass, unrotated
    float radius = 0;     // of a disc with the same area
    float reach = 0;      // furthest corner
    int thrower = -1;     // ship that hurled it, while `thrown` lasts
    float thrown = 0;
    float tone = 0;       // slight difference in brightness, -1 .. 1
    uint32_t shape = 0;
    Vec2 grain;           // where in the surface texture it was cut from, so pieces keep their markings

    static Comet make(Rock kind, Vec2 pos, Vec2 vel, float radius, uint32_t shape);
    void set_outline(const Outline& o); // moves pos if o is not centred
    bool solid() const { return age >= tune::kCometFadeIn; }
    bool breakable() const { return radius > tune::kRockDust; } // smaller ones crumble
    int size() const { return radius >= 28 ? 2 : radius >= 15 ? 1 : 0; }
    float mass() const { return radius * radius * kPi * 0.025f * (rock == Rock::Meteor ? tune::kMeteorDensity : 1.0f); }
    float toughness() const { return radius * radius * tune::kCometHpPerArea * (rock == Rock::Meteor ? tune::kMeteorToughness : 1.0f); }
    float damage() const { return std::clamp(1 - hp / toughness(), 0.0f, 1.0f); }
    void push(Vec2 at, Vec2 impulse); // at: world position of the hit
    void stretch(Vec2 axis, float along, float across); // deforms it; axis in world space
    Fracture fracture() const;
    Outline turned() const; // outline rotated into place, still relative to pos
    // For drawing: the outline with its broken, jagged edges, and the same for a single line across it.
    // The jags belong to the material (`grain`), so both sides of a seam, and the crack before it opens,
    // follow the same line. Collisions use the plain outline; the difference is under two units.
    std::vector<Vec2> jagged() const;
    std::vector<Vec2> jagged(Vec2 from, Vec2 to, uint8_t seam) const;
    std::optional<float> hit(Vec2 from, Vec2 motion) const; // first contact with a moving point
};

// Brightness of a piece, known before it breaks off.
inline float piece_tone(const Comet& c, int i) {
    Rng rng(uint64_t(c.shape) * 31 + uint64_t(i));
    return std::clamp(c.tone * 0.5f + rng.range(-0.75f, 0.75f), -1.0f, 1.0f);
}

} // namespace sim
