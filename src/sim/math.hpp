// SPDX-License-Identifier: MIT
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace sim {

constexpr float kPi = 3.14159265358979f;
constexpr float kTau = 2.0f * kPi;

struct Vec2 {
    float x = 0, y = 0;
    constexpr Vec2 operator+(Vec2 o) const { return {x + o.x, y + o.y}; }
    constexpr Vec2 operator-(Vec2 o) const { return {x - o.x, y - o.y}; }
    constexpr Vec2 operator*(float s) const { return {x * s, y * s}; }
    constexpr Vec2 operator/(float s) const { return {x / s, y / s}; }
    constexpr Vec2 operator-() const { return {-x, -y}; }
    Vec2& operator+=(Vec2 o) { x += o.x; y += o.y; return *this; }
    Vec2& operator-=(Vec2 o) { x -= o.x; y -= o.y; return *this; }
    Vec2& operator*=(float s) { x *= s; y *= s; return *this; }
};

constexpr float dot(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }
constexpr float cross(Vec2 a, Vec2 b) { return a.x * b.y - a.y * b.x; }
constexpr float len2(Vec2 a) { return dot(a, a); }
inline float len(Vec2 a) { return std::sqrt(len2(a)); }
inline Vec2 unit(Vec2 a, Vec2 fallback = {1, 0}) {
    float l = len(a);
    return l > 1e-6f ? a / l : fallback;
}
constexpr Vec2 perp(Vec2 a) { return {-a.y, a.x}; } // 90 degrees counter-clockwise
inline Vec2 polar(float angle, float r = 1) { return {std::cos(angle) * r, std::sin(angle) * r}; }
inline float heading(Vec2 a) { return std::atan2(a.y, a.x); }
inline float wrap_angle(float a) { return std::remainder(a, kTau); }

struct Rot {
    float c, s;
    explicit Rot(float a) : c(std::cos(a)), s(std::sin(a)) {}
    Vec2 to_world(Vec2 v) const { return {c * v.x - s * v.y, s * v.x + c * v.y}; }
    Vec2 to_local(Vec2 v) const { return {c * v.x + s * v.y, c * v.y - s * v.x}; }
};

// The arena is a torus centred on the origin, or walled in: see World::to() and World::inside(). 2:1 keeps both sides of the light grid powers of two.
constexpr float kArenaW = 1600, kArenaH = 800;

inline float wrap1(float v, float size) {
    v -= size * std::floor(v / size + 0.5f);
    return v >= size * 0.5f ? v - size : v; // rounding can land exactly on the upper edge
}
inline Vec2 wrap(Vec2 p) { return {wrap1(p.x, kArenaW), wrap1(p.y, kArenaH)}; }
// Shortest vector from a to b across the wrapped edges.
inline Vec2 delta(Vec2 a, Vec2 b) { return wrap(b - a); }
inline float dist(Vec2 a, Vec2 b) { return len(delta(a, b)); }

// Small, portable, seedable generator (PCG32).
class Rng {
public:
    explicit Rng(uint64_t seed = 1) : state_(seed * 6364136223846793005ull + 1442695040888963407ull) { next(); next(); }
    uint32_t next() {
        uint64_t old = state_;
        state_ = old * 6364136223846793005ull + 1442695040888963407ull;
        uint32_t x = uint32_t(((old >> 18u) ^ old) >> 27u), r = uint32_t(old >> 59u);
        return (x >> r) | (x << ((32 - r) & 31));
    }
    float uniform() { return float(next() >> 8) * (1.0f / 16777216.0f); } // [0, 1)
    float range(float a, float b) { return a + (b - a) * uniform(); }
    int below(int n) { return int(next() % uint32_t(n)); }
    bool chance(float p) { return uniform() < p; }
    float gauss() { return (uniform() + uniform() + uniform() + uniform() - 2.0f) * 1.7320508f; } // approx. N(0,1)

private:
    uint64_t state_;
};

} // namespace sim
