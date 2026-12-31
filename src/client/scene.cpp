// SPDX-License-Identifier: MIT
#include "scene.hpp"
#include <cstdio>

namespace client {
using namespace sim;
using render::Align;
using render::Renderer;

namespace {

constexpr Module kDrawOrder[] = {Module::PylonL, Module::PylonR, Module::OuterL, Module::OuterR, Module::SteerAft, Module::EngineL, Module::EngineR,
                                 Module::InnerL, Module::InnerR, Module::SteerFore, Module::Nose, Module::Core};
constexpr float kS = tune::kShipScale;
constexpr float kShieldRadius = 25;
constexpr Colour kEngine{0.35f, 0.6f, 1.0f, 1}, kBoost{0.6f, 0.8f, 1.0f, 1}, kFire{1.0f, 0.42f, 0.10f, 1}, kHot{1.0f, 0.78f, 0.45f, 1};
constexpr Colour kIce{0.45f, 0.75f, 1.0f, 1}, kRepairGreen{0.25f, 1.0f, 0.45f, 1}, kAmmoAmber{1.0f, 0.65f, 0.15f, 1};

// Interface position of a point in the arena, for every copy that is visible.
template <class F> void on_screen(bool walls, Vec2 p, float reach, F f) {
    if (!walls) p = wrap(p);
    const float x = p.x + kArenaW / 2, y = render::kHudH + kArenaH / 2 - p.y;
    if (walls) { f(x, y); return; }
    for (int i = x > kArenaW - reach ? -1 : 0; i <= (x < reach ? 1 : 0); ++i)
        for (int j = y > render::kViewH - reach ? -1 : 0; j <= (y < render::kHudH + reach ? 1 : 0); ++j)
            f(x + float(i) * kArenaW, y + float(j) * kArenaH);
}

constexpr const char* kSpecialName[] = {"", "SINGULARITY", "LANCE", "COMET TAMER", "EMP"};
Colour special_colour(Special s) {
    static constexpr Colour c[] = {{1, 1, 1, 1}, {0.66f, 0.30f, 1, 1}, {1, 0.20f, 0.42f, 1}, {1, 0.86f, 0.62f, 1}, {0.25f, 0.72f, 1, 1}};
    return c[size_t(s)];
}

float fuse_blink(float age) { const float t = age / tune::kMineFuse; return std::fmod(t * t * 9, 1.0f) < 0.5f ? 1.0f : 0.0f; }

} // namespace

Colour team_colour(int team) {
    static constexpr Colour c[8] = {{0.16f, 0.50f, 1, 1}, {1, 0.27f, 0.13f, 1}, {0.28f, 0.85f, 0.30f, 1}, {1, 0.76f, 0.12f, 1},
                                    {0.70f, 0.32f, 1, 1}, {0.10f, 0.85f, 0.80f, 1}, {1, 0.38f, 0.68f, 1}, {0.85f, 0.85f, 0.88f, 1}};
    return c[team & 7];
}

// Far from the two sides' blue and red, and from each other.
Colour accent_colour(int mate) {
    static constexpr Colour c[4] = {{1, 0.86f, 0.10f, 1}, {1, 0.30f, 0.95f, 1}, {0.25f, 1, 0.50f, 1}, {0.95f, 0.95f, 1, 1}};
    return c[mate & 3];
}

Colour Scene::trim(const Ship& s) const {
    const int mate = s.id >= 0 ? mate_[size_t(s.id)] : -1;
    return mate < 0 ? team_colour(s.team) : accent_colour(mate);
}

void Scene::reset(Renderer& r, const Match& m) {
    fx_.clear();
    flashes_.clear();
    rays_.clear();
    sinking_.clear();
    ships_before_ = {};
    shield_hit_ = {};
    rocks_before_.clear();
    shake_ = feast_ = 0;
    walls_ = m.world().config().walls;
    // Every round gets its own patch of sky.
    static constexpr Colour skies[][2] = {{{0.20f, 0.38f, 1.0f, 1}, {0.75f, 0.22f, 0.60f, 1}}, {{0.10f, 0.65f, 0.70f, 1}, {0.25f, 0.25f, 0.95f, 1}},
                                          {{0.85f, 0.32f, 0.16f, 1}, {0.45f, 0.15f, 0.70f, 1}}, {{0.45f, 0.30f, 1.0f, 1}, {0.10f, 0.50f, 0.85f, 1}},
                                          {{0.22f, 0.62f, 0.36f, 1}, {0.15f, 0.35f, 0.90f, 1}}};
    const uint32_t seed = uint32_t(m.world().config().seed);
    const auto& s = skies[seed % 5];
    r.sky(seed, s[0], s[1]);
}

// --- effects --------------------------------------------------------------------------------

void Scene::tick(const World& w) {
    clock_ += tune::kDt;
    shake_ *= 0.88f;
    feast_ *= 1 - 1.9f * tune::kDt;
    auto any = [&] { return polar(rng_.range(-kPi, kPi)); };
    auto spray = [&](Vec2 at, Vec2 base, int n, float speed, Puffs p) {
        const float life = p.life, size = p.size;
        for (int i = 0; i < n; ++i) {
            p.life = life * rng_.range(0.4f, 1.1f);
            p.size = size * rng_.range(0.6f, 1.3f);
            fx_.add(at, base + any() * (speed * std::sqrt(rng_.uniform())), p, rng_.uniform());
        }
    };
    const Puffs sparks{Puff::Spark, 0.45f, 0.9f, 2.0f, 0, render::bright(kHot, 3)}, embers{Puff::Spark, 1.0f, 0.8f, 1.2f, 0, render::bright(kFire, 3)};
    const Puffs smoke{Puff::Smoke, 1.3f, 4, 1.3f, 8, {0.24f, 0.235f, 0.24f, 0.40f}}, dust{Puff::Smoke, 1.5f, 5, 1.0f, 8, {0.42f, 0.33f, 0.27f, 0.5f}};
    const Puffs frost{Puff::Fog, 2.6f, 8, 0.8f, 7, {0.62f, 0.78f, 0.95f, 0.30f}};

    for (const Event& e : w.events) {
        switch (e.type) {
        case EventType::Shot:
            fx_.add(e.pos, e.vel, {Puff::Glow, 0.05f, 7 + 2 * float(std::clamp(e.detail, 1, tune::kMaxGuns)), 0, 0, render::bright(kHot, 2.5f)});
            flash(e.pos, 20, render::bright(kHot, 1.6f), 0.06f);
            break;
        case EventType::Hit:
            spray(e.pos, e.vel * 0.15f, 7 + int(e.size * 2), 190, sparks);
            fx_.add(e.pos, {}, {Puff::Glow, 0.08f, 11 + e.size, 0, 0, render::bright(kHot, 2)});
            break;
        case EventType::Blast: {
            const bool big = e.size > 100;
            const float reach = std::min(e.size, 90.0f);
            spray(e.pos, {}, int(e.size * (big ? 0.7f : 0.8f)), e.size * (big ? 2.4f : 5.0f), {Puff::Spark, 0.8f, big ? 1.8f : 1.1f, 2.6f, 0, render::bright(kFire, 4)});
            for (int i = 0; i < int(reach * 0.45f); ++i) { // fireball that cools into smoke
                const Vec2 out = any() * (reach * std::sqrt(rng_.uniform()));
                const float hot = rng_.uniform();
                fx_.add(e.pos + out * 0.25f, out * 1.7f, {Puff::Glow, rng_.range(0.18f, 0.5f), reach * rng_.range(0.16f, 0.32f), 2.5f, reach * 0.3f, render::bright(render::mix(kFire, kHot, hot), 1.1f)});
                fx_.add(e.pos + out * 0.3f, out * 1.1f, {Puff::Smoke, rng_.range(0.9f, 2.1f), reach * 0.14f, 2.2f, reach * 0.22f, {0.22f, 0.20f, 0.20f, 0.6f}}, hot);
            }
            fx_.add(e.pos, {}, {Puff::Glow, 0.14f, e.size * (big ? 0.9f : 1.1f), 0, 0, render::bright(kHot, big ? 2.2f : 2.6f)});
            fx_.add(e.pos, {}, {Puff::Ring, big ? 0.42f : 0.3f, e.size * 0.2f, 0, e.size * (big ? 2.1f : 3.0f), render::bright(kHot, 0.9f)});
            flash(e.pos, e.size * (big ? 0.55f : 0.9f), render::bright(kHot, big ? 7.0f : 5.0f), big ? 0.7f : 0.45f);
            shake_ = std::min(11.0f, shake_ + e.size * 0.05f);
            break;
        }
        case EventType::ModuleLost:
            spray(e.pos, e.vel * 0.5f, 16, 150, embers);
            spray(e.pos, e.vel * 0.4f, 5, 30, smoke);
            flash(e.pos, 30, render::bright(kFire, 2.5f), 0.25f);
            break;
        case EventType::ShipLost:
            spray(e.pos, e.vel * 0.4f, 110, 320, {Puff::Spark, 1.3f, 1.4f, 1.6f, 0, render::bright(kFire, 4)});
            fx_.add(e.pos, {}, {Puff::Ring, 0.5f, 10, 0, 330, render::bright(kBoost, 1.2f)});
            flash(e.pos, 110, render::bright(kHot, 8), 0.9f);
            shake_ = 11;
            break;
        case EventType::CometHit: spray(e.pos, e.vel, 4 + int(std::min(e.size, 12.0f) * 1.5f), 110, {Puff::Spark, 0.4f, 0.8f, 2, 0, render::bright(kIce, 1.6f)}); break;
        case EventType::CometBreak:
            for (int i = 0; i < int(e.size * 1.1f); ++i) { // dust from the opening seams, not from one point
                const Vec2 off = any() * (e.size * std::sqrt(rng_.uniform()) * 0.8f);
                const bool ice = e.detail < 10;
                fx_.add(fold(e.pos + off), e.vel + off * rng_.range(0.6f, 2.6f), ice ? frost : dust, rng_.uniform());
                if (i % 2 == 0) fx_.add(fold(e.pos + off), e.vel + off * rng_.range(1.0f, 5.0f), {Puff::Spark, rng_.range(0.3f, 0.8f), 0.8f, 1.2f, 0, ice ? render::bright(kIce, 1.8f) : render::bright(kFire, 1.2f)});
            }
            if (e.detail < 10) flash(e.pos, e.size, render::bright(kIce, 0.8f), 0.25f);
            break;
        case EventType::Swallowed: {
            // e.pos lies just inside the star or hole; effects start at the surface above it.
            const Body* at_body = nullptr;
            Vec2 centre, up{0, 1};
            float radius = 0, best = 1e9f;
            for (const Body& b : w.bodies())
                if (const float d = dist(b.pos, e.pos); d < best) { best = d; at_body = &b; centre = b.pos; radius = b.radius; up = unit(delta(b.pos, e.pos)); }
            if (!at_body) break; // a singularity that has closed by now
            const Vec2 at = fold(centre + up * radius), side = perp(up);
            {
                Sinking k;
                k.hot = e.detail;
                for (size_t i = 0; i < w.bodies().size(); ++i) if (dist(w.bodies()[i].pos, centre) < 1) k.body = int(i);
                k.pos = e.pos;
                k.vel = e.vel;
                if (e.ship >= 0 && ships_before_[size_t(e.ship)].alive) {
                    k.is_ship = true;
                    k.ship = ships_before_[size_t(e.ship)];
                    k.angle = k.ship.angle;
                    k.spin = k.ship.spin;
                    k.size = kShipReach;
                    sinking_.push_back(k);
                } else if (e.rock) {
                    for (const Comet& c : rocks_before_)
                        if (c.id == e.rock) { k.rock = c; k.angle = c.angle; k.spin = c.spin; k.size = c.reach; sinking_.push_back(k); break; }
                }
            }
            const float k = std::clamp(e.size / 30, 0.15f, 1.3f);
            if (e.detail) { // a star: a column of flame bursts out where it went in
                for (int i = 0; i < int(5 + 16 * k); ++i) {
                    const float spread = rng_.gauss() * 0.45f, push = rng_.range(15, 130) * (0.5f + 0.7f * k);
                    fx_.add(fold(at + side * (spread * radius * 0.6f)), (up + side * spread) * push,
                            {Puff::Glow, rng_.range(0.4f, 1.0f), rng_.range(8, 17) * (0.5f + 0.7f * k), 1.6f, 12 * k, render::bright(render::mix(kFire, kHot, rng_.uniform()), 0.40f)});
                }
                spray(at, up * (90 * k), int(8 + 30 * k), 200, embers);
                fx_.add(at, up * 25, {Puff::Ring, 0.6f, 8, 0, 190 * k, render::bright(kFire, 0.6f)});
                flash(fold(at + up * 14), 40 + 70 * k, render::bright(kHot, 2 + 5 * k), 0.35f + 0.6f * k);
            } else if (e.ship < 0 && !e.rock) {
                cross_horizon(*at_body, up, e.vel, k); // small things go at once; ships and rocks when they have sunk
            }
            if (e.detail && k > 0.4f) shake_ = std::min(11.0f, shake_ + 7 * k);
            break;
        }
        case EventType::Ram: spray(e.pos, e.vel, 14, 200, sparks); break;
        case EventType::FlareDrop: spray(e.pos, e.vel * 0.5f, 16, 100, sparks); break;
        case EventType::Boost:
            spray(e.pos, e.vel * 0.2f, 26, 150, {Puff::Spark, 0.45f, 1.2f, 2, 0, render::bright(kBoost, 2.5f)});
            fx_.add(e.pos, e.vel * 0.3f, {Puff::Ring, 0.3f, 8, 0, 190, render::bright(kBoost, 0.8f)});
            break;
        case EventType::PackTaken: {
            const Colour c = e.detail > 1 ? special_colour(special_in(PackKind(e.detail))) : e.detail ? kAmmoAmber : kRepairGreen;
            spray(e.pos, e.vel * 0.5f, 26, 130, {Puff::Spark, 0.7f, 1.0f, 1.5f, 0, render::bright(c, 2.5f)});
            fx_.add(e.pos, e.vel * 0.5f, {Puff::Ring, 0.45f, 8, 0, 90, render::bright(c, 1.2f)});
            flash(e.pos, 40, render::bright(c, 2), 0.35f);
            break;
        }
        case EventType::PackDrop:
            if (e.size > 0) { // something special
                fx_.add(e.pos, e.vel * 0.3f, {Puff::Ring, 0.8f, 10, 0, 170, {0.8f, 0.8f, 1, 1}});
                flash(e.pos, 70, {2, 2, 2.6f, 1}, 0.6f);
            }
            break;
        case EventType::WellOpen:
            fx_.add(e.pos, {}, {Puff::Ring, 0.5f, 260, 0, -480, render::bright(special_colour(Special::Singularity), 1.0f)}); // falls inwards
            flash(e.pos, 110, render::bright(special_colour(Special::Singularity), 5), 0.6f);
            shake_ = std::min(11.0f, shake_ + 5);
            break;
        case EventType::Beam: {
            rays_.push_back({e.pos, e.vel, 0.4f});
            const Colour c = special_colour(Special::Lance);
            for (float d = 0; d < len(e.vel); d += 9) fx_.add(fold(e.pos + unit(e.vel) * d), any() * rng_.range(5, 45), {Puff::Spark, rng_.range(0.3f, 0.9f), 0.9f, 1.5f, 0, render::bright(c, 2.5f)});
            for (float d = 0; d < len(e.vel); d += 90) flash(fold(e.pos + unit(e.vel) * d), 60, render::bright(c, 3), 0.35f);
            shake_ = std::min(11.0f, shake_ + 6);
            break;
        }
        case EventType::Throw:
            fx_.add(e.pos, {}, {Puff::Ring, 0.4f, e.size, 0, 200, render::bright(special_colour(Special::Tamer), 1.0f)});
            flash(e.pos, 70, render::bright(special_colour(Special::Tamer), 3), 0.4f);
            shake_ = std::min(11.0f, shake_ + 3);
            break;
        case EventType::Emp: {
            const Colour c = special_colour(Special::Emp);
            fx_.add(e.pos, {}, {Puff::Ring, 0.55f, 15, 0, (e.size - 15) / 0.45f, render::bright(c, 2.2f)});
            fx_.add(e.pos, {}, {Puff::Glow, 0.35f, 90, 0, 300, render::bright(c, 0.7f)});
            for (int i = 0; i < 150; ++i) { const Vec2 out = any(); fx_.add(e.pos, out * rng_.range(350, 760), {Puff::Spark, rng_.range(0.2f, 0.5f), 1.0f, 0.6f, 0, render::bright(c, 2.5f)}); }
            flash(e.pos, 200, render::bright(c, 4), 0.5f);
            break;
        }
        default: break;
        }
    }

    for (const Ship& s : w.ships) {
        if (!s.alive) continue;
        if (const float before = ships_before_[size_t(s.id)].alive ? ships_before_[size_t(s.id)].shield : 0.0f; before > 0 || s.shield > 0) {
            float& hit = shield_hit_[size_t(s.id)];
            hit = std::min(1.0f, hit * 0.90f + std::max(0.0f, before - s.shield) * 0.25f);
            if (before > 0 && s.shield <= 0) { // it bursts
                hit = 0;
                for (int i = 0; i < 40; ++i) {
                    const Vec2 out = any();
                    fx_.add(fold(s.pos + out * kShieldRadius), s.vel * 0.6f + out * rng_.range(20, 150), {Puff::Spark, rng_.range(0.3f, 0.8f), 1.0f, 1.8f, 0, render::bright(kRepairGreen, 2.5f)});
                }
                fx_.add(s.pos, s.vel * 0.5f, {Puff::Ring, 0.35f, kShieldRadius, 0, 130, render::bright(kRepairGreen, 1.0f)});
            } else if (rng_.chance(0.25f)) { // glitter running along it
                const Vec2 out = any();
                fx_.add(fold(s.pos + out * kShieldRadius), s.vel + perp(out) * rng_.range(20, 45), {Puff::Spark, rng_.range(0.2f, 0.5f), 0.7f, 0.5f, 0, render::bright(kRepairGreen, 2.0f)});
            }
        }
        if (s.stun > 0 && rng_.chance(0.8f)) { // little discharges all over a paralysed ship
            const Vec2 out = any();
            fx_.add(fold(s.pos + out * rng_.range(3, 18)), s.vel + any() * 130, {Puff::Spark, rng_.range(0.06f, 0.18f), 1.2f, 0, 0, render::bright(special_colour(Special::Emp), 3)});
            if (rng_.chance(0.15f)) flash(s.pos, 30, render::bright(special_colour(Special::Emp), 1.5f), 0.1f);
        }
        if (s.special == Special::Lance && s.charge > 0) { // light gathers at the nose
            const Vec2 out = any(), tip = s.world({22 * kS, 0});
            fx_.add(fold(tip + out * 32), s.vel - out * 110, {Puff::Spark, 0.28f, 1.0f, 0, 0, render::bright(special_colour(Special::Lance), 2.5f)});
        }
        const bool boosting = s.boost_left > 0;
        for (Module m : {Module::EngineL, Module::EngineR}) {
            if (!s.has(m) || !rng_.chance(s.thrusting * 1.5f)) continue; // a thin trail at low thrust
            const Vec2 at = s.world({-18 * kS, module_specs()[int(m)].centre.y});
            for (int i = 0; i < (boosting ? 3 : 1); ++i)
                fx_.add(at, s.vel - s.forward() * (rng_.range(110, 210) * (0.4f + 0.6f * s.thrusting)) + any() * 12,
                        {Puff::Glow, rng_.range(0.10f, 0.24f), boosting ? 7.5f : 2.5f + 2.5f * s.thrusting, 2, boosting ? -8.0f : -12.0f, render::bright(boosting ? kBoost : kEngine, boosting ? 1.5f : 0.2f + 0.7f * s.thrusting)});
        }
        // The more is gone, the more it burns: a wreck must be easy to find by its smoke and fire.
        const float hull = s.hull(), wreck = std::clamp((0.80f - hull) / 0.65f, 0.0f, 1.0f);
        const float doom = s.critical() ? 0.2f + 0.8f * (1 - s.health(Module::Core)) : 0.0f;
        auto somewhere = [&] {
            int k = rng_.below(kModules);
            for (int tries = 0; tries < kModules && !s.mod[k].attached; ++tries) k = (k + 1) % kModules;
            return s.world(module_specs()[k].centre + any() * 2);
        };
        if (rng_.chance(wreck * wreck * 0.55f)) {
            Puffs p = smoke;
            p.size *= 1 + 0.9f * wreck;
            p.life *= 1 + 0.8f * wreck;
            p.colour = render::mix(p.colour, {0.10f, 0.095f, 0.10f, 0.62f}, wreck); // light smoke turns black
            fx_.add(somewhere(), s.vel * 0.30f + any() * 16, p, rng_.uniform());
        }
        if (wreck > 0.45f && rng_.chance((wreck - 0.45f) * 1.3f))
            fx_.add(somewhere(), s.vel * 0.5f + any() * 26, {Puff::Glow, rng_.range(0.25f, 0.55f), 5 + 3 * wreck, 1.4f, 7, render::bright(kFire, 1.0f)});
        if (doom > 0) {
            for (int k = 0; k < 2; ++k)
                if (rng_.chance(0.3f + 0.7f * doom)) fx_.add(somewhere(), s.vel * 0.45f + any() * rng_.range(15, 60), {Puff::Glow, rng_.range(0.25f, 0.6f), 4 + 7 * doom, 1.2f, 10, render::bright(render::mix(kFire, kHot, rng_.uniform() * doom), 0.45f + 0.8f * doom)});
            if (rng_.chance(0.25f + 0.5f * doom)) spray(s.pos, s.vel * 0.5f, 1, 150, embers);
            if (rng_.chance(0.02f + 0.05f * doom)) { // something inside goes off
                spray(somewhere(), s.vel * 0.6f, 9, 190, sparks);
                flash(s.pos, 45, render::bright(kHot, 2.5f), 0.15f);
            }
        }
        for (int i = 0; i < kModules; ++i) {
            if (!s.mod[i].attached) continue;
            const Vec2 at = s.world(module_specs()[i].centre);
            const float h = s.health(Module(i));
            if (s.mod[i].burning) {
                if (rng_.chance(0.7f)) fx_.add(at + any() * 2, s.vel * 0.55f + any() * 24, {Puff::Glow, rng_.range(0.2f, 0.5f), 5, 1.5f, 5, render::bright(kFire, 0.9f)});
                if (rng_.chance(0.12f)) spray(at, s.vel * 0.5f, 1, 70, embers);
                if (rng_.chance(0.30f)) fx_.add(at, s.vel * 0.35f + any() * 14, smoke, rng_.uniform());
            } else if (h < tune::kSmokeBelow && rng_.chance(0.16f * (1 - h))) {
                fx_.add(at, s.vel * 0.35f + any() * 12, smoke, rng_.uniform());
            }
        }
    }
    for (const Missile& m : w.missiles) {
        const Vec2 back = polar(m.angle, -7);
        fx_.add(fold(m.pos + back), m.vel * 0.25f + back * 12, {Puff::Glow, 0.16f, 4.5f, 1, -8, render::bright(kFire, 1.6f)});
        if (rng_.chance(0.7f)) fx_.add(fold(m.pos + back), m.vel * 0.06f + any() * 4, {Puff::Smoke, 1.2f, 2.0f, 1, 4, {0.34f, 0.34f, 0.37f, 0.36f}}, rng_.uniform());
    }
    for (const Flare& f : w.flares) {
        spray(f.pos, f.vel * 0.4f, 2, 80, {Puff::Spark, 0.5f, 0.9f, 1.5f, 0, render::bright(kHot, 3)});
        if (rng_.chance(0.3f)) fx_.add(f.pos, f.vel * 0.2f, {Puff::Smoke, 1.2f, 3, 1, 8, {0.5f, 0.45f, 0.42f, 0.4f}}, rng_.uniform());
    }
    for (const Debris& d : w.debris)
        if (d.burning && rng_.chance(0.4f)) {
            const Vec2 at = fold(d.pos + Rot(d.angle).to_world(module_specs()[int(d.module)].centre));
            fx_.add(at, d.vel * 0.5f + any() * 10, {Puff::Glow, 0.4f, 3.6f, 1, 2, render::bright(kFire, 0.8f)});
            if (rng_.chance(0.35f)) fx_.add(at, d.vel * 0.3f, smoke, rng_.uniform());
        }
    // Comets steam only in sunlight: more the closer they are, always away from the suns. What they
    // shed barely moves, so their path stays behind them as a streak that slowly evaporates.
    for (const Comet& c : w.comets) {
        if (c.rock != Rock::Comet) continue;
        Vec2 wind;
        for (const Body& b : w.bodies()) {
            if (!b.hot) continue;
            const Vec2 away = delta(b.pos, c.pos);
            const float d = std::max(len(away), 60.0f);
            wind += away / d * std::min(1.4f, 30000 / (d * d));
        }
        const float warmth = len(wind);
        if (warmth < 0.02f || !rng_.chance(std::min(0.6f, (0.10f + 0.32f * warmth) * c.radius / 30))) continue;
        const Vec2 out = unit(wind), side = perp(out);
        const Vec2 from = out * (c.radius * rng_.range(-0.1f, 0.9f)) + side * (c.radius * rng_.range(-0.75f, 0.75f));
        const Vec2 drift = out * rng_.range(9, 24) * (0.7f + 0.5f * warmth) + side * rng_.range(-3, 3) + c.vel * 0.10f;
        fx_.add(fold(c.pos + from), drift, {Puff::Fog, rng_.range(4.5f, 8.5f), c.radius * rng_.range(0.40f, 0.65f), 0.06f, 4.0f, {0.50f, 0.74f, 1.0f, 0.085f + 0.065f * std::min(warmth, 1.0f)}}, rng_.uniform());
        if (rng_.chance(0.10f)) fx_.add(fold(c.pos + from), drift * 2.2f + c.vel * 0.2f, {Puff::Spark, 1.6f, 0.4f, 0.3f, 0, render::bright(kIce, 0.6f)});
    }
    for (const Comet& c : w.comets)
        if (c.thrown > 0)
            for (int i = 0; i < 2; ++i) {
                const Vec2 off = any() * (c.radius * std::sqrt(rng_.uniform()));
                fx_.add(fold(c.pos + off), c.vel * 0.25f + any() * 15, {Puff::Glow, rng_.range(0.25f, 0.6f), 7, 1, -6, render::bright(render::mix(special_colour(Special::Tamer), kFire, 0.5f), 0.7f)});
            }
    for (const Seed& s : w.seeds)
        if (s.age < tune::kSeedFuse) {
            const Vec2 out = any();
            fx_.add(fold(s.pos + out * 26), s.vel - out * 90 + perp(out) * 60, {Puff::Spark, 0.25f, 0.9f, 0, 0, render::bright(special_colour(Special::Singularity), 2.5f)});
        } else if (s.age < tune::kSeedFuse + tune::kWellTime - 0.4f) { // spirals in from where the pull begins to tell
            for (int i = 0; i < 2; ++i) {
                const Vec2 out = any();
                fx_.add(fold(s.pos + out * rng_.range(60, 190)), out * -120 + perp(out) * 130, {Puff::Spark, rng_.range(0.4f, 0.8f), 0.8f, 0, 0, render::bright(special_colour(Special::Singularity), 1.6f)});
            }
        }
    for (Ray& k : rays_) k.left -= tune::kDt;
    std::erase_if(rays_, [](const Ray& k) { return k.left <= 0; });
    for (Sinking& s : sinking_) sink(s, w);
    std::erase_if(sinking_, [](const Sinking& s) { return s.age < 0; });
    ships_before_ = w.ships;
    rocks_before_ = w.comets;
    fx_.step(tune::kDt);
    for (Flash& f : flashes_) f.left -= tune::kDt;
    std::erase_if(flashes_, [](const Flash& f) { return f.left <= 0; });
}

// --- arena ----------------------------------------------------------------------------------

void Scene::draw(Renderer& r, const Match& m, float ahead, unsigned locals) {
    for (int i = 0; i < kMaxShips; ++i) {
        int before = 0, all = 0;
        for (int j = 0; j < kMaxShips; ++j) {
            if (!m.seats()[j].used || m.seats()[j].team != m.seats()[i].team) continue;
            ++all;
            before += j < i;
        }
        mate_[size_t(i)] = all > 1 ? before : -1;
    }
    r.begin(clock_, walls_);
    draw_world(r, m.world(), ahead, locals);
    draw_marks(r, m.world(), ahead, locals);
    r.overlay();
    draw_hud(r, m, locals);
}

void Scene::draw_world(Renderer& r, const World& w, float ahead, unsigned) {
    const float dt = ahead * tune::kDt;
    for (const Body& b : w.bodies()) {
        if (b.hot) {
            r.star(b.pos, b.radius, int(&b - w.bodies().data()));
            r.puff(Puff::Glow, b.pos, {b.radius * 4.2f, 0}, b.radius * 4.2f, {0.10f, 0.034f, 0.009f, 1});
        } else {
            r.black_hole(b.pos, b.radius, b.owner >= 0 ? 0.5f : feast_);
            if (b.owner >= 0) // a violet rim tells it from the one in the middle
                for (int i = 0; i < 28; ++i) {
                    const Vec2 out = polar(kTau * float(i) / 28 + clock_ * 2);
                    r.puff(Puff::Glow, b.pos + out * (b.radius * 1.5f), perp(out) * (b.radius * 0.3f), 2.5f, render::bright(special_colour(Special::Singularity), 0.9f + 0.7f * std::sin(float(i) * 0.9f)));
                }
        }
    }
    for (const Comet& k : w.comets) r.rock(k, k.pos + k.vel * dt, k.angle + k.spin * dt);

    for (const Sinking& s : sinking_) {
        const float heat = s.hot ? std::min(1.0f, 0.10f + s.age * 0.75f) : 0.35f * std::min(1.0f, s.age * 3);
        if (s.is_ship) draw_hull(r, s.ship, s.pos + s.vel * dt, s.angle, s.stretch, heat);
        else r.rock(s.rock, s.pos + s.vel * dt, s.angle, heat);
        if (s.hot) r.light(s.pos, 30 + s.size, render::bright(kFire, 0.8f));
    }
    for (const Debris& d : w.debris) {
        const Colour paint = team_colour(d.owner >= 0 ? w.ships[d.owner].team : 7);
        const float cooling = std::clamp((d.life / tune::kDebrisLife - 0.55f) * 2.5f, 0.0f, 1.0f);
        r.sprite(int(d.module), d.pos + d.vel * dt, d.angle + d.spin * dt, render::fade(paint, std::min(1.0f, d.life * 0.6f)),
                 {0.62f, d.burning ? 1.0f : 0.8f * cooling, 0, float(int(d.module)) * 0.37f});
        if (d.burning) r.light(d.pos, 12, render::bright(kFire, 0.8f));
    }
    for (const Pack& p : w.packs) {
        if (p.life < 3 && std::fmod(p.life, 0.3f) < 0.12f) continue; // about to vanish
        if (const Special kind = special_in(p.kind); kind != Special::None) { // hard to overlook
            const Colour c = special_colour(kind);
            const float beat = 0.5f + 0.5f * std::sin(clock_ * 4);
            const Vec2 at = p.pos + p.vel * dt;
            r.sprite(render::kSingularity + int(kind) - 1, at, 0.15f * std::sin(clock_ * 1.1f + float(p.id)), c, {0, 0, 2.6f + beat, 0}, {1.2f, 1.2f});
            r.light(at, 60, render::bright(c, 1.6f + 0.8f * beat));
            r.puff(Puff::Glow, at, {52, 0}, 52, render::bright(c, 0.22f + 0.14f * beat));
            for (int i = 0; i < 3; ++i) { const Vec2 out = polar(clock_ * 1.7f + kTau * float(i) / 3); r.puff(Puff::Glow, at + out * 21, perp(out) * 8, 2.0f, render::bright(c, 1.4f)); }
            continue;
        }
        const bool ammo = p.kind == PackKind::Ammo;
        const Colour c = ammo ? kAmmoAmber : kRepairGreen;
        const float breathe = 0.8f + 0.2f * std::sin(clock_ * 5);
        r.sprite(ammo ? render::kAmmo : render::kRepair, p.pos + p.vel * dt, 0.12f * std::sin(clock_ * 1.3f + float(p.id)), c, {0, 0, 2.6f * breathe, 0});
        r.light(p.pos, 26, render::bright(c, 0.9f * breathe));
        r.puff(Puff::Glow, p.pos, {30, 0}, 30, render::bright(c, 0.16f * breathe));
    }
    for (const Seed& s : w.seeds) {
        if (s.age >= tune::kSeedFuse) continue;
        const Vec2 at = s.pos + s.vel * dt;
        const Colour c = special_colour(Special::Singularity);
        r.light(at, 50, render::bright(c, 2));
        r.puff(Puff::Glow, at, {30, 0}, 30, render::bright(c, 0.6f));
        r.puff(Puff::Glow, at, {9 + 2 * std::sin(clock_ * 40), 0}, 9, render::bright(c, 4));
    }
    for (const Ray& k : rays_) {
        const float left = k.left / 0.4f;
        streak(r, k.from, k.way, 3 + 9 * left, render::bright(special_colour(Special::Lance), 1.8f * left));
        streak(r, k.from, k.way, 1 + 2.5f * left, render::bright({1, 0.85f, 0.9f, 1}, 5 * left * left));
    }
    for (const Mine& m : w.mines) {
        const float lit = fuse_blink(m.age);
        const Vec2 at = m.pos + m.vel * dt;
        r.sprite(render::kMine, at, float(m.id) * 0.7f + m.age * 1.4f, render::mix(team_colour(w.ships[m.owner].team), {1, 0.12f, 0.05f, 1}, 0.35f + 0.65f * lit), {0, 0, 0.6f + 5 * lit, 0}, {1.1f, 1.1f});
        r.light(at, 46, {2.6f * lit + 0.1f, 0.35f * lit, 0.15f * lit, 1});
        if (lit > 0) r.puff(Puff::Glow, at, {26, 0}, 26, {1.6f, 0.25f, 0.1f, 1});
    }

    for (const Ship& s : w.ships) {
        if (!s.alive) continue;
        const Vec2 pos = s.pos + s.vel * dt;
        const float angle = s.angle + s.spin * dt;
        const Rot turn(angle);
        const bool boosting = s.boost_left > 0;
        const float t = s.turning * (0.35f + 0.65f * s.steer), squeeze = std::cos(0.60f * t);
        draw_hull(r, s, pos, angle, {1, 1}, 0);
        if (s.special != Special::None) { // everybody can see that it carries something, and what
            const Colour c = special_colour(s.special);
            const Vec2 at = pos + polar(clock_ * 2.6f, 21);
            r.puff(Puff::Glow, at, {4.5f, 0}, 4.5f, render::bright(c, 3));
            r.light(at, 18, render::bright(c, 1));
            if (s.charge > 0 && s.special == Special::Lance) {
                const float k = 1 - s.charge / tune::kLanceCharge;
                const Vec2 tip = pos + turn.to_world({22 * kS, 0});
                r.light(tip, 30 + 50 * k, render::bright(c, 1 + 4 * k));
                r.puff(Puff::Glow, tip, {5 + 15 * k, 0}, 5 + 15 * k, render::bright(c, 1 + 3 * k));
                streak(r, tip, polar(angle, walls_ ? 500.0f : tune::kLanceReach), 1.3f, render::bright(c, 0.15f + 0.45f * k)); // where it will go
            }
            if (s.charge > 0 && s.special == Special::Tamer)
                for (const Comet& k : w.comets) {
                    if (k.id != s.grip) continue;
                    for (float phase : {0.0f, 2.1f, 4.2f}) streak(r, pos, w.to(pos, k.pos + k.vel * dt), 2, render::bright(c, 1.1f), phase + 0.01f);
                    r.puff(Puff::Glow, k.pos, {k.reach * 1.4f, 0}, k.reach * 1.4f, render::bright(c, 0.5f));
                    r.light(k.pos, k.reach + 30, render::bright(c, 1.5f));
                }
        }
        if (s.shield > 0) {
            const float left = std::min(1.0f, s.shield / Ship::full_shield()), hit = shield_hit_[size_t(s.id)], strength = 0.22f + 0.23f * left + 1.6f * hit; // faint, until something hits it
            r.light(pos, 38, render::bright(kRepairGreen, 0.7f * strength));
            r.puff(Puff::Glow, pos, {kShieldRadius * 1.5f, 0}, kShieldRadius * 1.5f, render::bright(kRepairGreen, 0.30f * strength));
            constexpr int kFacets = 48; // an unbroken skin, with light wandering round it in two waves
            for (int i = 0; i < kFacets; ++i) {
                const float a = kTau * float(i) / kFacets, wave = std::max(0.0f, 0.5f * std::sin(2 * a + clock_ * 2.3f) + 0.5f * std::sin(3 * a - clock_ * 3.7f + float(s.id)));
                const Vec2 out = polar(a);
                r.puff(Puff::Glow, pos + out * kShieldRadius, perp(out) * 7.0f, 1.6f + 1.4f * wave, render::bright(render::mix(kRepairGreen, {0.8f, 1, 0.9f, 1}, 0.5f * wave), (0.30f + 0.7f * wave) * strength));
            }
        }
        // Steering jets: the nose is pushed one way, the tail the other. Reverse jets blow forwards.
        auto jet = [&](Vec2 from, Vec2 along, float strength) {
            const float l = (2.5f + 4 * strength) * (0.92f + 0.12f * std::sin(clock_ * 71 + from.x + from.y));
            const Vec2 d = turn.to_world(along);
            r.puff(Puff::Glow, pos + turn.to_world(Vec2{from.x, from.y * squeeze} * kS) + d * (l * 0.7f), d * l, 1.4f, render::bright(kBoost, 1.3f * strength));
        };
        if (const float push = std::abs(t); push > 0.12f) {
            const float to = t > 0 ? 1.0f : -1.0f;
            if (s.has(Module::SteerFore)) jet({7, -5.0f * to}, {0, -to}, push);
            if (s.has(Module::SteerAft)) jet({-14, 2.0f * to}, {0, to}, push);
        }
        if (s.reversing > 0.05f) {
            for (float side : {-1.0f, 1.0f}) jet({9, 4.6f * side}, unit({1, 0.22f * side}), 0.5f + 1.1f * s.reversing);
            r.light(pos + turn.to_world({22 * kS, 0}), 20, render::bright(kEngine, 0.9f * s.reversing));
        }
        if (s.critical()) { // the core shines through, beating faster towards the end
            const float left = s.health(Module::Core), beat = 0.6f + 0.4f * std::sin(clock_ * (8 + 16 * (1 - left)));
            r.light(pos, 55, render::bright(kFire, (1.6f + 2.4f * (1 - left)) * beat));
            r.puff(Puff::Glow, pos, {26, 0}, 26, render::bright(kFire, (0.15f + 0.8f * (1 - left)) * beat));
        }
        if (s.thrusting > 0.02f && (s.has(Module::EngineL) || s.has(Module::EngineR))) {
            const Vec2 back = pos + turn.to_world({-22 * kS, 0});
            r.light(back, boosting ? 42.0f : 24.0f, render::bright(kEngine, (boosting ? 2.6f : 1.2f) * s.thrusting));
            for (Module m : {Module::EngineL, Module::EngineR})
                if (s.has(m)) {
                    const float l = (boosting ? 17.0f : 2.0f + 9.5f * s.thrusting) * (0.9f + 0.2f * std::sin(clock_ * 60 + float(int(m))));
                    const Rot nozzle(angle - 0.17f * t);
                    const Vec2 at = pos + turn.to_world({-6 * kS, module_specs()[int(m)].centre.y * squeeze}) + nozzle.to_world({-12 * kS - l * 0.72f, 0});
                    r.puff(Puff::Glow, at, polar(angle - 0.17f * t, l), boosting ? 3.1f : 1.9f + 1.2f * s.thrusting, render::bright(boosting ? kBoost : kEngine, boosting ? 2.6f : 0.5f + 2.3f * s.thrusting));
                }
        }
    }
    for (const Missile& m : w.missiles) {
        const Vec2 at = m.pos + m.vel * dt;
        r.sprite(render::kMissile, at, m.angle, team_colour(w.ships[m.owner].team), {});
        r.light(at - polar(m.angle, 8), 20, render::bright(kFire, 1.5f));
        r.puff(Puff::Glow, at - polar(m.angle, 9), polar(m.angle, 7), 2.4f, render::bright(kHot, 2.4f));
    }
    for (const Bullet& b : w.bullets) {
        const Vec2 at = b.pos + b.vel * dt, f = unit(b.vel);
        const Colour c = render::mix(team_colour(w.ships[b.owner].team), kHot, 0.55f);
        r.puff(Puff::Spark, at - f * 6, f * 13, 1.9f, render::bright(c, 4.5f));
        r.puff(Puff::Glow, at, {7, 0}, 7, render::bright(c, 0.5f));
        r.light(at, 8, render::bright(c, 0.9f));
    }
    for (const Flare& f : w.flares) {
        const float k = std::min(1.0f, f.life * 1.5f) * (0.9f + 0.1f * std::sin(clock_ * 43 + float(f.id)));
        r.light(f.pos, 75, render::bright(kHot, 3.4f * k));
        r.puff(Puff::Glow, f.pos, {60, 0}, 60, render::bright(kFire, 0.35f * k));
        r.puff(Puff::Glow, f.pos, {13, 0}, 13, render::bright(kHot, 6 * k));
    }
    for (const Flash& f : flashes_) {
        const float k = f.left / f.life;
        r.light(f.at, f.reach, render::bright(f.power, k * k));
    }
    for (size_t i = 0; i < fx_.count(); ++i) {
        const float k = std::clamp(fx_.left[i] * fx_.fade[i], 0.0f, 1.0f), size = std::max(fx_.size[i], 0.3f);
        const Vec2 v{fx_.vx[i], fx_.vy[i]}, at = Vec2{fx_.x[i], fx_.y[i]} + v * dt;
        Colour c{fx_.r[i], fx_.g[i], fx_.b[i], fx_.a[i]};
        switch (fx_.kind[i]) {
        case Puff::Smoke: r.puff(Puff::Smoke, at, {size, 0}, size, render::fade(c, std::min(1.0f, (1 - k) * 8)), fx_.seed_[i], 1 - k); break;
        case Puff::Fog: r.puff(Puff::Fog, at, unit(v) * (size * (1.5f + 1.3f * (1 - k))), size, c, fx_.seed_[i], 1 - k); break;
        case Puff::Glow: r.puff(Puff::Glow, at, {size, 0}, size, render::fade(c, k * k)); break;
        case Puff::Spark: r.puff(Puff::Spark, at, unit(v) * (size * 1.5f + len(v) * 0.035f), size, render::fade(c, k)); break;
        case Puff::Ring: r.puff(Puff::Ring, at, {size, 0}, size, render::fade(c, k * k)); break;
        }
    }
}

void Scene::streak(Renderer& r, Vec2 from, Vec2 way, float width, Colour c, float wobble) {
    const float l = len(way);
    const int n = 1 + int(l / 24);
    const Vec2 f = unit(way), side = perp(f);
    auto at = [&](int i) { // a wobbling line is a rope that sways between fixed ends
        const float t = float(i) / float(n);
        return f * (l * t) + side * (wobble > 0 ? 9 * std::sin(t * 13 - clock_ * 21 + wobble) * std::sin(kPi * t) : 0.0f);
    };
    for (int i = 0; i < n; ++i) {
        const Vec2 a = at(i), b = at(i + 1), mid = fold(from + (a + b) * 0.5f);
        if (walls_ && (std::abs(mid.x) > kArenaW / 2 || std::abs(mid.y) > kArenaH / 2)) break;
        r.puff(Puff::Glow, mid, (b - a) * 1.1f, width, c);
    }
}

void Scene::draw_hull(Renderer& r, const Ship& s, Vec2 pos, float angle, Vec2 stretch, float heat) {
    const Rot turn(angle);
    const Colour paint = team_colour(s.team), accent = trim(s);
    const bool boosting = s.boost_left > 0;
    const float t = s.turning * (0.35f + 0.65f * s.steer), roll = 0.60f * t, squeeze = std::cos(roll);
    // Draws a part turned about its hinge, given in the 40-unit space of the hull drawings.
    auto part = [&](int sprite, Vec2 hinge, float by, Vec2 slide, Colour tint, render::Renderer::Wear wear) {
        const Vec2 at{hinge.x * kS * stretch.x, hinge.y * kS * stretch.y * squeeze};
        r.sprite(sprite, pos + turn.to_world(at + slide * kS) - Rot(angle + by).to_world(at), angle + by, tint, wear, stretch, roll);
    };
    for (Module m : kDrawOrder) {
        if (!s.has(m)) continue;
        const bool engine = m == Module::EngineL || m == Module::EngineR, fire = s.mod[int(m)].burning;
        const bool trimmed = m == Module::Nose || m == Module::SteerFore || m == Module::SteerAft || m == Module::OuterL || m == Module::OuterR;
        Colour tint = trimmed ? accent : paint;
        float glow = 1.6f + 0.5f * std::sin(clock_ * 3 + float(s.id));
        if (engine) { tint = render::mix(paint, kEngine, 0.35f); glow = 0.4f + 5 * s.thrusting + (boosting ? 5.0f : 0.0f); }
        const render::Renderer::Wear wear{std::max((1 - s.health(m)) * 0.85f, 0.75f * heat), std::max(fire ? 1.0f : 0.0f, heat), glow, float(int(m)) * 0.37f + float(s.id) * 0.11f};
        const float side = m == Module::InnerL || m == Module::EngineL ? 1.0f : -1.0f;
        switch (m) {
        case Module::SteerFore: // fins lead the nose round
            part(render::kFinL, {5, 3.2f}, 0.50f * t, {}, tint, wear);
            part(render::kFinR, {5, -3.2f}, 0.50f * t, {}, tint, wear);
            break;
        case Module::SteerAft: part(int(m), {-8.6f, 0}, -0.42f * t, {}, tint, wear); break;
        case Module::EngineL:
        case Module::EngineR: part(int(m), {-6, 5.5f * side}, -0.17f * t, {}, tint, wear); break;
        case Module::InnerL:
        case Module::InnerR: { // the flap on the inside of the turn slides out; both do as air brakes
            const float out = std::max(std::max(0.0f, side * t), s.reversing);
            part(side > 0 ? render::kFlapL : render::kFlapR, {-5, 4.4f * side}, 0.16f * out * side, {-3.4f * out, 0}, tint, wear);
            part(int(m), {}, 0, {}, tint, wear);
            break;
        }
        default: part(int(m), {}, 0, {}, tint, wear);
        }
        if (fire && heat <= 0) r.light(pos + turn.to_world(module_specs()[int(m)].centre), 15, render::bright(kFire, 1.0f + 0.5f * std::sin(clock_ * 31 + float(int(m)))));
    }
    if (s.guns > 1)
        for (int g = 0; g < s.guns; ++g) { // barrels along the nose
            const float off = float(g) - 0.5f * float(s.guns - 1);
            r.sprite(render::kMissile, pos + turn.to_world(Vec2{(13.0f - 3 * std::abs(off)) * stretch.x, 2.8f * off * stretch.y * squeeze} * kS), angle + off * tune::kGunFan, render::mix(accent, {1, 1, 1, 1}, 0.4f), {0.5f * heat, heat, 0.4f, 0}, Vec2{stretch.x * 1.1f, stretch.y * 0.6f}, roll);
        }
    for (int side = 0; side < 2; ++side) // missiles you can see are missiles they have
        for (int i = 0; i < s.rack[side]; ++i)
            r.sprite(render::kMissile, pos + turn.to_world(Vec2{(-1.5f - 1.5f * float(i)) * stretch.x, (side ? -1.0f : 1.0f) * (13.0f + 2.6f * float(i)) * stretch.y * squeeze} * kS), angle, paint, {0.5f * heat, heat, 0, 0}, stretch * 0.95f, roll);
}

// A glare at the horizon, arcs whipping round it, and the disc lights up.
void Scene::cross_horizon(const Body& hole, Vec2 up, Vec2 vel, float k) {
    auto any_side = [&] { return rng_.gauss() * 0.5f; };
    const float radius = hole.radius;
    const Vec2 centre = hole.pos, at = fold(centre + up * radius), side = perp(up);
    const float turn = cross(up, vel) >= 0 ? 1.0f : -1.0f;
    const Colour glare{0.75f, 0.88f, 1.0f, 1};
    const float calm = 1 / (1 + 2.5f * feast_); // several at once must not add up to a white-out
    for (int i = 0; i < int((8 + 34 * k) * calm); ++i) {
        const float a = heading(up) + any_side(), r = radius * rng_.range(1.05f, 1.7f);
        const Vec2 out = polar(a);
        fx_.add(fold(centre + out * r), perp(out) * (turn * rng_.range(180, 420)) + out * rng_.range(-20, 70), {Puff::Spark, rng_.range(0.2f, 0.7f), 1.1f, 0.8f, 0, render::bright(render::mix(glare, kHot, rng_.uniform()), 4)});
    }
    fx_.add(at, {}, {Puff::Glow, 0.10f + 0.12f * k, 22 + 44 * k, 0, 0, render::bright(glare, 1.5f * calm)});
    fx_.add(at, side * (turn * 60), {Puff::Glow, 0.35f + 0.3f * k, 10 + 18 * k, 1, 0, render::bright(glare, 1.6f * calm)});
    fx_.add(centre, {}, {Puff::Ring, 0.5f, radius, 0, 160 + 260 * k, render::bright(glare, (0.3f + 0.6f * k) * calm)});
    flash(fold(at + up * 10), 50 + 90 * k, render::bright(glare, (2 + 4 * k) * calm), 0.25f + 0.5f * k);
    feast_ = std::min(1.2f, feast_ + 0.7f * k * calm);
    if (k > 0.4f) shake_ = std::min(11.0f, shake_ + 7 * k);
}

// Star: braked by the plasma, it settles below the surface, heating up and burning away in flames.
// Black hole: turned towards it, drawn out ever longer and thinner, and gone behind the horizon.
void Scene::sink(Sinking& s, const World& w) {
    if (s.body >= int(w.bodies().size())) { s.age = -1; return; }
    const Body& b = w.bodies()[size_t(s.body)];
    const float dt = tune::kDt;
    s.age += dt;
    const Vec2 to = delta(s.pos, b.pos), in = unit(to);
    const float d = len(to), extent = s.size * std::max(s.stretch.x, s.stretch.y);
    const Vec2 goal = s.hot ? b.vel + in * 23 : in * 46 + perp(in) * (cross(in, s.vel) >= 0 ? 40.0f : -40.0f);
    s.vel += (goal - s.vel) * std::min(1.0f, (s.hot ? 11.0f : 6.0f) * dt);
    s.pos = fold(s.pos + s.vel * dt);
    if (s.hot) {
        s.spin *= 1 - 2 * dt;
        s.angle += s.spin * dt;
        const float burn = 1 - (s.size > b.radius * 0.8f ? 0.55f : 0.22f) * std::min(1.0f, s.age * 2) * dt;
        s.stretch *= burn;
        if (!s.is_ship) s.rock.stretch({1, 0}, burn, burn);
        // Flames where it breaks the surface, for as long as part of it is still outside.
        const float outside = std::clamp((d + extent - b.radius) / (2 * extent), 0.0f, 1.0f);
        const Vec2 up = -in, side = perp(up), line = b.pos + up * (b.radius * 0.97f);
        if (outside > 0.02f) {
            const float wide = extent * std::sqrt(std::max(0.05f, 1 - (2 * outside - 1) * (2 * outside - 1)));
            const float want = 0.35f + extent / 26;
            for (int i = 0; i < int(want + rng_.uniform()); ++i) {
                const float x = rng_.range(-1, 1);
                fx_.add(fold(line + side * (x * wide)), (up * rng_.range(25, 95) + side * (x * 34)) * (0.6f + extent / 60) + b.vel,
                        {Puff::Glow, rng_.range(0.3f, 0.75f), rng_.range(4, 9) * (0.5f + extent / 34), 1.4f, 8, render::bright(render::mix(kFire, kHot, rng_.uniform() * 0.6f), 0.34f)});
            }
            if (rng_.chance(0.5f)) fx_.add(fold(line + side * (rng_.range(-1, 1) * wide)), up * rng_.range(70, 190) + side * rng_.range(-70, 70), {Puff::Spark, rng_.range(0.4f, 1.0f), 0.9f, 1.2f, 0, render::bright(kFire, 3)});
        }
        if (outside <= 0.02f || s.age > 4.5f) s.age = -1;
    } else {
        // Turn the long axis towards the hole.
        const float off = std::remainder(heading(in) - s.angle, s.is_ship ? kTau : kPi);
        s.angle += off * std::min(1.0f, 9 * dt);
        const float longer = 1 + 2.4f * dt, thinner = 1 - 1.9f * dt;
        s.stretch = {s.stretch.x * longer, s.stretch.y * thinner};
        if (!s.is_ship) { s.rock.angle = s.angle; s.rock.stretch(in, longer, thinner); }
        if (d < b.radius * 0.45f || s.age > 1.8f) {
            cross_horizon(b, -in, s.vel, std::clamp((s.is_ship ? 30.0f : s.rock.radius * 1.6f) / 30, 0.3f, 1.2f));
            s.age = -1;
        }
    }
}

// Markers for the player: crisp, unlit, on top.
void Scene::draw_marks(Renderer& r, const World& w, float ahead, unsigned locals) {
    const float dt = ahead * tune::kDt;
    for (const Mine& m : w.mines)
        on_screen(walls_, m.pos + m.vel * dt, tune::kMineBlast + 2, [&](float x, float y) { r.danger(x, y, tune::kMineBlast, std::clamp(m.age / tune::kMineFuse, 0.0f, 1.0f), {1, 0.22f, 0.12f, 1}); });
    for (const Ship& s : w.ships) {
        if (!s.alive || !(locals >> s.id & 1)) continue;
        const bool second = locals & ((1u << s.id) - 1); // another player on this screen comes first
        const Vec2 pos = s.pos + s.vel * dt;
        const float angle = s.angle + s.spin * dt;
        // The ring breathes slowly and starts each round at its brightest.
        const float lost = std::clamp((0.7f - s.hull()) / 0.5f, 0.0f, 1.0f); // stays visible when little of the ship is left, or with two players to tell apart
        const float breath = std::max(std::max(0.6f * lost, locals & (locals - 1) ? 0.28f : 0.0f), 0.75f * std::pow(0.5f + 0.5f * std::cos(float(w.time()) * 2.2f), 1.5f));
        const Colour own = render::fade(render::mix(trim(s), {1, 1, 1, 1}, mate_[size_t(s.id)] < 0 ? 0.25f : 0.0f), breath);
        on_screen(walls_, pos, 35, [&](float x, float y) { // dashes for the first player, two unbroken lines for the second
            r.ring(x, y, 29, 1.6f, own, 1, second ? 0.0f : 12.0f);
            if (second) r.ring(x, y, 33, 1.2f, own);
        });
        if (s.aiming > tune::kMissileTap * 0.6f && s.missiles() > 0) // the seeker cone, while the button is held
            on_screen(walls_, pos, 230, [&](float x, float y) {
                for (float side : {-1.0f, 1.0f}) {
                    const Vec2 a = polar(angle + side * tune::kLockCone, 36);
                    for (int k = 0; k < 6; ++k) {
                        const float u = 1 + float(k) * 0.9f;
                        r.line(x + a.x * u, y - a.y * u, x + a.x * (u + 0.55f), y - a.y * (u + 0.55f), 1.5f, {1, 0.8f, 0.3f, 0.6f - 0.09f * float(k)});
                    }
                }
            });
        if (s.lock_target >= 0 && s.lock > 0) {
            const Ship& t = w.ships[s.lock_target];
            on_screen(walls_, t.pos + t.vel * dt, 50, [&](float x, float y) {
                const Colour c = render::mix({1, 0.85f, 0.3f, 0.9f}, {1, 0.2f, 0.15f, 1}, s.lock);
                r.ring(x, y, 42 - 10 * s.lock, 2.4f, c, s.lock);
                r.ring(x, y, 46 - 10 * s.lock, 1, render::fade(c, 0.5f), 1, 8);
            });
        }
    }
    for (const Missile& m : w.missiles)
        if (m.target >= 0 && m.flare < 0 && (locals >> m.target & 1))
            on_screen(walls_, m.pos + m.vel * dt, 20, [&](float x, float y) { r.ring(x, y, 14, 1.8f, {1, 0.2f, 0.15f, 0.6f + 0.4f * std::sin(clock_ * 14)}); });
}

// --- HUD ------------------------------------------------------------------------------------

void Scene::draw_hud(Renderer& r, const Match& m, unsigned locals) {
    const World& w = m.world();
    const Colour dim{0.50f, 0.57f, 0.68f, 1}, empty{0.13f, 0.16f, 0.22f, 1}, white{0.93f, 0.96f, 1, 1};
    r.box(0, 0, render::kViewW, render::kHudH, {0.018f, 0.024f, 0.042f, 1});
    r.box(0, render::kHudH - 1.5f, render::kViewW, 1.5f, {0.16f, 0.24f, 0.38f, 1});
    int n = 0, k = 0;
    for (auto& s : m.seats()) n += s.used;
    const float pw = 180;
    const int left_side = (n + 1) / 2; // the clock stays in the middle
    for (int i = 0; i < kMaxShips; ++i) {
        const Seat& seat = m.seats()[i];
        if (!seat.used) continue;
        const float x = k < left_side ? 8 + float(k) * pw : render::kViewW - 8 - float(n - k) * pw + 4;
        ++k;
        const Ship& s = w.ships[i];
        const Colour col = render::mix(team_colour(seat.team), white, 0.2f);
        const Colour mark = mate_[size_t(i)] < 0 ? col : accent_colour(mate_[size_t(i)]);
        const bool mine = locals >> i & 1;
        r.box(x, 6, pw - 6, render::kHudH - 14, mine ? Colour{0.07f, 0.11f, 0.19f, 1} : Colour{0.035f, 0.045f, 0.075f, 1}, 7);
        if (mine) r.box(x, 6, pw - 6, render::kHudH - 14, render::fade(mark, 0.55f), 7, 1.5f);
        r.box(x + 8, 13, 4, 11, s.alive ? mark : dim, 2);
        std::string_view name = seat.name, rest = name;
        float used = 0; // cut long names between letters, whatever their width
        while (!rest.empty()) {
            std::string_view next = rest;
            render::next_char(next);
            const float cw = r.text_width(rest.substr(0, rest.size() - next.size()), 11);
            if (used + cw > 118) break;
            used += cw;
            rest = next;
        }
        r.text(x + 17, 13, name.substr(0, name.size() - rest.size()), 11, s.alive ? col : dim);
        char buf[32];
        std::snprintf(buf, sizeof buf, "%d", m.scores()[seat.team]);
        r.text(x + pw - 16, 12, buf, 13, white, Align::Right);

        for (Module part : kDrawOrder) { // damage diagram, nose up
            const float h = s.alive ? s.health(part) : 0;
            const Colour c = h <= 0 ? Colour{0.14f, 0.16f, 0.21f, 0.75f}
                             : h > 0.5f ? render::mix({1, 0.80f, 0.15f, 1}, {0.25f, 0.85f, 0.45f, 1}, h * 2 - 1)
                                        : render::mix({1, 0.12f, 0.08f, 1}, {1, 0.80f, 0.15f, 1}, h * 2);
            r.diagram(int(part), x + 32, 59, kPi / 2, 1.32f / kS, c);
        }
        if (!s.alive) { r.text(x + 114, 52, "LOST", 15, {0.45f, 0.30f, 0.32f, 1}, Align::Centre); continue; }
        if (s.critical() && std::fmod(clock_, 0.5f) < 0.3f) r.box(x, 6, pw - 6, render::kHudH - 14, {1, 0.25f, 0.12f, 0.9f}, 7, 2);
        auto pips = [&](float y, const char* label, int have, int max, Colour on) {
            r.text(x + 64, y, label, 7.5f, dim);
            for (int q = 0; q < max; ++q) r.box(x + 116 + float(q) * 13, y - 0.5f, 9.5f, 8.5f, q < have ? on : empty, 2);
        };
        if (s.shield > 0) r.ring(x + 32, 59, 30, 2.5f, kRepairGreen, std::min(1.0f, s.shield / Ship::full_shield()));
        pips(27, "GUNS", s.guns, tune::kMaxGuns, {1, 0.72f, 0.40f, 1});
        pips(37, "MISSILE", s.missiles(), 2 * tune::kMissilesPerPylon, {1, 0.52f, 0.32f, 1});
        pips(47, "MINE", s.mines, tune::kMaxMines, {1, 0.78f, 0.25f, 1});
        pips(57, "FLARE", s.flares, tune::kMaxFlares, {1, 0.95f, 0.72f, 1});
        auto bar = [&](float y, float share, Colour c) {
            r.box(x + 64, y, 102, 5, empty, 2.5f);
            if (share > 0.03f) r.box(x + 64, y, 102 * std::min(share, 1.0f), 5, c, 2.5f);
        };
        bar(68, s.heat, s.overheated && std::fmod(clock_, 0.3f) < 0.15f ? white : render::mix({1, 0.62f, 0.2f, 1}, {1, 0.15f, 0.08f, 1}, s.heat));
        if (s.special != Special::None) r.text(x + 64, 81, kSpecialName[size_t(s.special)], 8.5f, special_colour(s.special));
        bar(74.5f, 1 - s.boost_wait / tune::kBoostCooldown, s.boost_wait <= 0 ? Colour{0.45f, 0.75f, 1, 1} : Colour{0.22f, 0.36f, 0.55f, 1});
    }
    char buf[64];
    const int left = int(std::ceil(m.time_left()));
    std::snprintf(buf, sizeof buf, "%d:%02d", left / 60, left % 60);
    r.text(render::kViewW / 2, 24, buf, 26, left <= 15 && m.phase() == Phase::Fight ? Colour{1, 0.4f, 0.3f, 1} : white, Align::Centre);
    std::snprintf(buf, sizeof buf, "ROUND %d", m.round());
    r.text(render::kViewW / 2, 66, buf, 10, dim, Align::Centre);

    auto banner = [&](std::string_view s, Colour c, float size) {
        const float half = r.text_width(s, size) / 2 + 60;
        r.box(render::kViewW / 2 - half, 318, half * 2, size + 56, {0.01f, 0.015f, 0.03f, 0.72f}, 10);
        r.box(render::kViewW / 2 - half, 318, half * 2, size + 56, render::fade(c, 0.5f), 10, 1.5f);
        r.text(render::kViewW / 2, 346, s, size, c, Align::Centre);
    };
    if (m.phase() == Phase::Intro) banner("GET READY", white, 40);
    if (m.phase() != Phase::RoundOver && m.phase() != Phase::Done) return;
    const bool done = m.phase() == Phase::Done;
    const int t = m.winner();
    if (t < 0) banner(done ? "MATCH DRAWN" : "DRAW", {0.8f, 0.83f, 0.9f, 1}, 40);
    else {
        const std::string who = m.config().teams ? (t ? "RED TEAM" : "BLUE TEAM") : m.seats()[t].name;
        banner(who + (done ? " WINS THE MATCH" : " WINS THE ROUND"), render::mix(team_colour(t), white, 0.25f), 34);
    }
    if (done) r.text(render::kViewW / 2, 430, done_hint, 13, {0.75f, 0.82f, 0.95f, 1}, Align::Centre);
}

// --- gallery --------------------------------------------------------------------------------

void pose_gallery(Match& m) {
    World& w = m.world();
    w.comets.clear();
    for (int i = 0; i < 8; ++i) { // from factory fresh to nearly gone
        w.spawn_ship(i, i, {-700 + 200 * float(i), 290}, i % 2 ? 2.2f : 0.6f);
        Ship& s = w.ships[i];
        for (int k = 0; k < kModules; ++k) s.mod[k].hp *= 1 - 0.115f * float(i) * (k % 3 == 0 ? 0.8f : 1.0f);
        if (i >= 4) s.mod[int(Module::OuterL)] = s.mod[int(Module::PylonL)] = {};
        if (i >= 5) s.mod[int(Module::EngineR)] = {};
        if (i >= 6) s.mod[int(Module::Nose)].burning = s.mod[int(Module::InnerR)].burning = true;
        s.refresh();
        s.vel = s.forward() * 120;
        s.thrusting = i % 2 ? 0.0f : 1.0f;
        s.boost_left = i == 2 ? 0.5f : 0.0f;
        s.heat = 0.13f * float(i);
        s.boost_wait = 0.4f * float(i);
        s.guns = i < 4 ? i + 1 : 1;
        s.shield = i < 4 ? Ship::full_shield() * (1 - 0.25f * float(i)) : 0;
        s.rack = {i < 4 ? 2 : 0, 2 - i / 4};
    }
    for (int i = 0; i < 10; ++i) {
        Comet c = Comet::make(i % 2 ? Rock::Meteor : Rock::Comet, {-720 + 160 * float(i), 90 + 30 * float(i % 3)}, {}, i % 2 ? 20 + 2 * float(i) : 40 - 2 * float(i), uint32_t(i * 13 + 5));
        c.id = c.family = 5000 + i;
        c.age = 10;
        c.angle = float(i);
        c.hp *= 1 - 0.108f * float(i);
        w.comets.push_back(c);
    }
    w.mines.push_back({1, 1, {-560, -240}, {}, 0.72f});
    w.packs.push_back({2, PackKind::Repair, {-300, -150}, {}, 9});
    w.packs.push_back({3, PackKind::Ammo, {-240, -150}, {}, 9});
    for (int i = 0; i < 4; ++i) w.packs.push_back({30 + i, PackKind(int(PackKind::Singularity) + i), {-740 + 60 * float(i), -120}, {}, 9});
    for (int i = 0; i < 4; ++i) w.ships[size_t(i)].special = Special(i + 1);
    w.ships[1].charge = 0.35f;
    w.ships[2].charge = 0.3f;
    w.ships[2].grip = 5004;
    w.ships[5].stun = 1;
    w.seeds.push_back({40, 0, {130, -60}, {}, 0.5f});
    w.seeds.push_back({41, 0, {-30, -20}, {}, tune::kSeedFuse + 1.5f});
    w.set_ticks(w.ticks());
    w.flares.push_back({4, 0, {330, -210}, {30, 10}, 2});
    for (int i = 0; i < 3; ++i) {
        Missile k;
        k.id = 10 + i;
        k.owner = i;
        k.angle = 0.4f * float(i);
        k.pos = {470 + 70 * float(i), -120 - 80 * float(i)};
        k.vel = polar(k.angle, 200);
        k.life = 3;
        w.missiles.push_back(k);
    }
    for (int i = 0; i < 6; ++i) w.bullets.push_back({{-330 + 45 * float(i), -270 - 10 * float(i)}, {500, -90}, 0.3f, i});
    for (int i = 0; i < kModules; ++i) w.debris.push_back({900 + i, Module(i), i % 8, {-300 + 50 * float(i), -350}, {12, 6}, float(i), 1, 4 + float(i) * 0.5f, i % 4 == 0, false});
    w.events.clear();
    w.events.push_back({EventType::Blast, {650, -330}, {}, 60, -1, 0}); // straddles two edges
    w.events.push_back({EventType::Beam, {250, -290}, {-420, 40}, 0, -1, 0});
    w.events.push_back({EventType::CometBreak, {-60, -170}, {}, 34, -1, 2});
}

} // namespace client
