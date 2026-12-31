// SPDX-License-Identifier: MIT
#include "atlas.hpp"
#include "sim/ship.hpp"
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wshadow"
#endif
#include "stb_truetype.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

extern const unsigned char rajdhani_ttf[];

namespace render {
using namespace sim;

namespace {

enum Finish { Paint, PaintLight, Steel, Dark, Glass, Red, Light };
struct Look { float r, g, b, paint, glow; };
constexpr Look kLook[] = {
    {0.86f, 0.86f, 0.88f, 1, 0}, {1.0f, 1.0f, 1.0f, 0.72f, 0}, {0.36f, 0.38f, 0.42f, 0.12f, 0}, {0.09f, 0.10f, 0.12f, 0, 0},
    {0.05f, 0.09f, 0.14f, 0, 0}, {0.75f, 0.12f, 0.08f, 0, 0},    {0.9f, 0.9f, 0.9f, 0.6f, 1},
};

// Convex, counter-clockwise, in sprite space. Later plates lie on top of earlier ones.
struct Plate { std::vector<Vec2> p; Finish finish; float rise = 0.5f, bevel = 0.7f, round = 0.25f; };
struct Groove { Vec2 a, b; float width = 0.16f; };
struct Drawing { std::vector<Plate> plates; std::vector<Groove> grooves; };

float outside(const std::vector<Vec2>& s, Vec2 q) { // signed distance, negative inside
    float d2 = 1e9f, side = -1e9f;
    for (size_t i = 0; i < s.size(); ++i) {
        Vec2 e = s[(i + 1) % s.size()] - s[i], v = q - s[i];
        d2 = std::min(d2, len2(v - e * std::clamp(dot(v, e) / len2(e), 0.0f, 1.0f)));
        side = std::max(side, dot(v, unit({e.y, -e.x})));
    }
    return side > 0 ? std::sqrt(d2) : -std::sqrt(d2);
}

// Corners rounded by shrinking the shape and growing it back.
float rounded(const Plate& p, Vec2 q) {
    if (p.round <= 0) return outside(p.p, q);
    const float inner = outside(p.p, q) + p.round;
    if (inner <= 0) return inner - p.round;
    // Outside the shrunk shape: distance to its corner or edge, whichever is nearer.
    float side1 = -1e9f, side2 = -1e9f;
    for (size_t i = 0; i < p.p.size(); ++i) {
        const Vec2 e = p.p[(i + 1) % p.p.size()] - p.p[i];
        const float side = dot(q - p.p[i], unit({e.y, -e.x})) + p.round;
        if (side > side1) { side2 = side1; side1 = side; } else side2 = std::max(side2, side);
    }
    return (side2 > 0 ? std::sqrt(side1 * side1 + side2 * side2) : side1) - p.round;
}

std::vector<Vec2> box(float x0, float y0, float x1, float y1) { return {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}; }
std::vector<Vec2> wheel(Vec2 c, float r, int n) {
    std::vector<Vec2> v;
    for (int i = 0; i < n; ++i) v.push_back(c + polar(kTau * (float(i) + 0.5f) / float(n), r));
    return v;
}

Drawing mirrored(Drawing d) {
    for (Plate& p : d.plates) {
        for (Vec2& v : p.p) v.y = -v.y;
        std::reverse(p.p.begin(), p.p.end());
    }
    for (Groove& g : d.grooves) { g.a.y = -g.a.y; g.b.y = -g.b.y; }
    return d;
}

// The drawings follow the collision shapes in sim/ship.cpp, in the same 40-unit hull space.
Drawing drawing(int sprite) {
    const Drawing inner{{{{{5, 3.6f}, {-1, 11.1f}, {-7, 11.1f}, {-7, 3.6f}}, Paint, 0.7f, 0.9f},
                         {{{5, 3.6f}, {-1, 11.1f}, {-2.3f, 11.1f}, {3.4f, 3.6f}}, PaintLight, 0.25f, 0.4f},
                         {{{0.5f, 5}, {-1.6f, 7.6f}, {-4.6f, 7.6f}, {-4.6f, 5}}, Steel, 0.25f, 0.3f}},
                        {{{-5.6f, 4}, {-5.6f, 11}}, {{0, 9.2f}, {-7, 9.2f}}, {{-1.6f, 5}, {-1.6f, 7.6f}, 0.12f}, {{-3.1f, 5}, {-3.1f, 7.6f}, 0.12f}}};
    const Drawing outer{{{{{-1, 10.9f}, {-6, 19}, {-10, 19}, {-7, 10.9f}}, Paint, 0.5f, 0.8f},
                         {{{-1, 10.9f}, {-6, 19}, {-7, 19}, {-2.3f, 10.9f}}, PaintLight, 0.2f, 0.35f},
                         {{{-6.4f, 17.4f}, {-7.3f, 18.9f}, {-9.6f, 18.9f}, {-9.2f, 17.4f}}, Light, 0.15f, 0.3f}},
                        {{{-3.4f, 13.4f}, {-8, 13.4f}}, {{-5, 16}, {-9, 16}}}};
    const Drawing pylon{{{box(-8, 13.1f, 3.6f, 15.4f), Dark, 0.7f, 0.5f}, {{{3, 13.2f}, {5, 14}, {5, 14.5f}, {3, 15.3f}}, Steel, 0.5f, 0.4f},
                         {box(-6.6f, 13.8f, 2.4f, 14.7f), Steel, 0.35f, 0.25f}},
                        {{{-2, 13.1f}, {-2, 15.4f}}}};
    const Drawing engine{{{{{-6, 3}, {-6, 8}, {-15.4f, 7.5f}, {-15.4f, 3}}, Steel, 1.3f, 1.7f, 0.5f},
                          {{{-7, 4.2f}, {-7, 6.8f}, {-11, 6.6f}, {-11, 4.2f}}, Paint, 0.25f, 0.4f},
                          {{{-15, 3.1f}, {-15, 7.3f}, {-17.4f, 6.9f}, {-17.4f, 3.5f}}, Dark, 0.7f, 0.5f},
                          {{{-16.6f, 3.9f}, {-16.6f, 6.5f}, {-18, 6.3f}, {-18, 4.1f}}, Light, 0.05f, 0.3f}},
                         {{{-12, 3}, {-12, 7.7f}}, {{-13.4f, 3}, {-13.4f, 7.6f}}}};
    switch (sprite) {
    case int(Module::Core):
        return {{{{{-9, -4}, {5.4f, -4}, {9, -2.8f}, {9, 2.8f}, {5.4f, 4}, {-9, 4}}, Paint, 1.1f, 1.5f, 0.4f},
                 {{{-8.4f, -1.9f}, {3, -1.9f}, {3, 1.9f}, {-8.4f, 1.9f}}, PaintLight, 0.5f, 0.6f},
                 {{{0.6f, -1.5f}, {5.8f, -1.35f}, {7.6f, 0}, {5.8f, 1.35f}, {0.6f, 1.5f}}, Glass, 0.7f, 1.2f, 0.5f},
                 {wheel({-5.4f, 0}, 1.25f, 10), Dark, 0.1f, 0.2f}, {wheel({-5.4f, 0}, 0.7f, 10), Light, 0.2f, 0.3f}},
                {{{-2.4f, -4}, {-2.4f, -1.9f}}, {{-2.4f, 4}, {-2.4f, 1.9f}}, {{-7.4f, -3.9f}, {-7.4f, -1.9f}}, {{-7.4f, 3.9f}, {-7.4f, 1.9f}}, {{3, -3.9f}, {3, 3.9f}, 0.12f}}};
    case int(Module::Nose):
        return {{{{{8, -3.7f}, {14.5f, -2.6f}, {20.4f, -0.8f}, {21, 0}, {20.4f, 0.8f}, {14.5f, 2.6f}, {8, 3.7f}}, Paint, 1.0f, 1.6f, 0.3f},
                 {{{17, -1.8f}, {20.4f, -0.8f}, {21, 0}, {20.4f, 0.8f}, {17, 1.8f}}, Dark, 0.1f, 0.3f},
                 {{{9.4f, -3.1f}, {17.4f, -1.9f}, {17.4f, -1.4f}, {9.4f, -2.3f}}, Dark, 0.35f, 0.3f, 0.1f},
                 {{{9.4f, 2.3f}, {17.4f, 1.4f}, {17.4f, 1.9f}, {9.4f, 3.1f}}, Dark, 0.35f, 0.3f, 0.1f},
                 {{{8.6f, -0.9f}, {16, -0.3f}, {16, 0.3f}, {8.6f, 0.9f}}, PaintLight, 0.35f, 0.4f}},
                {{{12, -3}, {12, 3}}}};
    case int(Module::InnerL): return inner;
    case int(Module::InnerR): return mirrored(inner);
    case int(Module::OuterL): return outer;
    case int(Module::OuterR): return mirrored(outer);
    case int(Module::PylonL): return pylon;
    case int(Module::PylonR): return mirrored(pylon);
    case int(Module::EngineL): return engine;
    case int(Module::EngineR): return mirrored(engine);
    case int(Module::SteerFore): {
        Drawing left{{{{{7, 3.4f}, {6.6f, 5.4f}, {3.6f, 7}, {3, 7}, {3, 3.4f}}, Steel, 0.6f, 0.6f},
                      {{{5.4f, 4.4f}, {4.2f, 5.8f}, {3.6f, 5.8f}, {3.6f, 4.4f}}, Paint, 0.2f, 0.3f}}, {}};
        const Drawing right = mirrored(left);
        left.plates.insert(left.plates.end(), right.plates.begin(), right.plates.end());
        return left;
    }
    case int(Module::SteerAft):
        return {{{{{-8.6f, -2.3f}, {-8.6f, 2.3f}, {-16, 1.7f}, {-16, -1.7f}}, Steel, 0.7f, 0.9f},
                 {{{-9, -0.6f}, {-9, 0.6f}, {-15.6f, 0.45f}, {-15.6f, -0.45f}}, Paint, 1.2f, 0.5f, 0.1f}},
                {{{-12.5f, -2}, {-12.5f, 2}}}};
    case kFinL:
    case kFinR: {
        Drawing d{{{{{7, 3.0f}, {6.6f, 5.6f}, {3.4f, 7.4f}, {2.6f, 7.4f}, {3, 3.0f}}, Steel, 0.6f, 0.6f}, {{{5.6f, 4.2f}, {4.2f, 6.2f}, {3.5f, 6.2f}, {3.5f, 4.2f}}, Paint, 0.2f, 0.3f}}, {}};
        return sprite == kFinL ? d : mirrored(d);
    }
    case kFlapL:
    case kFlapR: {
        Drawing d{{{{{-4.5f, 4.4f}, {-4.5f, 10.7f}, {-8.6f, 10.7f}, {-8.6f, 4.4f}}, Paint, 0.4f, 0.5f}, {box(-8.5f, 4.7f, -7.7f, 10.4f), Steel, 0.2f, 0.3f}}, {{{-8.6f, 6.6f}, {-5, 6.6f}}, {{-8.6f, 8.7f}, {-5, 8.7f}}}};
        return sprite == kFlapL ? d : mirrored(d);
    }
    case kMissile:
        return {{{{{-5.5f, -2.2f}, {-3.2f, -0.8f}, {-3.2f, 0.8f}, {-5.5f, 2.2f}}, Dark, 0.3f, 0.3f, 0.1f},
                 {{{-6, -0.95f}, {3.6f, -0.95f}, {6, -0.15f}, {6, 0.15f}, {3.6f, 0.95f}, {-6, 0.95f}}, PaintLight, 0.9f, 0.9f, 0.1f},
                 {{{3.2f, -1}, {6, -0.15f}, {6, 0.15f}, {3.2f, 1}}, Red, 0.1f, 0.2f, 0}, {box(-1.6f, -1, -0.8f, 1), Paint, 0.05f, 0.1f, 0}},
                {}};
    case kMine: {
        Drawing d{{{wheel({}, 7.4f, 8), Dark, 1.0f, 1.2f, 0.4f}, {wheel({}, 5.4f, 16), Paint, 0.8f, 1.4f}, {wheel({}, 3.2f, 16), Steel, 0.3f, 0.5f}, {wheel({}, 2.1f, 16), Light, 0.5f, 1.2f}}, {}};
        for (int i = 0; i < 8; ++i) d.plates.push_back({wheel(polar(kTau * float(i) / 8, 6.3f), 0.7f, 8), Steel, 0.6f, 0.4f, 0});
        return d;
    }
    case kSingularity:
    case kLance:
    case kTamer:
    case kEmp: { // round, where the ordinary packs are square
        Drawing d{{{wheel({}, 10.5f, 20), Dark, 1.2f, 1.2f, 0.2f}, {wheel({}, 9.2f, 20), Steel, 0.3f, 0.4f, 0.1f}, {wheel({}, 8.1f, 20), Dark, 0.1f, 0.3f, 0.1f}}, {}};
        if (sprite == kSingularity) {
            for (int i = 0; i < 6; ++i) { const Vec2 a = polar(kTau * float(i) / 6, 5.6f), b = polar(kTau * float(i) / 6 + 0.75f, 5.0f), c = polar(kTau * float(i) / 6 + 0.1f, 3.9f); d.plates.push_back({{a, b, c}, Light, 0.4f, 0.5f, 0.1f}); }
            d.plates.push_back({wheel({}, 1.9f, 14), Light, 0.4f, 0.8f});
        } else if (sprite == kLance) {
            d.plates.push_back({{{-6.4f, -0.9f}, {3, -0.9f}, {6.8f, 0}, {3, 0.9f}, {-6.4f, 0.9f}}, Light, 0.4f, 0.6f, 0});
            for (float y : {-3.4f, 3.4f}) d.plates.push_back({box(-3.5f, y - 0.5f, 1.5f, y + 0.5f), Light, 0.3f, 0.3f, 0.1f});
        } else if (sprite == kTamer) {
            d.plates.push_back({wheel({2.6f, 0}, 3.0f, 7), Light, 0.6f, 1.2f});
            for (float y : {-3.6f, 0.0f, 3.6f}) d.plates.push_back({box(-6.2f + std::abs(y) * 0.3f, y - 0.5f, -2.0f + std::abs(y) * 0.5f, y + 0.5f), Light, 0.3f, 0.3f, 0.1f});
        } else { // a bolt, in two convex halves
            d.plates.push_back({{{-3.4f, -0.8f}, {1.8f, -0.8f}, {2.6f, 6.4f}}, Light, 0.4f, 0.5f, 0.1f});
            d.plates.push_back({{{-2.6f, -6.4f}, {3.4f, 0.8f}, {-1.8f, 0.8f}}, Light, 0.4f, 0.5f, 0.1f});
        }
        return d;
    }
    case kRepair:
    case kAmmo: {
        Drawing d{{{box(-9, -9, 9, 9), Dark, 1.2f, 1.2f, 1.6f}, {box(-7.6f, -7.6f, 7.6f, 7.6f), Steel, 0.2f, 0.4f, 1.2f}, {box(-6.6f, -6.6f, 6.6f, 6.6f), Dark, 0.1f, 0.3f, 1.0f}}, {}};
        if (sprite == kRepair) {
            d.plates.push_back({box(-4.8f, -1.5f, 4.8f, 1.5f), Light, 0.4f, 0.5f, 0.3f});
            d.plates.push_back({box(-1.5f, -4.8f, 1.5f, 4.8f), Light, 0.4f, 0.5f, 0.3f});
        } else {
            for (float x : {-4.0f, 0.0f, 4.0f}) d.plates.push_back({{{x - 1.1f, -4.6f}, {x + 1.1f, -4.6f}, {x + 1.1f, 2.6f}, {x, 4.8f}, {x - 1.1f, 2.6f}}, Light, 0.5f, 0.6f, 0.1f});
        }
        return d;
    }
    }
    return {};
}

uint8_t byte(float v) { return uint8_t(std::clamp(v, 0.0f, 1.0f) * 255 + 0.5f); }

} // namespace

Atlas paint_atlas() {
    constexpr int kW = 1024, kH = 1024, kPad = 6;
    Atlas a;
    a.colour = {kW, kH, std::vector<uint8_t>(size_t(kW * kH * 4), 0)};
    a.relief = {kW, kH, std::vector<uint8_t>(size_t(kW * kH * 4), 0)};
    for (size_t i = 0; i < a.relief.px.size(); i += 4) a.relief.px[i] = a.relief.px[i + 1] = 128;

    int x0 = 0, y0 = 0, shelf = 0;
    for (int s = 0; s < kSprites; ++s) {
        const Drawing d = drawing(s);
        const bool hull = s < kMissile || (s >= kFinL && s <= kFlapR);
        const float kDensity = hull || s == kMissile ? 14 : 8; // pixels per unit
        const float scale = hull ? tune::kShipScale : 1.0f;
        Vec2 lo{1e9f, 1e9f}, hi{-1e9f, -1e9f};
        for (auto& p : d.plates)
            for (Vec2 v : p.p) { lo = {std::min(lo.x, v.x), std::min(lo.y, v.y)}; hi = {std::max(hi.x, v.x), std::max(hi.y, v.y)}; }
        const float margin = float(kPad) / kDensity;
        lo -= {margin, margin};
        const int w = int(std::ceil((hi.x - lo.x + margin) * kDensity)), h = int(std::ceil((hi.y - lo.y + margin) * kDensity));
        if (x0 + w > kW) { x0 = 0; y0 += shelf; shelf = 0; }
        shelf = std::max(shelf, h);

        // Heights with a one pixel rim, so the slope is known everywhere.
        std::vector<float> height(size_t((w + 2) * (h + 2)));
        for (int y = -1; y <= h; ++y)
            for (int x = -1; x <= w; ++x) {
                const Vec2 q = lo + Vec2{float(x) + 0.5f, float(y) + 0.5f} / kDensity;
                float top = 0, cover = 1e9f, nearest = 1e9f;
                Finish finish = Dark;
                bool in = false;
                for (auto& p : d.plates) {
                    const float dist = rounded(p, q);
                    cover = std::min(cover, dist);
                    if (dist < 0) { finish = p.finish; in = true; top += p.rise * std::sin(std::min(1.0f, -dist / p.bevel) * kPi / 2); }
                    else if (!in && dist < nearest) { nearest = dist; finish = p.finish; } // colour past the rim, for clean edges
                }
                float shade = 1;
                for (auto& g : d.grooves) {
                    Vec2 e = g.b - g.a, v = q - g.a;
                    float dist = len(v - e * std::clamp(dot(v, e) / len2(e), 0.0f, 1.0f));
                    float cut = 1 - std::clamp(dist / g.width, 0.0f, 1.0f);
                    top -= cut * 0.22f;
                    shade -= cut * 0.45f;
                }
                height[size_t((y + 1) * (w + 2) + x + 1)] = top;
                if (x < 0 || y < 0 || x >= w || y >= h || x0 + x >= kW || y0 + y >= kH) continue;
                const size_t i = size_t(((y0 + y) * kW + x0 + x) * 4);
                const Look& k = kLook[finish];
                a.colour.px[i] = byte(k.r * shade);
                a.colour.px[i + 1] = byte(k.g * shade);
                a.colour.px[i + 2] = byte(k.b * shade);
                a.colour.px[i + 3] = byte(0.5f - cover * kDensity * 0.7f);
                a.relief.px[i + 2] = byte(k.paint);
                a.relief.px[i + 3] = byte(k.glow);
            }
        for (int y = 0; y < h && y0 + y < kH; ++y)
            for (int x = 0; x < w && x0 + x < kW; ++x) {
                auto at = [&](int i, int j) { return height[size_t((y + j + 1) * (w + 2) + x + i + 1)]; };
                Vec2 slope{(at(-1, 0) - at(1, 0)) * kDensity / 2, (at(0, -1) - at(0, 1)) * kDensity / 2};
                slope = slope / std::sqrt(1 + len2(slope));
                const size_t i = size_t(((y0 + y) * kW + x0 + x) * 4);
                a.relief.px[i] = byte(slope.x * 0.5f + 0.5f);
                a.relief.px[i + 1] = byte(slope.y * 0.5f + 0.5f);
            }
        a.cell[size_t(s)] = {float(x0) / kW, float(y0) / kH, float(x0 + w) / kW, float(y0 + h) / kH, lo * scale, (lo + Vec2{float(w), float(h)} / kDensity) * scale};
        x0 += w;
    }
    return a;
}

namespace {

// Smooth value noise over the unit square that tiles.
auto value_noise(Rng& rng, int cells) {
    std::vector<float> grid(size_t(cells * cells));
    for (float& v : grid) v = rng.uniform();
    return [grid, cells](float x, float y) {
        x = (x - std::floor(x)) * float(cells);
        y = (y - std::floor(y)) * float(cells);
        const int i = int(x), j = int(y);
        auto ease = [](float t) { return t * t * t * (t * (t * 6 - 15) + 10); };
        const float u = ease(x - float(i)), v = ease(y - float(j));
        auto g = [&](int a, int b) { return grid[size_t(((j + b) % cells) * cells + (i + a) % cells)]; };
        return (g(0, 0) * (1 - u) + g(1, 0) * u) * (1 - v) + (g(0, 1) * (1 - u) + g(1, 1) * u) * v;
    };
}

} // namespace

Image make_bumps() {
    constexpr int n = 512;
    constexpr float kTile = 110; // arena units across, see kRockFragment
    Rng rng(77);
    auto lumps = value_noise(rng, 7), knobs = value_noise(rng, 17), grit = value_noise(rng, 47);
    auto ridge0 = value_noise(rng, 6), ridge1 = value_noise(rng, 8), ridge2 = value_noise(rng, 11), bend = value_noise(rng, 5), twist = value_noise(rng, 9);
    std::vector<float> stone(size_t(n * n)), ice(size_t(n * n)); // heights in arena units
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const float u = float(x) / n, v = float(y) / n;
            // Bent and slanted (by whole turns, so it still tiles), or the noise's square grid would show.
            const float p = u + 0.22f * (bend(u, v) - 0.5f) + 0.05f * (twist(v, u) - 0.5f), q = v + 0.22f * (bend(v, u + 0.5f) - 0.5f) + 0.05f * (twist(u, v) - 0.5f);
            stone[size_t(y * n + x)] = 5.5f * lumps(u, v) + 1.6f * knobs(u, v) + 0.45f * grit(u, v);
            auto fold = [](float t) { t = 1 - std::abs(2 * t - 1); return t * t; }; // sharp crests
            ice[size_t(y * n + x)] = 5.0f * fold(ridge0(p, q)) + 2.6f * fold(ridge1(p + q, q - p)) * (0.4f + bend(q, p)) + 0.8f * fold(ridge2(2 * p + q, q - p));
        }
    // Impacts, large ones first so that small ones scar them: a bowl, a raised rim, a skirt of rubble.
    auto strike = [&](std::vector<float>& h, float radius, float depth, float rim) {
        const int cx = rng.below(n), cy = rng.below(n), reach = int(radius * 1.7f * n / kTile) + 1;
        float level = 0;
        const int ring = int(radius * n / kTile);
        for (int k = 0; k < 8; ++k) level += h[size_t(((cy + int(float(ring) * std::sin(float(k) * kPi / 4)) + n) % n) * n + (cx + int(float(ring) * std::cos(float(k) * kPi / 4)) + n) % n)] / 8;
        for (int j = -reach; j <= reach; ++j)
            for (int i2 = -reach; i2 <= reach; ++i2) {
                const float d = std::sqrt(float(i2 * i2 + j * j)) * kTile / n / radius;
                if (d > 1.7f) continue;
                float& at = h[size_t(((cy + j + n) % n) * n + (cx + i2 + n) % n)];
                const float edge = std::exp(-(d - 1) * (d - 1) * 28) * rim;
                if (d < 1) at += (level - depth * (1 - d * d) - at) * std::min(1.0f, (1 - d) * 5); // flatten what was there
                at += edge;
            }
    };
    for (int k = 0; k < 74; ++k) {
        const float radius = 8.5f * std::pow(0.17f, float(k) / 73) * rng.range(0.8f, 1.2f);
        strike(stone, radius, radius * 0.42f, radius * 0.17f);
    }
    for (int k = 0; k < 26; ++k) { const float radius = rng.range(1.2f, 4.0f); strike(ice, radius, radius * 0.5f, radius * 0.06f); }

    Image out{n, n, std::vector<uint8_t>(size_t(n * n * 4))};
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const size_t i = size_t((y * n + x) * 4);
            auto slope = [&](const std::vector<float>& h, size_t channel) {
                auto at = [&](int a, int b) { return h[size_t(((y + b + n) % n) * n + (x + a + n) % n)]; };
                Vec2 s{(at(-1, 0) - at(1, 0)) * n / kTile / 2, (at(0, -1) - at(0, 1)) * n / kTile / 2};
                s = s / std::sqrt(1 + len2(s));
                out.px[i + channel] = byte(s.x * 0.5f + 0.5f);
                out.px[i + channel + 1] = byte(s.y * 0.5f + 0.5f);
            };
            slope(stone, 0);
            slope(ice, 2);
        }
    return out;
}

Image make_noise() {
    constexpr int n = 256;
    Rng rng(20);
    auto layer = [&](int cells) { return value_noise(rng, cells); };
    auto l0 = layer(8), l1 = layer(16), l2 = layer(32), l3 = layer(64), r0 = layer(8), r1 = layer(16), r2 = layer(32);
    std::vector<float> lump(size_t(n * n)), ridge(size_t(n * n));
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const float u = float(x) / n, v = float(y) / n;
            lump[size_t(y * n + x)] = l0(u, v) * 0.48f + l1(u, v) * 0.27f + l2(u, v) * 0.16f + l3(u, v) * 0.09f;
            auto fold = [](float t) { return 1 - std::abs(2 * t - 1); };
            ridge[size_t(y * n + x)] = fold(r0(u, v)) * 0.55f + fold(r1(u, v)) * 0.3f + fold(r2(u, v)) * 0.15f;
        }
    Image out{n, n, std::vector<uint8_t>(size_t(n * n * 4))};
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            auto at = [&](int i, int j) { return lump[size_t(((y + j + n) % n) * n + (x + i + n) % n)]; };
            const size_t i = size_t((y * n + x) * 4);
            out.px[i] = byte(0.5f + (at(-1, 0) - at(1, 0)) * 7);
            out.px[i + 1] = byte(0.5f + (at(0, -1) - at(0, 1)) * 7);
            out.px[i + 2] = byte(std::clamp((at(0, 0) - 0.5f) * 1.7f + 0.5f, 0.0f, 1.0f));
            out.px[i + 3] = byte(ridge[size_t(y * n + x)]);
        }
    return out;
}

// --- text -----------------------------------------------------------------------------------

uint32_t next_char(std::string_view& s) {
    const auto c = static_cast<unsigned char>(s[0]);
    int extra = c < 0x80 ? 0 : (c & 0xe0) == 0xc0 ? 1 : (c & 0xf0) == 0xe0 ? 2 : (c & 0xf8) == 0xf0 ? 3 : -1;
    uint32_t code = extra == 0 ? c : extra == 1 ? c & 0x1fu : 0x100u;
    if (extra < 0 || size_t(extra) >= s.size()) { s.remove_prefix(1); return '?'; }
    if (extra == 1) code = code << 6 | (static_cast<unsigned char>(s[1]) & 0x3fu);
    s.remove_prefix(size_t(extra) + 1);
    return code < 256 ? code : '?';
}

float Font::width(std::string_view s) const {
    float w = 0;
    while (!s.empty()) w += glyph[next_char(s)].advance;
    return w;
}

Font make_font() {
    constexpr int kSize = 1024, kPad = 7;
    constexpr float kPixels = 56;
    Font f;
    f.distance = {kSize, kSize / 2, std::vector<uint8_t>(size_t(kSize * kSize / 2 * 4), 0)};
    stbtt_fontinfo info;
    if (!stbtt_InitFont(&info, rajdhani_ttf, 0)) return f;
    // Sizes are given as the height of capitals, which is what layouts care about.
    int x0 = 0, y0 = 0, x1 = 0, y1 = 1;
    stbtt_GetCodepointBox(&info, 'H', &x0, &y0, &x1, &y1);
    const float scale = kPixels / float(y1) * 0.7f, cap = kPixels * 0.7f;
    int px = 0, py = 0, shelf = 0;
    for (int c = 32; c < 256; ++c) {
        if (c > 126 && c < 160) continue;
        Font::Glyph& g = f.glyph[size_t(c)];
        int advance, bearing, w = 0, h = 0, ox = 0, oy = 0;
        stbtt_GetCodepointHMetrics(&info, c, &advance, &bearing);
        g.advance = float(advance) * scale / cap;
        unsigned char* bits = stbtt_GetCodepointSDF(&info, scale, c, kPad, 128, 128.0f / kPad, &w, &h, &ox, &oy);
        if (!bits) continue;
        if (px + w > f.distance.w) { px = 0; py += shelf; shelf = 0; }
        if (py + h <= f.distance.h) {
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                    for (size_t k = 0; k < 4; ++k) f.distance.px[size_t(((py + y) * f.distance.w + px + x) * 4) + k] = bits[y * w + x];
            g = {float(px) / float(f.distance.w), float(py) / float(f.distance.h), float(px + w) / float(f.distance.w), float(py + h) / float(f.distance.h),
                 float(ox) / cap, float(oy) / cap + 1, float(w) / cap, float(h) / cap, g.advance};
        }
        px += w;
        shelf = std::max(shelf, h);
        stbtt_FreeSDF(bits, nullptr);
    }
    return f;
}

} // namespace render
