// SPDX-License-Identifier: MIT
#include "ship.hpp"

namespace sim {
namespace {

ModuleSpec spec(const char* name, Module parent, float hp, float mass, std::array<Vec2, 4> s, bool root = false) {
    ModuleSpec m{name, root ? -1 : int(parent), hp, mass, s, {}};
    for (Vec2& v : m.shape) { v *= tune::kShipScale; m.centre += v * 0.25f; }
    return m;
}

ModuleSpec mirrored(const char* name, Module parent, const ModuleSpec& left) {
    std::array<Vec2, 4> s;
    for (int i = 0; i < 4; ++i) s[i] = Vec2{left.shape[3 - i].x, -left.shape[3 - i].y} / tune::kShipScale;
    return spec(name, parent, left.hp, left.mass, s);
}

std::array<ModuleSpec, kModules> build() {
    using M = Module;
    const auto inner = spec("left inner wing", M::Core, 6, 1.0f, {{{5, 4}, {-1, 11}, {-7, 11}, {-7, 4}}});
    const auto outer = spec("left outer wing", M::InnerL, 4, 0.6f, {{{-1, 11}, {-6, 19}, {-10, 19}, {-7, 11}}});
    const auto pylon = spec("left pylon", M::OuterL, 3, 0.4f, {{{5, 13}, {5, 15.5f}, {-8, 15.5f}, {-8, 13}}});
    const auto engine = spec("left engine", M::Core, 5, 1.2f, {{{-6, 3}, {-6, 8}, {-18, 7}, {-18, 3}}});
    return {
        spec("core", M::Core, 11, 3.0f, {{{8, -4}, {8, 4}, {-9, 4}, {-9, -4}}}, true),
        spec("nose", M::Core, 6, 1.0f, {{{8, -4}, {21, -1}, {21, 1}, {8, 4}}}),
        inner,
        mirrored("right inner wing", M::Core, inner),
        outer,
        mirrored("right outer wing", M::InnerR, outer),
        pylon,
        mirrored("right pylon", M::OuterR, pylon),
        engine,
        mirrored("right engine", M::Core, engine),
        spec("fore thrusters", M::Core, 3, 0.3f, {{{7, -5.5f}, {7, 5.5f}, {3, 7}, {3, -7}}}),
        spec("aft thrusters", M::Core, 3, 0.3f, {{{-9, -2.5f}, {-9, 2.5f}, {-16, 2}, {-16, -2}}}),
    };
}

struct Totals {
    float mass = 0, hp = 0;
};
const Totals& totals() {
    static const Totals t = [] {
        Totals r;
        for (auto& s : module_specs()) { r.mass += s.mass; r.hp += s.hp; }
        return r;
    }();
    return t;
}

using Quad = std::array<Vec2, 4>;

} // namespace

const std::array<ModuleSpec, kModules>& module_specs() {
    static const auto specs = build();
    return specs;
}

void Ship::spawn(int id_, int team_, Vec2 pos_, float angle_) {
    *this = Ship{};
    id = id_;
    team = team_;
    pos = wrap(pos_);
    angle = angle_;
    alive = true;
    for (int i = 0; i < kModules; ++i) mod[i] = {module_specs()[i].hp, true, false};
    rack = {tune::kMissilesPerPylon, tune::kMissilesPerPylon};
    mines = tune::kMaxMines;
    flares = tune::kMaxFlares;
    refresh();
}

float Ship::health(Module m) const {
    const auto& s = mod[int(m)];
    return s.attached ? std::clamp(s.hp / module_specs()[int(m)].hp, 0.0f, 1.0f) : 0.0f;
}

float Ship::hull() const {
    float hp = 0;
    for (auto& m : mod) if (m.attached) hp += std::max(m.hp, 0.0f);
    return hp / totals().hp;
}

void Ship::refresh() {
    const auto& specs = module_specs();
    mass = 0;
    com = {};
    for (int i = 0; i < kModules; ++i)
        if (mod[i].attached) { mass += specs[i].mass; com += specs[i].centre * specs[i].mass; }
    if (mass <= 0) { mass = inertia = 1; com = {}; return; }
    com = com / mass;
    inertia = 0;
    for (int i = 0; i < kModules; ++i)
        if (mod[i].attached) inertia += specs[i].mass * (len2(specs[i].centre - com) + 14.0f * tune::kShipScale * tune::kShipScale);

    const float per_engine = tune::kThrustAccel * totals().mass * 0.5f;
    float force = 0, torque = 0;
    for (Module m : {Module::EngineL, Module::EngineR})
        if (has(m)) { force += per_engine; torque -= per_engine * (specs[int(m)].centre.y - com.y); }
    thrust_accel = force / mass;
    pull = torque / inertia * (has(Module::EngineL) == has(Module::EngineR) ? tune::kPullResidual : tune::kPullOneEngine);
    steer = tune::kSteerBase + (1 - tune::kSteerBase) * 0.5f * (float(has(Module::SteerFore)) + float(has(Module::SteerAft)));
    auto with_wing = [&](Module inner, Module outer) { return !has(inner) ? 0.0f : has(outer) ? 1.0f : tune::kSteerNoTip; };
    right = with_wing(Module::InnerL, Module::OuterL);
    left = with_wing(Module::InnerR, Module::OuterR);
    if (left + right <= 0) left = right = tune::kSteerNoWings;
    if (!has(Module::PylonL)) rack[0] = 0;
    if (!has(Module::PylonR)) rack[1] = 0;
}

float Ship::full_shield() { return totals().hp * tune::kShield; }

void Ship::repair() {
    if (hull() >= tune::kShieldFrom) shield = full_shield();
    // What a crippled ship misses most comes back first.
    for (Module m : {Module::EngineL, Module::EngineR, Module::SteerFore, Module::SteerAft, Module::Nose, Module::InnerL,
                     Module::InnerR, Module::OuterL, Module::OuterR, Module::PylonL, Module::PylonR}) {
        const int parent = module_specs()[int(m)].parent;
        if (has(m) || !mod[parent].attached) continue;
        mod[int(m)].attached = true;
        break;
    }
    for (int i = 0; i < kModules; ++i) {
        if (!mod[i].attached) continue;
        const float full = module_specs()[i].hp;
        mod[i].hp = std::min(full, mod[i].hp + full * tune::kPackRepair);
        mod[i].burning = false;
    }
    refresh();
}

void Ship::restock() {
    for (int side = 0; side < 2; ++side)
        if (has(side ? Module::PylonR : Module::PylonL)) rack[side] = tune::kMissilesPerPylon;
    mines = tune::kMaxMines;
    flares = tune::kMaxFlares;
    guns = std::min(guns + 1, tune::kMaxGuns);
    heat = 0;
    overheated = false;
}

void Ship::fly(const Input& in, Vec2 external) {
    const float dt = tune::kDt;
    const bool dead = stun > 0; // no engines
    const float slowed_by = special == Special::Lance && charge > 0 ? tune::kLanceTurn : 1.0f;
    const float turn = std::clamp(in.turn, -1.0f, 1.0f) * (in.turn > 0 ? left : right) * slowed_by;
    const float throttle = dead ? 0.0f : std::clamp(in.thrust, 0.0f, 1.0f);
    stun = std::max(0.0f, stun - dt);

    boost_wait = std::max(0.0f, boost_wait - dt);
    boost_left = dead ? 0.0f : std::max(0.0f, boost_left - dt);
    const float engines = 0.5f * (float(has(Module::EngineL)) + float(has(Module::EngineR)));
    if (in.boost && !dead && boost_wait <= 0 && engines > 0) {
        boost_left = tune::kBoostTime;
        boost_wait = tune::kBoostCooldown;
    }
    const bool boosting = boost_left > 0 && engines > 0;

    // Steering drives the spin towards a target; lopsided thrust pushes it off that target.
    float want = turn * tune::kTurnRate * steer;
    float limit = tune::kTurnAccel * steer;
    float push = std::clamp((want - spin) * tune::kTurnResponse, -limit, limit);
    thrusting = boosting ? 1.0f : throttle;
    spin += (push + pull * thrusting) * dt;

    Vec2 accel = external;
    accel += forward() * (thrust_accel * throttle);
    if (boosting) accel += forward() * (tune::kBoostAccel * engines);
    reversing = 0;
    if (in.reverse > 0 && !boosting && !dead) {
        const float backwards = -dot(vel, forward());
        reversing = std::min(in.reverse, 1.0f) * (has(Module::SteerFore) ? 1.0f : tune::kReverseWorn) * std::clamp((tune::kReverseCap - backwards) / 30, 0.0f, 1.0f);
        accel -= forward() * (tune::kReverseAccel * reversing);
    }
    turning += (turn - turning) * std::min(1.0f, 14 * dt);
    vel += accel * dt;

    const float speed = len(vel);
    const float cap = boosting ? tune::kBoostCap : tune::kSpeedCap;
    float slowed = speed * (1 - tune::kLinearDamping * dt);
    if (slowed > cap) slowed -= (slowed - cap) * tune::kOverspeedDrag * dt;
    if (speed > 1e-6f) vel *= slowed / speed;

    // Rotate about the centre of mass, so a ship missing a wing visibly swings around what is left.
    Vec2 centre = pos + Rot(angle).to_world(com) + vel * dt;
    angle = wrap_angle(angle + spin * dt);
    pos = wrap(centre - Rot(angle).to_world(com));
}

std::optional<Ship::Hit> Ship::trace(Vec2 from, Vec2 motion) const {
    Rot r(angle);
    Vec2 a = r.to_local(delta(pos, from)), d = r.to_local(motion);
    // Cheap reject: closest approach of the segment to the hull origin.
    float dd = len2(d), t = dd > 0 ? std::clamp(-dot(a, d) / dd, 0.0f, 1.0f) : 0.0f;
    if (len2(a + d * t) > kShipReach * kShipReach) return std::nullopt;

    std::optional<Hit> best;
    for (int i = 0; i < kModules; ++i) {
        if (!mod[i].attached) continue;
        if (auto at = enter(module_specs()[i].shape, a, d); at && (!best || *at < best->t)) best = Hit{Module(i), *at};
    }
    return best;
}

std::optional<Ship::Contact> Ship::touch(Vec2 centre, float radius) const {
    Vec2 rel = delta(pos, centre);
    if (len2(rel) > (kShipReach + radius) * (kShipReach + radius)) return std::nullopt;
    Rot r(angle);
    Vec2 c = r.to_local(rel);
    std::optional<Contact> best;
    for (int i = 0; i < kModules; ++i) {
        if (!mod[i].attached) continue;
        const auto& s = module_specs()[i].shape;
        bool inside = true;
        float d2 = 1e18f, edge = -1e9f;
        Vec2 near, edge_n;
        for (int k = 0; k < 4; ++k) {
            Vec2 e = s[(k + 1) % 4] - s[k], n = unit({e.y, -e.x});
            float side = dot(c - s[k], n);
            if (side > 0) inside = false;
            if (side > edge) { edge = side; edge_n = n; }
            Vec2 p = s[k] + e * std::clamp(dot(c - s[k], e) / len2(e), 0.0f, 1.0f);
            if (len2(c - p) < d2) { d2 = len2(c - p); near = p; }
        }
        float gap = inside ? edge : std::sqrt(d2);
        if (gap >= radius) continue;
        Vec2 n = inside ? edge_n : unit(c - near, edge_n);
        if (!best || radius - gap > best->depth)
            best = Contact{Module(i), r.to_world(n), radius - gap, wrap(pos + r.to_world(near))};
    }
    return best;
}

std::optional<Ship::Contact> Ship::touch(Vec2 at, std::span<const Vec2> shape, float reach) const {
    const Vec2 rel = delta(pos, at);
    if (len2(rel) > (kShipReach + reach) * (kShipReach + reach)) return std::nullopt;
    const Rot r(angle);
    Outline other;
    for (Vec2 v : shape) other.add(rel + v);
    std::optional<Contact> best;
    for (int i = 0; i < kModules; ++i) {
        if (!mod[i].attached) continue;
        Quad mine;
        for (size_t k = 0; k < 4; ++k) mine[k] = r.to_world(module_specs()[i].shape[k]);
        auto hit = overlap(mine, other.points());
        if (!hit || (best && hit->depth <= best->depth)) continue;
        Vec2 tip = mine[0]; // the corner that went in deepest
        for (Vec2 v : mine) if (dot(v, hit->normal) > dot(tip, hit->normal)) tip = v;
        best = Contact{Module(i), hit->normal, hit->depth, wrap(pos + tip)};
    }
    return best;
}

std::optional<Ship::Contact> Ship::touch(const Ship& o) const {
    if (dist(pos, o.pos) > 2 * kShipReach) return std::nullopt;
    const Rot r(o.angle);
    std::optional<Contact> best;
    for (int j = 0; j < kModules; ++j) {
        if (!o.mod[j].attached) continue;
        Quad theirs;
        for (size_t k = 0; k < 4; ++k) theirs[k] = r.to_world(module_specs()[j].shape[k]);
        if (auto hit = touch(o.pos, theirs, kShipReach); hit && (!best || hit->depth > best->depth)) best = hit;
    }
    return best;
}

} // namespace sim
