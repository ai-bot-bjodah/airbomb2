// SPDX-License-Identifier: MIT
#include "world.hpp"

namespace sim {
using namespace tune;

namespace {

float smoothstep(float a, float b, float x) {
    float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

Vec2 pull_towards(Vec2 at, Vec2 centre, float mu, float min_r) {
    Vec2 d = delta(at, centre);
    float r = len(d);
    if (r >= kGravityReach || r < 1e-3f) return {};
    float eff = std::max(r, min_r);
    return d * (mu / (eff * eff * r) * (1 - smoothstep(0.6f * kGravityReach, kGravityReach, r)));
}

// First moment a point moving by `motion` relative to a circle touches it.
std::optional<float> sweep_circle(Vec2 from, Vec2 motion, Vec2 centre, float radius) {
    Vec2 a = delta(centre, from);
    float c = len2(a) - radius * radius;
    if (c <= 0) return 0.0f;
    float b = dot(a, motion), dd = len2(motion);
    if (b >= 0 || dd < 1e-12f) return std::nullopt;
    float disc = b * b - dd * c;
    if (disc < 0) return std::nullopt;
    float t = (-b - std::sqrt(disc)) / dd;
    return t <= 1 ? std::optional(t) : std::nullopt;
}

float cool(float& timer) { return timer = std::max(0.0f, timer - kDt); }

} // namespace

World::World(const WorldConfig& cfg) : cfg_(cfg), rng_(cfg.seed) {
    if (cfg_.centre == Centre::Random) cfg_.centre = Centre(rng_.below(4));
    place_bodies();
}

void World::place_bodies() {
    switch (cfg_.centre) {
    case Centre::Star:
        body_count_ = 1;
        bodies_[0] = {{}, {}, kStarRadius, kStarMu, true};
        break;
    case Centre::DoubleStar: {
        body_count_ = 2;
        Vec2 p = polar(float(std::fmod(time_ * kTwinRate, double(kTau))), kTwinOrbit);
        bodies_[0] = {p, perp(p) * kTwinRate, kTwinRadius, kTwinMu, true};
        bodies_[1] = {-p, perp(p) * -kTwinRate, kTwinRadius, kTwinMu, true};
        break;
    }
    case Centre::BlackHole:
        body_count_ = 1;
        bodies_[0] = {{}, {}, kHoleRadius, kHoleMu, false};
        break;
    default: body_count_ = 0;
    }
}

Vec2 World::gravity(Vec2 at) const {
    Vec2 a;
    for (const Body& b : bodies()) a += pull_towards(at, b.pos, b.mu, b.radius);
    return a;
}

Vec2 World::comet_gravity(Vec2 at) const {
    return body_count_ ? gravity(at) : pull_towards(at, {}, kCometMu, 70);
}

const Body* World::body_at(Vec2 p, float margin) const {
    for (const Body& b : bodies())
        if (dist(p, b.pos) < b.radius + margin) return &b;
    return nullptr;
}

bool World::line_of_sight(Vec2 a, Vec2 b) const {
    const Vec2 line = to(a, b);
    for (const Body& k : bodies()) if (sweep_circle(a, line, k.pos, k.radius)) return false;
    for (const Comet& c : comets)
        if (c.hp > 0 && c.solid() && 2 * c.radius >= kShipLength && c.hit(a, line)) return false;
    return true;
}

float World::clearance(Vec2 at) const {
    float best = 1e9f;
    for (const Ship& s : ships) if (s.alive) best = std::min(best, distance(at, s.pos));
    for (const Body& b : bodies()) best = std::min(best, dist(at, b.pos) - b.radius);
    return best;
}

void World::spawn_ship(int slot, int team, Vec2 pos, float angle) {
    ships[slot].spawn(slot, team, pos, angle);
    hit_time_[slot] = -100;
}

void World::remove_ship(int slot) { ships[slot] = Ship{}; }

// --- walls ----------------------------------------------------------------------------------

namespace {
constexpr Vec2 kOutwards[4] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
float wall_at(Vec2 out) { return out.x != 0 ? kArenaW / 2 : kArenaH / 2; }

struct Lean { float depth = -1e9f; Vec2 at; }; // how far a shape sticks out, and where, relative to its origin
Lean lean(std::span<const Vec2> corners, Vec2 pos, Vec2 out) {
    Lean l;
    for (Vec2 v : corners) l.depth = std::max(l.depth, dot(pos + v, out) - wall_at(out));
    int n = 0;
    for (Vec2 v : corners) if (dot(pos + v, out) - wall_at(out) > l.depth - 0.8f) { l.at += v; ++n; } // a flat side rests on its middle
    l.at = l.at / float(std::max(n, 1));
    return l;
}
}

Vec2 World::inside(Vec2 p, float margin) const {
    if (!cfg_.walls) return wrap(p);
    return {std::clamp(p.x, margin - kArenaW / 2, kArenaW / 2 - margin), std::clamp(p.y, margin - kArenaH / 2, kArenaH / 2 - margin)};
}

float World::wall_ahead(Vec2 from, Vec2 motion) const {
    float t = 2;
    if (cfg_.walls)
        for (Vec2 out : kOutwards) {
            const float speed = dot(motion, out), gap = wall_at(out) - dot(from, out);
            if (speed > 0 && gap < speed) t = std::min(t, std::max(0.0f, gap / speed));
        }
    return t;
}

Vec2 World::bounced(Vec2 pos, Vec2& vel, float radius) const {
    if (cfg_.walls)
        for (Vec2 out : kOutwards) {
            const float depth = dot(pos, out) + radius - wall_at(out), speed = dot(vel, out);
            if (depth <= 0) continue;
            pos -= out * depth;
            if (speed > 0) vel -= out * (speed * (1 + kWallBounce));
        }
    return pos;
}

void World::hold(Ship& s) {
    if (!cfg_.walls || (std::abs(s.pos.x) + kShipReach < kArenaW / 2 && std::abs(s.pos.y) + kShipReach < kArenaH / 2)) return;
    const Rot r(s.angle);
    std::array<Vec2, size_t(kModules) * 4> corners;
    size_t n = 0;
    for (int i = 0; i < kModules; ++i)
        if (s.mod[size_t(i)].attached) for (Vec2 v : module_specs()[size_t(i)].shape) corners[n++] = r.to_world(v);
    for (Vec2 out : kOutwards) {
        const Lean l = lean({corners.data(), n}, s.pos, out);
        if (l.depth <= 0) continue;
        s.pos -= out * l.depth;
        const float speed = dot(s.vel, out);
        if (speed <= 0) continue;
        const float change = speed * (speed > 15 ? 1 + kWallBounce : 1.0f); // leaning on it does not rattle
        s.vel -= out * change;
        s.spin += std::clamp(cross(l.at - r.to_world(s.com), out * (-change * s.mass)) / s.inertia * 0.35f, -5.0f, 5.0f);
        if (speed > kRamFree) emit(EventType::Ram, s.pos + l.at, s.vel, speed * 0.008f, s.id);
    }
}

void World::hold(Comet& c) {
    if (!cfg_.walls || (std::abs(c.pos.x) + c.reach < kArenaW / 2 && std::abs(c.pos.y) + c.reach < kArenaH / 2)) return;
    const Outline corners = c.turned();
    for (Vec2 out : kOutwards) {
        const Lean l = lean(corners.points(), c.pos, out);
        if (l.depth <= 0) continue;
        c.pos -= out * l.depth;
        if (const float speed = dot(c.vel, out); speed > 0) c.push(c.pos + l.at, out * (-speed * (1 + kWallBounce) * c.mass()));
    }
}

// --- damage ---------------------------------------------------------------------------------

bool World::can_hurt(int by, const Ship& s) const {
    return by < 0 || by == s.id || cfg_.friendly_fire || hostile(by, s.id);
}

void World::damage(Ship& s, Module m, float amount, int by) {
    ModuleState& st = s.mod[int(m)];
    if (forecast_ || !s.alive || !st.attached || amount <= 0 || !can_hurt(by, s)) return;
    if (by >= 0 && by != s.id) {
        s.last_hit_by = by;
        hit_time_[s.id] = time_;
        stats[by].damage += std::min(amount, st.hp);
    }
    st.hp -= amount;
    if (st.hp <= 0) {
        detach(s, m, by);
    } else if (!st.burning && s.health(m) < kBurnBelow && rng_.chance(kIgniteChance)) {
        st.burning = true;
        emit(EventType::Ignite, s.world(module_specs()[int(m)].centre), s.vel, 0, s.id, int(m));
    }
}

void World::detach(Ship& s, Module root, int) {
    if (root == Module::Core) { destroy(s, false); return; }
    std::array<bool, kModules> gone{};
    gone[int(root)] = true;
    Rot r(s.angle);
    for (int i = 0; i < kModules; ++i) {
        const auto& spec = module_specs()[i];
        if (spec.parent >= 0 && gone[spec.parent]) gone[i] = true;
        if (!gone[i] || !s.mod[i].attached) continue;
        Vec2 arm = r.to_world(spec.centre - s.com);
        Vec2 v = s.vel + perp(arm) * s.spin + unit(arm) * rng_.range(15, 45) + polar(rng_.range(-kPi, kPi), 12);
        debris.push_back({next_id_++, Module(i), s.id, s.pos, v, s.angle, s.spin + rng_.range(-4, 4),
                          kDebrisLife * rng_.range(0.7f, 1.2f), s.mod[i].burning || rng_.chance(0.4f), false});
        s.mod[i] = {};
        emit(EventType::ModuleLost, s.world(spec.centre), v, spec.mass, s.id, i);
    }
    s.refresh();
}

void World::destroy(Ship& s, bool swallowed) {
    if (forecast_ || !s.alive) return;
    const bool melted = s.critical();
    // Whoever reduced a ship to a wreck gets the credit, however long the core lasts.
    int by = melted || time_ - hit_time_[s.id] < 6 ? s.last_hit_by : -1;
    s.alive = false;
    kills.push_back({s.id, by});
    if (by >= 0) ++stats[by].kills;
    if (swallowed) swallow(s.pos, s.vel, 30, s.id);
    else emit(EventType::ShipLost, s.pos, s.vel, 30, s.id);
    if (!swallowed) {
        Rot r(s.angle);
        for (int i = 0; i < kModules; ++i) {
            if (!s.mod[i].attached) continue;
            Vec2 arm = r.to_world(module_specs()[i].centre);
            debris.push_back({next_id_++, Module(i), s.id, s.pos,
                              s.vel * 0.7f + unit(arm) * rng_.range(30, 120) + polar(rng_.range(-kPi, kPi), 25), s.angle,
                              rng_.range(-6, 6), kDebrisLife * rng_.range(0.7f, 1.3f), rng_.chance(0.7f), false});
        }
        if (melted) blasts_.push_back({s.pos, kMeltdownBlast, kMeltdownDamage, -1});
        else blasts_.push_back({s.pos, 60, 4, -1});
    }
    for (auto& m : s.mod) m = {};
}

void World::blast(Vec2 at, float radius, float amount, int by) { blasts_.push_back({at, radius, amount, by}); }

void World::run_blasts() {
    if (forecast_) { blasts_.clear(); return; }
    // One blast can set off others (burning pylons, dying ships), so the list may grow while we work.
    for (size_t i = 0; i < blasts_.size() && i < 256; ++i) {
        const Blast b = blasts_[i];
        auto force = [&](float d) { // share of the damage left at distance d
            float x = std::clamp(d / b.radius, 0.0f, 1.0f);
            return b.heavy ? 1 - x * x * x * x : 1 - x;
        };
        emit(EventType::Blast, b.at, {}, b.radius);
        for (Ship& s : ships) {
            if (!s.alive || distance(b.at, s.pos) > b.radius + kShipReach || !can_hurt(b.by, s)) continue;
            s.vel += unit(to(b.at, s.pos)) * (std::min(9 * b.amount, 150.0f) * (1 - distance(b.at, s.pos) / (b.radius + kShipReach)));
            std::array<float, kModules> hurt{};
            for (int m = 0; m < kModules; ++m)
                if (s.mod[m].attached)
                    hurt[m] = b.amount * 0.4f * force(distance(b.at, s.world(module_specs()[m].centre)));
            for (int m = kModules - 1; m >= 0; --m) damage(s, Module(m), hurt[m], b.by);
        }
        for (Comet& c : comets) {
            float d = distance(b.at, c.pos) - c.radius;
            if (c.hp > 0 && c.solid() && d < b.radius) hurt_comet(c, b.amount * force(d), b.at);
        }
    }
    blasts_.clear();
}

void World::burn(Ship& s) {
    if (forecast_) return;
    for (int i = kModules - 1; i >= 0 && s.alive; --i) {
        ModuleState& m = s.mod[i];
        if (!m.attached || !m.burning) continue;
        if (rng_.chance(kBurnOut * kDt)) { m.burning = false; continue; }
        if (rng_.chance(kBurnSpread * kDt)) {
            int parent = module_specs()[i].parent;
            if (parent >= 0) s.mod[parent].burning = true;
        }
        int side = i == int(Module::PylonL) ? 0 : i == int(Module::PylonR) ? 1 : -1;
        if (side >= 0 && s.rack[side] > 0 && rng_.chance(kCookOff * kDt)) {
            s.rack[side] = 0;
            blasts_.push_back({s.world(module_specs()[i].centre), 26, 4, -1});
        }
        damage(s, Module(i), kBurnDamage * kDt, -1);
    }
}

// --- weapons --------------------------------------------------------------------------------

void World::update_lock(Ship& s, bool held) {
    // Launches happen here: homing when the lock completes, straight ahead on a quick tap.
    const bool ready = s.missile_wait <= 0 && s.missiles() > 0;
    if (!held) {
        if (s.aiming > 0 && s.aiming <= kMissileTap && !s.aim_spent && ready) launch(s, -1);
        s.aiming = 0;
        s.aim_spent = false;
        s.lock = 0;
        s.lock_target = -1;
        return;
    }
    s.aiming += kDt;
    if (s.missiles() == 0) { s.lock = 0; s.lock_target = -1; return; }

    // Keep the current target while it stays in the cone, otherwise take the one closest to the nose.
    auto off_nose = [&](const Ship& t) { return std::abs(wrap_angle(heading(to(s.pos, t.pos)) - s.angle)); };
    auto visible = [&](int i) {
        return ships[i].alive && hostile(s.id, i) && distance(s.pos, ships[i].pos) < kLockRange && off_nose(ships[i]) < kLockCone &&
               line_of_sight(s.pos, ships[i].pos);
    };
    if (s.lock_target >= 0 && !line_of_sight(s.pos, ships[s.lock_target].pos)) { // cover breaks the lock at once
        s.lock = 0;
        s.lock_target = -1;
    }
    if (s.lock_target >= 0 && visible(s.lock_target)) {
        float t = kLockTime * (s.has(Module::Nose) ? 1.0f : kBrokenNoseLock);
        s.lock = std::min(1.0f, s.lock + kDt / t);
        if (s.lock >= 1 && ready) {
            launch(s, s.lock_target);
            s.aim_spent = true; // keep holding to lock on again
            s.lock = 0;
        }
        return;
    }
    // Aim slipped: the lock fades instead of resetting.
    s.lock = std::max(0.0f, s.lock - kDt * kLockDecay);
    if (s.lock > 0 && s.lock_target >= 0 && ships[s.lock_target].alive) return;
    s.lock = 0;
    s.lock_target = -1;
    float best = kLockCone;
    for (int i = 0; i < kMaxShips; ++i)
        if (visible(i) && off_nose(ships[i]) < best) { best = off_nose(ships[i]); s.lock_target = i; }
}

void World::launch(Ship& s, int target) {
    int side = s.rack[0] >= s.rack[1] ? 0 : 1;
    --s.rack[side];
    s.missile_wait = kMissileInterval;
    Missile m;
    m.id = next_id_++;
    m.owner = s.id;
    m.pos = mount(s, Vec2{8, side ? -14.25f : 14.25f} * kShipScale);
    m.vel = s.vel + s.forward() * kMissileKick;
    m.angle = s.angle;
    m.life = kMissileLife;
    m.target = target;
    missiles.push_back(m);
    ++stats[s.id].missiles;
    emit(EventType::MissileLaunch, m.pos, m.vel, 0, s.id, target >= 0);
}

void World::weapons(Ship& s, const Input& in) {
    cool(s.cannon_wait); cool(s.missile_wait); cool(s.mine_wait); cool(s.flare_wait); cool(s.contact_wait);
    s.heat = std::max(0.0f, s.heat - kHeatCooling * kDt);
    if (s.overheated && s.heat < kHeatRestart) s.overheated = false;

    for (int side = 0; side < 2; ++side) {
        if (!s.has(side ? Module::PylonR : Module::PylonL) || s.rack[side] >= kMissilesPerPylon) { s.rack_reload[side] = 0; continue; }
        if ((s.rack_reload[side] += kDt) >= kMissileReload) { s.rack_reload[side] = 0; ++s.rack[side]; }
    }
    auto reload = [](int& n, int max, float& t, float period) {
        if (n >= max) t = 0;
        else if ((t += kDt) >= period) { t = 0; ++n; }
    };
    reload(s.mines, kMaxMines, s.mine_reload, kMineReload);
    reload(s.flares, kMaxFlares, s.flare_reload, kFlareReload);
    update_lock(s, in.missile);

    const bool nose = s.has(Module::Nose);
    if (s.overheated) s.burst = 0;
    else if (in.fire && s.burst == 0 && s.cannon_wait <= 0) s.burst = kBurstShots;
    if (s.burst > 0 && s.cannon_wait <= 0) {
        s.cannon_wait = --s.burst > 0 ? kCannonInterval : kBurstPause;
        s.heat += kHeatPerShot;
        if (s.heat >= 1) { s.heat = 1; s.overheated = true; emit(EventType::Overheat, s.pos, s.vel, 0, s.id); }
        Vec2 at = mount(s, {(nose ? 22.0f : 10.0f) * kShipScale, 0});
        Rng luck(uint64_t(ticks_) * 8 + uint64_t(s.id)); // the same for server and client
        float a = s.angle + luck.gauss() * (nose ? kCannonSpread : kBrokenNoseSpread);
        bullets.push_back({at, s.vel + polar(a, kBulletSpeed), kBulletLife, s.id});
        ++stats[s.id].shots;
        emit(EventType::Shot, at, s.vel, 0, s.id);
    }
    if (in.mine && s.mine_wait <= 0 && s.mines > 0) {
        --s.mines;
        s.mine_wait = kMineInterval;
        Vec2 at = mount(s, {-24 * kShipScale, 0});
        mines.push_back({next_id_++, s.id, at, s.vel * kMineCarry, 0});
        emit(EventType::MineDrop, at, s.vel, 0, s.id);
    }
    if (in.flare && s.flare_wait <= 0 && s.flares > 0) {
        --s.flares;
        s.flare_wait = kFlareInterval;
        Vec2 at = mount(s, {-20 * kShipScale, 0});
        float side = ticks_ & 1 ? 1.0f : -1.0f;
        flares.push_back({next_id_++, s.id, at, s.vel * 0.6f - s.forward() * 60 + perp(s.forward()) * (side * 70), kFlareLife});
        for (Missile& m : missiles)
            if (!forecast_ && m.target == s.id && distance(m.pos, at) < kFlareRange && rng_.chance(kFlareChance)) m.flare = flares.back().id;
        emit(EventType::FlareDrop, at, s.vel, 0, s.id);
    }
}

// --- moving things --------------------------------------------------------------------------

void World::move_bullets() {
    for (Bullet& b : bullets) {
        b.vel += gravity(b.pos) * kDt;
        Vec2 step = b.vel * kDt;
        const float wall = wall_ahead(b.pos, step);
        float best = wall;
        int kind = 0, index = 0;
        Module module{};
        for (Ship& s : ships) {
            if (!s.alive || s.id == b.owner || !can_hurt(b.owner, s)) continue;
            Vec2 rel = step - s.vel * kDt; // ships have already moved this tick
            if (auto h = s.trace(b.pos + step - rel, rel); h && h->t < best) { best = h->t; kind = 1; index = s.id; module = h->module; }
        }
        for (size_t i = 0; i < comets.size(); ++i) {
            const Comet& c = comets[i];
            if (c.hp <= 0 || !c.solid()) continue;
            if (auto t = c.hit(b.pos, step); t && *t < best) { best = *t; kind = 2; index = int(i); }
        }
        Vec2 at = inside(b.pos + step * std::min(best, 1.0f));
        const Vec2 flying = b.vel;
        b.pos = inside(bounced(b.pos + step, b.vel, 1)); // ricochets
        b.life -= kDt;
        if (kind == 0) {
            if (body_at(b.pos)) b.life = 0;
            continue;
        }
        b.life = 0;
        if (kind == 1) {
            ++stats[b.owner].bullet_hits;
            emit(EventType::Hit, at, flying, kBulletDamage, index, int(module));
            damage(ships[index], module, kBulletDamage, b.owner);
        } else {
            comets[index].push(at, (flying - comets[index].vel) * kBulletMass);
            hurt_comet(comets[index], kBulletDamage, at);
        }
    }
    std::erase_if(bullets, [](const Bullet& b) { return b.life <= 0; });
}

void World::move_missiles() {
    for (Missile& m : missiles) {
        // Proportional navigation: turn in step with how fast the sight line to the target rotates.
        std::optional<std::pair<Vec2, Vec2>> goal;
        if (m.flare >= 0) {
            for (const Flare& f : flares) if (f.id == m.flare) goal = {f.pos, f.vel};
        } else if (m.target >= 0 && ships[m.target].alive) {
            goal = {ships[m.target].pos, ships[m.target].vel};
        }
        const float flown = kMissileLife - m.life;
        if (goal && flown > kMissileArm) {
            Vec2 r = to(m.pos, goal->first), v = goal->second - m.vel;
            float sight = cross(r, v) / std::max(len2(r), 100.0f);
            float off = wrap_angle(heading(r) - m.angle);
            float rate = kMissileNav * sight + 2.5f * off;
            m.angle = wrap_angle(m.angle + std::clamp(rate, -kMissileTurn, kMissileTurn) * kDt);
        }
        Vec2 f = polar(m.angle);
        m.vel += (f * kMissileAccel + gravity(m.pos)) * kDt;
        // Fins: sideways slip dies out, top speed is limited.
        Vec2 slip = m.vel - f * dot(m.vel, f);
        m.vel -= slip * (5 * kDt);
        if (float v = len(m.vel); v > kMissileSpeed) m.vel *= 1 - (1 - kMissileSpeed / v) * 6 * kDt;

        Vec2 step = m.vel * kDt;
        m.life -= kDt;
        const float wall = wall_ahead(m.pos, step);
        float best = wall;
        int ship = -1;
        Comet* rock = nullptr;
        Module module{};
        for (Ship& s : ships) {
            if (!s.alive || s.id == m.owner || !can_hurt(m.owner, s)) continue;
            Vec2 rel = step - s.vel * kDt;
            if (auto h = s.trace(m.pos + step - rel, rel); h && h->t < best) { best = h->t; ship = s.id; module = h->module; }
        }
        bool bang = wall <= 1; // missiles do not bounce
        for (Comet& c : comets)
            if (c.hp > 0 && c.solid())
                if (auto t = c.hit(m.pos, step); t && *t < best) { best = *t; ship = -1; rock = &c; bang = true; }
        m.pos = inside(m.pos + step * std::min(best, 1.0f));
        if (rock) rock->push(m.pos, (m.vel - rock->vel) * kMissileMass);
        if (ship >= 0) {
            ++stats[m.owner].missile_hits;
            emit(EventType::Hit, m.pos, m.vel, kMissileDamage, ship, int(module));
            damage(ships[ship], module, kMissileDamage, m.owner);
            bang = true;
        }
        if (m.flare >= 0 && goal && distance(m.pos, goal->first) < 14) bang = true;
        if (body_at(m.pos)) { swallow(m.pos, m.vel, 7); m.life = -1; }
        else if (bang || m.life <= 0) {
            blasts_.push_back({m.pos, kMissileBlast, kMissileBlastDamage, m.owner});
            m.life = -1;
        }
    }
    std::erase_if(missiles, [](const Missile& m) { return m.life <= 0; });
}

void World::move_mines() {
    for (Mine& m : mines) {
        m.vel = (m.vel + gravity(m.pos) * (0.25f * kDt)) * (1 - 0.8f * kDt);
        m.pos = inside(bounced(m.pos + m.vel * kDt, m.vel, 6));
        m.age += kDt;
        if (body_at(m.pos)) { swallow(m.pos, m.vel, 8); m.age = -1; }
        else if (m.age >= kMineFuse && forecast_) m.age = kMineFuse; // the bang comes from the server
        else if (m.age >= kMineFuse) {
            blasts_.push_back({m.pos, kMineBlast, kMineDamage, m.owner, true});
            m.age = -1;
        }
    }
}

void World::move_flares() {
    for (Flare& f : flares) {
        f.vel = (f.vel + gravity(f.pos) * kDt) * (1 - 0.8f * kDt);
        f.pos = inside(bounced(f.pos + f.vel * kDt, f.vel, 2));
        f.life -= kDt;
    }
    std::erase_if(flares, [](const Flare& f) { return f.life <= 0; });
}

void World::move_debris() {
    // A hit can tear off more debris and so move the whole list: go by index, take a fresh reference
    // each round, and do not touch d after damage().
    for (size_t i = 0, n = debris.size(); i < n; ++i) {
        Debris& d = debris[i];
        d.vel = (d.vel + gravity(d.pos) * kDt) * (1 - 0.06f * kDt);
        Vec2 c = module_specs()[int(d.module)].centre; // debris spins about its own middle
        Vec2 mid = bounced(d.pos + Rot(d.angle).to_world(c) + d.vel * kDt, d.vel, 5);
        d.angle = wrap_angle(d.angle + d.spin * kDt);
        d.pos = mid - Rot(d.angle).to_world(c);
        if (!cfg_.walls) d.pos = wrap(d.pos); // the middle is inside; the origin it is drawn from need not be
        d.life -= kDt;
        if (!forecast_ && d.burning && rng_.chance(0.25f * kDt)) d.burning = false;
        if (body_at(mid)) { swallow(mid, d.vel, 5); d.life = 0; continue; }
        if (d.spent) continue;
        for (Ship& s : ships) {
            if (!s.alive || (s.id == d.owner && d.life > kDebrisLife * 0.6f)) continue;
            auto hit = s.touch(inside(mid), 4);
            float speed = len(d.vel - s.vel);
            if (!hit || speed < 90) continue;
            d.spent = true;
            d.vel = s.vel + hit->normal * (speed * 0.4f);
            emit(EventType::Ram, hit->point, s.vel, 0.6f, s.id);
            damage(s, hit->module, speed * 0.004f, -1);
            break;
        }
    }
    std::erase_if(debris, [](const Debris& d) { return d.life <= 0; });
}

// --- comets ---------------------------------------------------------------------------------

namespace {
constexpr float kIce[4] = {0, 2, 4, 6}, kStone[4] = {0, 1, 3, 5}; // full-size bodies' worth, by comet setting
}

void World::add_rock(Rock kind, bool ready) {
    const bool meteor = kind == Rock::Meteor;
    for (int attempt = 0; attempt < 40; ++attempt) {
        float r = rng_.range(170, 375), a = rng_.range(-kPi, kPi);
        Vec2 p = meteor ? Vec2{rng_.range(-kArenaW / 2, kArenaW / 2), rng_.range(-kArenaH / 2, kArenaH / 2)} : polar(a, r);
        if (cfg_.walls) p = inside(p, 50);
        if (clearance(p) < (ready ? 130.0f : 220.0f)) continue;
        bool blocked = false;
        for (const Comet& c : comets) blocked |= distance(c.pos, p) < c.reach + 50;
        if (blocked) continue;
        Vec2 v;
        if (meteor) {
            v = polar(rng_.range(-kPi, kPi), rng_.range(kMeteorSpeedMin, kMeteorSpeedMax));
        } else {
            // Near-circular orbit; at the rim, where gravity fades out, a minimum speed keeps it moving.
            float speed = std::max(std::sqrt(len(comet_gravity(p)) * r), 50.0f) * rng_.range(0.85f, 1.12f);
            v = perp(unit(p)) * (rng_.chance(0.85f) ? speed : -speed);
        }
        Comet c = Comet::make(kind, p, v, (meteor ? kMeteorRadius : kCometRadius) * rng_.range(0.85f, 1.15f), rng_.next());
        c.id = c.family = next_id_++;
        c.spin = rng_.range(-0.6f, 0.6f) * (meteor ? 2.5f : 1.0f);
        c.age = ready ? kCometFadeIn : 0;
        comets.push_back(c);
        return;
    }
}

void World::seed_comets() {
    const int level = std::clamp(cfg_.comets, 0, 3);
    for (int i = 0; i < int(kIce[level]); ++i) add_rock(Rock::Comet, true);
    for (int i = 0; i < int(kStone[level]); ++i) add_rock(Rock::Meteor, true);
}

void World::hurt_comet(Comet& c, float amount, Vec2 at) {
    if (forecast_ || c.hp <= 0) return;
    c.hp -= amount;
    emit(EventType::CometHit, at, c.vel, amount);
    if (c.hp <= 0) break_comet(c, -c.hp / c.toughness());
}

void World::swallow(Vec2 pos, Vec2 vel, float size, int ship) {
    const Body* b = body_at(pos, 40);
    emit(EventType::Swallowed, pos, vel, size, ship, b && b->hot);
}

void World::break_comet(Comet& c, float overkill, bool drops) {
    c.hp = 0;
    emit(EventType::CometBreak, c.pos, c.vel, c.radius, -1, c.size() + (c.rock == Rock::Meteor ? 10 : 0));
    if (drops && rng_.chance(kDropChance[c.size()])) {
        packs.push_back({next_id_++, rng_.chance(0.5f) ? PackKind::Repair : PackKind::Ammo, c.pos, c.vel * 0.5f, kPackLife});
        emit(EventType::PackDrop, c.pos, c.vel);
    }
    if (!c.breakable()) return;
    // The pieces start exactly where they were in the whole and spread like a slow zoom: each moves
    // in proportion to its distance from the middle. So the seams open evenly, no two pieces run into
    // each other, and since those distances balance out, total momentum stays the same.
    const Fracture f = c.fracture();
    const float spread = kRockSpread * (1 + std::min(1.5f, overkill));
    const Rot turn(c.angle);
    for (int i = 0; i < f.pieces; ++i) {
        Comet p;
        p.rock = c.rock;
        p.id = next_id_++;
        p.family = c.id;
        p.pos = c.pos;
        p.angle = c.angle;
        p.set_outline(f.piece[size_t(i)]);
        const Vec2 arm = turn.to_world(centroid(f.piece[size_t(i)].points()));
        p.vel = c.vel + arm * spread + perp(arm) * c.spin;
        p.spin = c.spin + rng_.range(-0.5f, 0.5f);
        p.age = kCometFadeIn;
        p.shape = rng_.next();
        p.tone = piece_tone(c, i);
        p.grain = c.grain + centroid(f.piece[size_t(i)].points());
        p.hp = p.toughness();
        fragments_.push_back(p);
    }
}

void World::move_comets() {
    for (Comet& c : comets) {
        if (c.hp <= 0) continue;
        c.vel += (c.rock == Rock::Comet ? comet_gravity(c.pos) : gravity(c.pos)) * kDt;
        c.pos = inside(c.pos + c.vel * kDt);
        hold(c);
        c.angle = wrap_angle(c.angle + c.spin * kDt);
        c.age += kDt;
        c.apart += kDt;
        if (forecast_) continue;
        if (body_at(c.pos, 0.70f * c.radius)) {
            swallow(c.pos, c.vel, c.radius);
            events.back().rock = c.id;
            c.hp = 0;
            continue;
        }
        for (const Body& b : bodies()) {
            if (b.hot || !c.solid() || !c.breakable()) continue; // the smallest pieces hold and fall in
            const float d = dist(c.pos, b.pos), tide = 2 * b.mu * c.radius / (d * d * d);
            if (tide < kTide) continue;
            const float strain = tide / kTide;
            c.hp -= c.toughness() * kTideDamage * strain * strain * kDt;
            if (c.hp <= 0) break_comet(c, 0.6f, false);
        }
    }
    // Comets bounce off each other without harm.
    for (size_t i = 0; i < comets.size(); ++i)
        for (size_t j = i + 1; j < comets.size(); ++j) {
            Comet &a = comets[i], &b = comets[j];
            if (a.hp <= 0 || b.hp <= 0 || !a.solid() || !b.solid()) continue;
            if (a.family == b.family && std::min(a.apart, b.apart) < kFamilyPeace) continue;
            const Vec2 d = delta(a.pos, b.pos);
            if (len(d) > a.reach + b.reach) continue;
            const Outline pa = a.turned();
            Outline pb = b.turned();
            for (Vec2& v : pb.p) v += d;
            const auto hit = overlap(pa.points(), pb.points());
            if (!hit) continue;
            const Vec2 n = hit->normal;
            float ma = a.mass(), mb = b.mass(), sum = ma + mb;
            a.pos = inside(a.pos - n * (hit->depth * mb / sum));
            b.pos = inside(b.pos + n * (hit->depth * ma / sum));
            float vn = dot(b.vel - a.vel, n);
            if (vn >= 0) continue;
            float j_ = -1.7f * vn * ma * mb / sum;
            a.vel -= n * (j_ / ma);
            b.vel += n * (j_ / mb);
        }
    for (Ship& s : ships) {
        if (!s.alive) continue;
        for (Comet& c : comets) {
            if (c.hp <= 0 || !c.solid()) continue;
            auto hit = s.touch(c.pos, c.turned().points(), c.reach);
            if (!hit) continue;
            float mc = c.mass(), sum = mc + s.mass;
            s.pos = inside(s.pos - hit->normal * (hit->depth * mc / sum));
            c.pos = inside(c.pos + hit->normal * (hit->depth * s.mass / sum));
            float vn = dot(c.vel - s.vel, hit->normal);
            if (vn >= 0) continue;
            float j = -1.45f * vn * mc * s.mass / sum;
            s.vel -= hit->normal * (j / s.mass);
            c.push(hit->point, hit->normal * j);
            Vec2 arm = delta(s.world(s.com), hit->point);
            s.spin += std::clamp(cross(arm, hit->normal * -j) / s.inertia * 0.35f, -5.0f, 5.0f);
            float hurt = std::max(0.0f, -vn - kRamFree) * kRamDamage * std::clamp(c.radius / 21, 0.5f, 1.6f);
            if (s.contact_wait > 0 || hurt <= 0) continue;
            s.contact_wait = kContactCooldown;
            emit(EventType::Ram, hit->point, s.vel, hurt, s.id);
            hurt_comet(c, hurt * 0.8f, hit->point);
            damage(s, hit->module, hurt, -1);
            if (!s.alive) break;
        }
    }
    std::erase_if(comets, [](const Comet& c) { return c.hp <= 0; });
    comets.insert(comets.end(), fragments_.begin(), fragments_.end());
    fragments_.clear();

    if (!forecast_ && (comet_timer_ += kDt) > kCometGap) {
        comet_timer_ = 0;
        const int level = std::clamp(cfg_.comets, 0, 3);
        for (Rock kind : {Rock::Comet, Rock::Meteor}) {
            const float full = kind == Rock::Meteor ? kMeteorRadius : kCometRadius;
            float have = 0;
            for (const Comet& c : comets) if (c.rock == kind) have += c.radius * c.radius / (full * full);
            if (have + 0.6f < (kind == Rock::Meteor ? kStone : kIce)[level]) add_rock(kind, false);
        }
    }
}

void World::move_packs() {
    for (Pack& p : packs) {
        p.vel = (p.vel + gravity(p.pos) * (0.3f * kDt)) * (1 - 0.5f * kDt);
        p.pos = inside(bounced(p.pos + p.vel * kDt, p.vel, 9));
        p.life -= kDt;
        if (body_at(p.pos)) { swallow(p.pos, p.vel, 8); p.life = 0; }
        for (Ship& s : ships) {
            if (forecast_ || !s.alive || p.life <= 0 || distance(p.pos, s.pos) > kPackReach + kShipReach) continue;
            if (p.kind == PackKind::Repair) s.repair();
            else s.restock();
            ++stats[s.id].packs;
            p.life = 0;
            emit(EventType::PackTaken, p.pos, s.vel, 0, s.id, int(p.kind));
        }
    }
    std::erase_if(packs, [](const Pack& p) { return p.life <= 0; });
}

void World::collide_ships() {
    for (int i = 0; i < kMaxShips; ++i)
        for (int j = i + 1; j < kMaxShips; ++j) {
            Ship &a = ships[i], &b = ships[j];
            if (!a.alive || !b.alive) continue;
            auto hit = a.touch(b);
            if (!hit) continue;
            float sum = a.mass + b.mass;
            a.pos = inside(a.pos - hit->normal * (hit->depth * b.mass / sum));
            b.pos = inside(b.pos + hit->normal * (hit->depth * a.mass / sum));
            float vn = dot(b.vel - a.vel, hit->normal);
            if (vn >= 0) continue;
            float k = -1.4f * vn * a.mass * b.mass / sum;
            a.vel -= hit->normal * (k / a.mass);
            b.vel += hit->normal * (k / b.mass);
            a.spin += std::clamp(cross(delta(a.world(a.com), hit->point), hit->normal * -k) / a.inertia * 0.35f, -5.0f, 5.0f);
            b.spin += std::clamp(cross(delta(b.world(b.com), hit->point), hit->normal * k) / b.inertia * 0.35f, -5.0f, 5.0f);
            float hurt = std::max(0.0f, -vn - kRamFree) * kRamDamage;
            if (hurt <= 0 || a.contact_wait > 0 || b.contact_wait > 0) continue;
            a.contact_wait = b.contact_wait = kContactCooldown;
            emit(EventType::Ram, hit->point, (a.vel + b.vel) * 0.5f, hurt, i);
            // The module b is hit at is whichever sits closest to the contact point.
            auto other = b.touch(hit->point, 6);
            Module ma = hit->module, mb = other ? other->module : Module::Core;
            damage(a, ma, hurt, j);
            damage(b, mb, hurt, i);
        }
}

void World::step(const Inputs& in) {
    events.clear();
    kills.clear();
    set_ticks(ticks_ + 1);

    for (Ship& s : ships) {
        if (!s.alive) continue;
        bool was = s.boost_left > 0;
        const Vec2 from = s.pos;
        s.fly(in[s.id], gravity(s.pos));
        if (cfg_.walls) s.pos = from + delta(from, s.pos); // undo any wrapping
        hold(s);
        if (!was && s.boost_left > 0) emit(EventType::Boost, s.pos, s.vel, 0, s.id);
    }
    for (Ship& s : ships) if (s.alive && (!forecast_ || s.id == pilot_)) weapons(s, in[s.id]);
    move_bullets();
    move_missiles();
    move_mines();
    move_flares();
    move_debris();
    move_comets();
    move_packs();
    collide_ships();
    for (Comet& c : comets) hold(c); // collisions may have pushed them out again
    for (Ship& s : ships) {
        if (!s.alive) continue;
        hold(s);
        burn(s);
        if (s.critical()) damage(s, Module::Core, kMeltdown * kDt, -1);
        for (const Body& b : bodies()) {
            float d = dist(s.pos, b.pos);
            if (!s.alive) break;
            if (d < b.radius + 14) { destroy(s, true); break; }
            float reach = b.radius * kHeatZone;
            if (b.hot && d < reach) {
                float heat = kHeatDamage * (reach - d) / (reach - b.radius) * kDt;
                for (int m = kModules - 1; m >= 0; --m) damage(s, Module(m), heat, -1);
            }
        }
    }
    run_blasts();
    std::erase_if(mines, [](const Mine& m) { return m.age < 0; });
    // Comets broken by blasts release their pieces next tick, in move_comets().
}

} // namespace sim
