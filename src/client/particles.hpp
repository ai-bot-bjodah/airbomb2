// SPDX-License-Identifier: MIT
#pragma once
#include "render/renderer.hpp"

namespace client {

using render::Colour;
using render::Puff;

struct Puffs { // how to emit one particle
    Puff kind = Puff::Glow;
    float life = 1, size = 1, drag = 1, grow = 0; // grow: size gained per second
    Colour colour;
};

// Cosmetic only. Stored as separate arrays so the update vectorizes (about 3x faster than an
// array of structs). GCC honours __restrict only on parameters, hence the static kernel.
class Particles {
public:
    static constexpr size_t kMax = 20000;

    void add(sim::Vec2 p, sim::Vec2 v, const Puffs& e, float seed = 0) {
        if (count() >= kMax) return;
        x.push_back(p.x); y.push_back(p.y); vx.push_back(v.x); vy.push_back(v.y);
        left.push_back(e.life); fade.push_back(1 / e.life); size.push_back(e.size); grow.push_back(e.grow); drag.push_back(e.drag);
        r.push_back(e.colour.r); g.push_back(e.colour.g); b.push_back(e.colour.b); a.push_back(e.colour.a);
        seed_.push_back(seed);
        kind.push_back(e.kind);
    }
    void step(float dt) {
        move(count(), dt, x.data(), y.data(), vx.data(), vy.data(), left.data(), size.data(), drag.data(), grow.data());
        for (size_t i = 0; i < count();) if (left[i] <= 0) remove(i); else ++i;
    }
    void clear() { each([](auto& v) { v.clear(); }); }
    size_t count() const { return x.size(); }

    std::vector<float> x, y, vx, vy, left, fade, size, grow, drag, r, g, b, a, seed_;
    std::vector<Puff> kind;

private:
    static void move(size_t n, float dt, float* __restrict px, float* __restrict py, float* __restrict pvx, float* __restrict pvy,
                     float* __restrict life, float* __restrict sz, const float* __restrict dr, const float* __restrict gr) {
        for (size_t i = 0; i < n; ++i) {
            float k = 1 - dr[i] * dt;
            pvx[i] *= k;
            pvy[i] *= k;
            px[i] += pvx[i] * dt; // wrapped when drawn
            py[i] += pvy[i] * dt;
            sz[i] += gr[i] * dt;
            life[i] -= dt;
        }
    }
    void remove(size_t i) { each([i](auto& v) { v[i] = v.back(); v.pop_back(); }); }
    template <class F> void each(F f) {
        for (auto* v : {&x, &y, &vx, &vy, &left, &fade, &size, &grow, &drag, &r, &g, &b, &a, &seed_}) f(*v);
        f(kind);
    }
};

} // namespace client
