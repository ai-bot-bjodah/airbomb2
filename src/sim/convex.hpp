// SPDX-License-Identifier: MIT
// Convex, counter-clockwise polygons: ship modules and rocks.
#pragma once
#include "math.hpp"
#include <array>
#include <optional>
#include <span>

namespace sim {

struct Outline {
    static constexpr int kMax = 16;
    std::array<Vec2, kMax> p{};
    std::array<uint8_t, kMax> edge{}; // of the side from corner i to the next: 0 natural, else the seam it broke along
    int n = 0;
    void add(Vec2 v, uint8_t e = 0) { if (n < kMax) { edge[size_t(n)] = e; p[size_t(n++)] = v; } }
    std::span<const Vec2> points() const { return {p.data(), size_t(n)}; }
};

inline float area(std::span<const Vec2> s) {
    float a = 0;
    for (size_t i = 0; i < s.size(); ++i) a += cross(s[i], s[(i + 1) % s.size()]);
    return a / 2;
}

inline Vec2 centroid(std::span<const Vec2> s) {
    Vec2 c;
    float a = 0;
    for (size_t i = 1; i + 1 < s.size(); ++i) { // relative to the first corner, for precision
        Vec2 u = s[i] - s[0], v = s[i + 1] - s[0];
        float w = cross(u, v);
        a += w;
        c += (u + v) * (w / 3);
    }
    return a > 1e-9f ? s[0] + c / a : s[0];
}

// Where a segment from a along d first enters the shape, as a share of d; 0 if it starts inside.
inline std::optional<float> enter(std::span<const Vec2> s, Vec2 a, Vec2 d) {
    float t0 = 0, t1 = 1;
    for (size_t k = 0; k < s.size(); ++k) {
        Vec2 e = s[(k + 1) % s.size()] - s[k], n{e.y, -e.x}; // outward
        float da = dot(a - s[k], n), dn = dot(d, n);
        if (std::abs(dn) < 1e-9f) { if (da > 0) return std::nullopt; }
        else if (dn < 0) t0 = std::max(t0, -da / dn);
        else t1 = std::min(t1, -da / dn);
        if (t0 > t1) return std::nullopt;
    }
    return t0;
}

struct Overlap { Vec2 normal; float depth; }; // normal points out of a, towards b
inline std::optional<Overlap> overlap(std::span<const Vec2> a, std::span<const Vec2> b) {
    Overlap best{{}, 1e9f};
    for (int pass = 0; pass < 2; ++pass) {
        const auto p = pass ? b : a, q = pass ? a : b;
        for (size_t i = 0; i < p.size(); ++i) {
            Vec2 e = p[(i + 1) % p.size()] - p[i], n = unit({e.y, -e.x});
            float gap = 1e9f;
            for (Vec2 v : q) gap = std::min(gap, dot(v - p[i], n));
            if (gap >= 0) return std::nullopt;
            if (-gap < best.depth) best = {pass ? -n : n, -gap};
        }
    }
    return best;
}

// Cuts along the line through `at` with direction `dir`. Returns the parts left and right of it.
struct Cut { Outline left, right; Vec2 from, to; };
inline Cut cut(const Outline& s, Vec2 at, Vec2 dir, uint8_t seam) {
    Cut c;
    int crossings = 0;
    for (int i = 0; i < s.n; ++i) {
        const Vec2 u = s.p[size_t(i)], v = s.p[size_t((i + 1) % s.n)];
        const uint8_t e = s.edge[size_t(i)];
        const float a = cross(dir, u - at), b = cross(dir, v - at);
        (a >= 0 ? c.left : c.right).add(u, e);
        if ((a >= 0) == (b >= 0)) continue;
        const Vec2 m = u + (v - u) * (a / (a - b));
        c.left.add(m, a >= 0 ? seam : e); // leaving the left part: its next side is the cut
        c.right.add(m, a >= 0 ? e : seam);
        (crossings++ ? c.to : c.from) = m;
    }
    return c;
}

} // namespace sim
