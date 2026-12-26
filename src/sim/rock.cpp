// SPDX-License-Identifier: MIT
#include "rock.hpp"

namespace sim {

Comet Comet::make(Rock kind, Vec2 pos, Vec2 vel, float radius, uint32_t shape) {
    Rng rng(shape);
    Outline o;
    // Corners on a slightly squashed circle are always convex, however unevenly they are spaced.
    const int n = 9 + rng.below(3);
    const float squash = rng.range(0.82f, 0.98f), lean = rng.range(0, kPi);
    for (int i = 0; i < n; ++i) {
        Vec2 v = polar(kTau * (float(i) + rng.range(-0.32f, 0.32f)) / float(n));
        o.add(Rot(lean).to_world({v.x, v.y * squash}));
    }
    const float scale = radius / std::sqrt(area(o.points()) / kPi);
    for (Vec2& v : o.p) v *= scale;

    Comet c;
    c.rock = kind;
    c.pos = pos;
    c.vel = vel;
    c.shape = shape;
    c.tone = rng.range(-1, 1);
    c.grain = {rng.range(0, 999), rng.range(0, 999)};
    c.set_outline(o);
    c.pos = wrap(pos);
    c.hp = c.toughness();
    return c;
}

void Comet::set_outline(const Outline& o) {
    outline = o;
    const Vec2 middle = centroid(o.points());
    reach = 0;
    for (int i = 0; i < o.n; ++i) {
        outline.p[size_t(i)] -= middle;
        reach = std::max(reach, len(outline.p[size_t(i)]));
    }
    radius = std::sqrt(area(outline.points()) / kPi);
    pos = wrap(pos + Rot(angle).to_world(middle));
}

void Comet::push(Vec2 at, Vec2 impulse) {
    const float m = mass();
    vel += impulse / m;
    // Moment of inertia of a disc with the same area.
    spin = std::clamp(spin + cross(delta(pos, at), impulse) / (0.5f * m * radius * radius), -tune::kRockMaxSpin, tune::kRockMaxSpin);
}

void Comet::stretch(Vec2 axis, float along, float across) {
    const Vec2 a = Rot(angle).to_local(axis), b = perp(a);
    reach = 0;
    for (int i = 0; i < outline.n; ++i) {
        Vec2& v = outline.p[size_t(i)];
        v = a * (dot(v, a) * along) + b * (dot(v, b) * across);
        reach = std::max(reach, len(v));
    }
    radius *= std::sqrt(along * across);
}

Fracture Comet::fracture() const {
    Fracture f;
    f.piece[0] = outline;
    f.pieces = 1;
    if (!breakable()) return f;
    Rng rng(shape ^ 0x5eaf00du);
    const int wanted = size() == 2 ? 3 + rng.below(2) : 2 + rng.below(2);
    while (f.pieces < wanted) {
        // Halve the largest piece across its longer side, near the middle: no slivers.
        int big = 0;
        for (int i = 1; i < f.pieces; ++i)
            if (area(f.piece[size_t(i)].points()) > area(f.piece[size_t(big)].points())) big = i;
        const Outline whole = f.piece[size_t(big)];
        const Vec2 mid = centroid(whole.points());
        float xx = 0, xy = 0, yy = 0;
        for (Vec2 v : whole.points()) { v -= mid; xx += v.x * v.x; xy += v.x * v.y; yy += v.y * v.y; }
        const float along = 0.5f * std::atan2(2 * xy, xx - yy);
        const Vec2 dir = polar(along + kPi / 2 + rng.range(-0.55f, 0.55f));
        const Vec2 at = mid + polar(along, radius * rng.range(-0.12f, 0.12f));
        const auto seam = uint8_t(1 + rng.below(255));
        const Cut c = cut(whole, at, dir, seam);
        if (c.left.n < 3 || c.right.n < 3) break;
        f.piece[size_t(big)] = c.left;
        f.piece[size_t(f.pieces++)] = c.right;
        f.seam[size_t(f.seams++)] = {c.from, c.to, seam};
    }
    return f;
}

namespace {

// A line's jags: points at uneven distances along it, each a little off to one side.
struct Jags {
    Vec2 dir, side;
    uint32_t seed;
    float size;
    Jags(Vec2 from, Vec2 to, uint8_t seam) : seed(seam), size(seam ? 1.9f : 0.75f) {
        dir = unit(to - from);
        if (dir.x < 0 || (dir.x == 0 && dir.y < 0)) dir = -dir; // the same seen from either side
        side = perp(dir);
    }
    static constexpr float kStep = 4.4f;
    float random(int k, uint32_t salt) const {
        uint32_t h = uint32_t(k) * 0x9e3779b1u ^ (seed + salt) * 0x85ebca77u;
        h = (h ^ (h >> 15)) * 0x2c1b3c6du;
        h = (h ^ (h >> 12)) * 0x297a2d39u;
        return float((h ^ (h >> 15)) >> 8) / 16777216.0f;
    }
    float place(int k) const { return (float(k) + 0.62f * random(k, 1)) * kStep; }
    float height(int k) const { return (2 * random(k, 2) - 1) * size; }
    float at(float s) const {
        int k = int(std::floor(s / kStep));
        if (place(k) > s) --k;
        const float a = place(k), b = place(k + 1);
        return height(k) + (height(k + 1) - height(k)) * (s - a) / (b - a);
    }
    // Adds the bends strictly between two points of the line, in order.
    void between(Vec2 from, Vec2 to, Vec2 grain, std::vector<Vec2>& out) const {
        const float s0 = dot(from + grain, dir), s1 = dot(to + grain, dir), lo = std::min(s0, s1), hi = std::max(s0, s1);
        const int k0 = int(std::floor(lo / kStep)) - 1, k1 = int(std::floor(hi / kStep)) + 1;
        for (int i = 0; i <= k1 - k0; ++i) {
            const int k = s1 > s0 ? k0 + i : k1 - i;
            const float s = place(k);
            if (s > lo + 0.4f && s < hi - 0.4f) out.push_back(from + (to - from) * ((s - s0) / (s1 - s0)) + side * height(k));
        }
    }
};

} // namespace

std::vector<Vec2> Comet::jagged() const {
    std::vector<Vec2> out;
    for (int i = 0; i < outline.n; ++i) {
        const int before = (i + outline.n - 1) % outline.n, after = (i + 1) % outline.n;
        const Vec2 a = outline.p[size_t(before)], p = outline.p[size_t(i)], b = outline.p[size_t(after)];
        const Jags in(a, p, outline.edge[size_t(before)]), on(p, b, outline.edge[size_t(i)]);
        out.push_back(p + in.side * in.at(dot(p + grain, in.dir)) + on.side * on.at(dot(p + grain, on.dir)));
        on.between(p, b, grain, out);
    }
    return out;
}

std::vector<Vec2> Comet::jagged(Vec2 from, Vec2 to, uint8_t seam) const {
    const Jags j(from, to, seam);
    std::vector<Vec2> out{from + j.side * j.at(dot(from + grain, j.dir))};
    j.between(from, to, grain, out);
    out.push_back(to + j.side * j.at(dot(to + grain, j.dir)));
    return out;
}

Outline Comet::turned() const {
    Outline o;
    const Rot r(angle);
    for (Vec2 v : outline.points()) o.add(r.to_world(v));
    return o;
}

std::optional<float> Comet::hit(Vec2 from, Vec2 motion) const {
    const Vec2 a = delta(pos, from);
    const float dd = len2(motion), t = dd > 0 ? std::clamp(-dot(a, motion) / dd, 0.0f, 1.0f) : 0.0f;
    if (len2(a + motion * t) > reach * reach) return std::nullopt;
    const Rot r(angle);
    return enter(outline.points(), r.to_local(a), r.to_local(motion));
}

} // namespace sim
