// SPDX-License-Identifier: MIT
#include "sim/match.hpp"
#include <cstdio>
#include <cstring>
#include <functional>

using namespace sim;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { ++failures; std::printf("  FAILED %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)
static bool near(float a, float b, float eps) { return std::abs(a - b) <= eps; }

static World arena(Centre c = Centre::Empty, uint64_t seed = 1) {
    WorldConfig cfg;
    cfg.centre = c;
    cfg.comets = 0;
    cfg.seed = seed;
    return World(cfg);
}
static Comet comet(Vec2 pos, Vec2 vel, float radius, uint32_t shape = 5) {
    Comet c = Comet::make(Rock::Comet, pos, vel, radius, shape);
    c.id = c.family = 9999;
    c.age = 10;
    return c;
}

static void wrapping() {
    CHECK(near(delta({790, 0}, {-790, 0}).x, 20, 1e-3f));
    CHECK(near(delta({0, -395}, {0, 395}).y, -10, 1e-3f));
    Rng r(3);
    for (int i = 0; i < 20000; ++i) {
        Vec2 p = wrap({r.range(-9000, 9000), r.range(-9000, 9000)});
        CHECK(p.x >= -800 && p.x < 800 && p.y >= -400 && p.y < 400);
    }
}

static void hits_across_the_edge() {
    // Everything must work the same in the middle as straddling a corner.
    for (Vec2 origin : {Vec2{0, 0}, Vec2{799, 0}, Vec2{0, 399}, Vec2{-799, -399}}) {
        World w = arena();
        w.spawn_ship(0, 0, origin + Vec2{-150, 0}, 0);
        w.spawn_ship(1, 1, origin, kPi / 2);
        float before = w.ships[1].hull();
        Inputs in{};
        in[0].fire = true;
        for (int i = 0; i < 60; ++i) w.step(in);
        CHECK(w.stats[0].bullet_hits > 0);
        CHECK(w.ships[1].hull() < before);
    }
}

static World walled() {
    WorldConfig cfg;
    cfg.comets = 0;
    cfg.walls = true;
    return World(cfg);
}

static void walls_bounce() {
    for (Vec2 out : {Vec2{1, 0}, Vec2{-1, 0}, Vec2{0, 1}, Vec2{0, -1}}) {
        World w = walled();
        const Vec2 at{out.x * 700, out.y * 300};
        w.spawn_ship(0, 0, at, heading(out));
        w.ships[0].vel = out * 600; // far above top speed
        w.comets.push_back(comet(at + perp(out) * 150, out * 200, 30));
        w.packs.push_back({1, PackKind::Repair, at - perp(out) * 100, out * 300, 9});
        w.mines.push_back({2, 0, at - perp(out) * 200, out * 500, 0});
        const float hull = w.ships[0].hull();
        float back = 0, rock = 0, pack = 0;
        for (int i = 0; i < 60; ++i) {
            w.step({});
            CHECK(dot(w.ships[0].pos, out) > 0); // never on the other side
            back = std::min(back, dot(w.ships[0].vel, out));
            if (!w.comets.empty()) rock = std::min(rock, dot(w.comets[0].vel, out));
            if (!w.packs.empty()) pack = std::min(pack, dot(w.packs[0].vel, out));
        }
        CHECK(back < -150 && rock < -100 && pack < -60);
        CHECK(w.ships[0].hull() == hull);
    }
    // Full thrust into a wall: the ship stays there, without rattling or spinning up.
    World w = walled();
    w.spawn_ship(0, 0, {760, 0}, 0);
    Inputs in{};
    in[0].thrust = 1;
    for (int i = 0; i < 300; ++i) w.step(in); // much later it topples over, like anything balanced on its nose
    CHECK(w.ships[0].pos.x > 700 && std::abs(w.ships[0].vel.x) < 60 && std::abs(w.ships[0].spin) < 0.5f);
}

static void nothing_reaches_through_walls() {
    for (bool wall : {false, true}) {
        World w = wall ? walled() : arena();
        w.spawn_ship(0, 0, {-740, 0}, kPi); // looking at the left edge
        w.spawn_ship(1, 1, {740, 0}, kPi / 2);
        CHECK((w.distance(w.ships[0].pos, w.ships[1].pos) > 1000) == wall);
        const float before = w.ships[1].hull();
        Inputs in{};
        in[0].missile = true;
        for (int i = 0; i < 40; ++i) w.step(in);
        CHECK((w.ships[0].lock_target == 1) == !wall);
        w.blast({-790, 0}, 200, 5, -1);
        w.step({});
        CHECK((w.ships[1].hull() < before) == !wall);
    }
    World w = walled(); // bullets come back, missiles do not
    w.spawn_ship(0, 0, {600, 0}, 0);
    Inputs in{};
    in[0].fire = true;
    bool returned = false;
    for (int i = 0; i < 60; ++i) { w.step(in); for (const Bullet& b : w.bullets) returned |= b.vel.x < 0; }
    CHECK(returned);
    in[0] = {};
    in[0].missile = true;
    w.step(in);
    bool bang = false;
    for (int i = 0; i < 180; ++i) { w.step({}); for (const Event& e : w.events) bang |= e.type == EventType::Blast && e.pos.x > 780; }
    CHECK(bang && w.missiles.empty());
}

static void walls_hold_everything() {
    for (uint64_t seed = 1; seed <= 10; ++seed) {
        MatchConfig cfg;
        cfg.world.seed = seed;
        cfg.world.centre = Centre(seed % 5);
        cfg.world.comets = 3;
        cfg.world.walls = true;
        cfg.rule = Rule::Timed;
        cfg.time_limit = 60;
        Match m(cfg);
        for (int i = 0; i < 8; ++i) m.add("b", true, Skill(i % 3), i);
        m.start();
        std::array<Ship, kMaxShips> was = m.world().ships;
        auto in = [](Vec2 p, float slack = 0) { return std::abs(p.x) <= kArenaW / 2 + slack && std::abs(p.y) <= kArenaH / 2 + slack; };
        while (m.phase() != Phase::Done) {
            m.step({});
            const World& w = m.world();
            for (size_t i = 0; i < w.ships.size(); ++i) {
                const Ship& s = w.ships[i];
                if (!s.alive) continue;
                for (int k = 0; k < kModules; ++k)
                    if (s.mod[size_t(k)].attached) for (Vec2 v : module_specs()[size_t(k)].shape) CHECK(in(s.pos + Rot(s.angle).to_world(v), 0.1f));
                if (was[i].alive) CHECK(len(s.pos - was[i].pos) < 60); // no jumps
            }
            for (const Comet& c : w.comets) { const Outline o = c.turned(); if (c.apart > 0.1f) for (Vec2 v : o.points()) CHECK(in(c.pos + v, 0.1f)); }
            for (const Bullet& b : w.bullets) CHECK(in(b.pos));
            for (const Missile& k : w.missiles) CHECK(in(k.pos));
            was = w.ships;
            if (failures > 20) return;
        }
    }
}

static void every_bullet_hit_hurts() {
    World w = arena();
    w.spawn_ship(0, 0, {-150, 0}, 0);
    w.spawn_ship(1, 1, {0, 0}, kPi / 2);
    Inputs in{};
    in[0].fire = true;
    int hits = 0;
    for (int i = 0; i < 600 && w.ships[1].alive; ++i) {
        float dealt = w.stats[0].damage;
        int n = w.stats[0].bullet_hits;
        w.step(in);
        if (w.stats[0].bullet_hits > n) { ++hits; CHECK(w.stats[0].damage > dealt); }
    }
    CHECK(hits > 10);
    CHECK(!w.ships[1].alive);
    CHECK(w.stats[0].kills == 1);
}

static void no_tunnelling() {
    // A bullet covers about 11 units per tick; the outer wing is thinner than that.
    World w = arena();
    int hit = 0;
    for (int i = 0; i < 100; ++i) {
        w.spawn_ship(1, 1, {0, 0}, 0);
        w.bullets = {{{-8.5f, -60 - 0.13f * float(i)}, {0, 700}, 1, 0}};
        for (int k = 0; k < 12; ++k) w.step({});
        hit += w.bullets.empty();
    }
    CHECK(hit == 100);
}

static void rocks_break_along_their_seams() {
    int dust = 0, most = 0;
    for (uint32_t seed = 1; seed <= 400; ++seed) {
        World w = arena(Centre::Empty, seed);
        Comet whole = comet({-790, 395}, {60, -35}, 12 + float(seed % 30), seed); // straddles a corner of the arena
        whole.angle = float(seed);
        whole.spin = 0.8f;
        const Fracture seams = whole.fracture();
        w.comets.push_back(whole);
        w.blast(whole.pos, 60, 30, -1);
        w.step({}); // moves, then breaks at the end of this tick
        whole = w.comets[0];
        w.step({}); // the pieces take its place, not yet moved
        if (!whole.breakable()) { ++dust; CHECK(w.comets.empty()); continue; }
        CHECK(int(w.comets.size()) == seams.pieces && seams.pieces >= 2 && seams.pieces <= 4);
        most = std::max(most, seams.pieces);
        float mass = 0;
        Vec2 momentum;
        const Rot back(whole.angle);
        for (auto& c : w.comets) {
            mass += c.mass();
            momentum += c.vel * c.mass();
            CHECK(c.radius > 0.3f * whole.radius); // no slivers
            CHECK(c.reach < 2.6f * c.radius);
            // Together with equal total area, every corner lying inside the whole means the pieces tile it.
            const Outline turned = c.turned();
            for (Vec2 v : turned.points()) {
                Vec2 at = back.to_local(delta(whole.pos, wrap(c.pos + v)));
                for (int i = 0; i < whole.outline.n; ++i) {
                    Vec2 a = whole.outline.p[size_t(i)], e = whole.outline.p[size_t((i + 1) % whole.outline.n)] - a;
                    CHECK(dot(at - a, unit({e.y, -e.x})) < 0.02f);
                }
            }
        }
        CHECK(near(mass, whole.mass(), whole.mass() * 1e-3f));
        CHECK(len(momentum / mass - whole.vel) < 0.05f);
        // Half a second later the seams have opened: no piece touches another.
        for (int i = 0; i < 45; ++i) w.step({});
        for (size_t i = 0; i < w.comets.size(); ++i)
            for (size_t j = i + 1; j < w.comets.size(); ++j) {
                Outline a = w.comets[i].turned(), b = w.comets[j].turned();
                for (Vec2& v : b.p) v += delta(w.comets[i].pos, w.comets[j].pos);
                auto o = overlap(a.points(), b.points());
                CHECK(!o || o->depth < 1.0f);
            }
        if (failures > 20) return;
    }
    CHECK(most == 4 && dust < 40);
}

static void broken_edges_fit_together() {
    // Pieces drawn with jagged edges must still fill the whole, without gaps or overlaps.
    for (uint32_t seed = 1; seed <= 300; ++seed) {
        const Comet whole = comet({}, {}, 22 + float(seed % 20), seed);
        const Fracture f = whole.fracture();
        float sum = 0;
        for (int i = 0; i < f.pieces; ++i) {
            Comet p = whole;
            p.pos = {};
            p.set_outline(f.piece[size_t(i)]);
            p.grain = whole.grain + centroid(f.piece[size_t(i)].points());
            const auto edge = p.jagged();
            sum += area(edge);
            CHECK(std::abs(area(edge) - area(p.outline.points())) < 0.12f * area(p.outline.points()));
        }
        const auto edge = whole.jagged();
        CHECK(near(sum, area(edge), 0.012f * area(edge)));
        CHECK(edge.size() > size_t(whole.outline.n) * 2);
    }
}

static void rock_shapes_are_solid() {
    // Shots stop at the visible edge: aimed at the middle they always hit, past the furthest corner never.
    Rng rng(4);
    for (uint32_t seed = 1; seed < 300; ++seed) {
        Comet c = comet({795, -390}, {}, 20, seed);
        c.angle = rng.range(-3, 3);
        Vec2 dir = polar(rng.range(-kPi, kPi));
        auto t = c.hit(wrap(c.pos - dir * 60), dir * 60);
        CHECK(t && *t * 60 > 60 - c.reach - 0.01f && *t * 60 < 60 - 0.6f * c.radius);
        CHECK(!c.hit(wrap(c.pos - dir * 60 + perp(dir) * (c.reach + 0.1f)), dir * 120));
    }
}

static void losing_modules_changes_the_ship() {
    World w = arena();
    w.spawn_ship(0, 0, {0, 0}, 0);
    Ship& s = w.ships[0];
    const float mass = s.mass, thrust = s.thrust_accel, inertia = s.inertia;
    CHECK(near(thrust, tune::kThrustAccel, 0.5f));
    CHECK(near(s.pull, 0, 1e-3f) && near(s.steer, 1, 1e-5f));

    w.damage(s, Module::EngineL, 100, -1);
    CHECK(!s.has(Module::EngineL) && s.has(Module::EngineR));
    CHECK(s.mass < mass);
    CHECK(s.thrust_accel > 0.5f * thrust && s.thrust_accel < 0.62f * thrust); // half the force, a little less mass
    CHECK(s.pull > 0.5f); // right engine only: turns left
    CHECK(w.debris.size() == 1);

    w.damage(s, Module::InnerL, 100, -1); // takes the outer wing and pylon with it
    CHECK(!s.has(Module::OuterL) && !s.has(Module::PylonL) && s.has(Module::PylonR));
    CHECK(s.rack[0] == 0 && s.rack[1] == 2);
    CHECK(s.inertia < inertia);
    CHECK(w.debris.size() == 4);

    w.damage(s, Module::SteerFore, 100, -1);
    w.damage(s, Module::SteerAft, 100, -1);
    CHECK(near(s.steer, tune::kSteerBase, 1e-5f));
    CHECK(s.alive);
    w.damage(s, Module::Core, 100, -1);
    CHECK(!s.alive);
}

static void a_lost_wing_bars_one_turn() {
    for (bool left : {true, false}) {
        auto spin = [&](std::initializer_list<Module> lost, float turn) {
            World w = arena();
            w.spawn_ship(0, 0, {0, 0}, 0);
            for (Module m : lost) w.damage(w.ships[0], m, 100, -1);
            w.ships[0].spin = 0;
            Inputs in{};
            in[0].turn = turn;
            for (int i = 0; i < 40; ++i) w.step(in);
            return w.ships[0].spin;
        };
        const Module wing = left ? Module::InnerL : Module::InnerR, tip = left ? Module::OuterL : Module::OuterR;
        const float barred = left ? -1.0f : 1.0f, full = std::abs(spin({}, barred));
        CHECK(near(spin({wing}, barred), 0, 0.02f));
        CHECK(spin({wing}, -barred) * -barred > 0.95f * full);
        CHECK(near(std::abs(spin({tip}, barred)) / full, tune::kSteerNoTip, 0.03f));
        CHECK(std::abs(spin({Module::InnerL, Module::InnerR}, barred)) > 0.3f * full); // never helpless
    }
}

static void one_engine_is_still_flyable() {
    World w = arena();
    w.spawn_ship(0, 0, {0, 0}, 0);
    w.damage(w.ships[0], Module::EngineR, 100, -1);
    Inputs in{};
    in[0].thrust = 1;
    for (int i = 0; i < 40; ++i) w.step(in);
    CHECK(std::abs(w.ships[0].spin) > 0.15f); // it pulls
    in[0].turn = w.ships[0].spin > 0 ? -1.0f : 1.0f;
    float before = w.ships[0].spin;
    for (int i = 0; i < 30; ++i) w.step(in);
    CHECK(w.ships[0].spin * before < 0); // and the pilot can overcome it
}

static void flight() {
    World w = arena();
    w.spawn_ship(0, 0, {0, 0}, 0);
    Inputs in{};
    in[0].thrust = 1;
    float t = 0, travelled = 0;
    while (travelled < kArenaW && t < 20) { w.step(in); travelled += len(w.ships[0].vel) * tune::kDt; t += tune::kDt; }
    const float top = len(w.ships[0].vel);
    std::printf("  arena crossed in %.1f s, top speed %.0f\n", t, len(w.ships[0].vel));
    CHECK(t > 6 && t < 9);
    CHECK(tune::kMissileSpeed > top && tune::kMissileSpeed < 1.25f * top);
    in[0] = {};
    float v = len(w.ships[0].vel);
    for (int i = 0; i < 60; ++i) w.step(in);
    CHECK(len(w.ships[0].vel) > 0.7f * v); // coasting keeps momentum
}

static void partial_controls() {
    float turned[2], pushed[2], backed[2];
    for (int half = 0; half < 2; ++half) {
        const float much = half ? 0.5f : 1.0f;
        World w = arena();
        for (int i = 0; i < 3; ++i) w.spawn_ship(i, i, {0, 200.0f * float(i - 1)}, 0);
        Inputs in{};
        in[0].turn = in[1].thrust = in[2].reverse = much;
        for (int i = 0; i < 20; ++i) w.step(in);
        turned[half] = w.ships[0].spin; pushed[half] = w.ships[1].vel.x; backed[half] = w.ships[2].vel.x;
    }
    CHECK(near(turned[1] / turned[0], 0.5f, 0.05f) && near(pushed[1] / pushed[0], 0.5f, 0.05f) && near(backed[1] / backed[0], 0.5f, 0.05f));
    CHECK(pushed[0] > 0 && backed[0] < 0);
}

static void reversing() {
    World w = arena();
    w.spawn_ship(0, 0, {0, 0}, 0);
    Inputs in{};
    in[0].reverse = true;
    for (int i = 0; i < 40; ++i) w.step(in);
    CHECK(w.ships[0].vel.x < -50); // from rest it backs up
    for (int i = 0; i < 400; ++i) w.step(in);
    const float back = -w.ships[0].vel.x;
    std::printf("  top speed backwards %.0f\n", back);
    CHECK(back > 90 && back <= tune::kReverseCap);
    in[0].thrust = 1; // the engines are stronger
    for (int i = 0; i < 120; ++i) w.step(in);
    CHECK(w.ships[0].vel.x > 0);
    in[0] = {};
    w.ships[0].vel = {0, 100}; // it pushes along the hull only and does not cancel sideways drift
    in[0].reverse = true;
    for (int i = 0; i < 30; ++i) w.step(in);
    CHECK(w.ships[0].vel.y > 90 && w.ships[0].vel.x < -30);
}

static void homing() {
    for (bool flare : {false, true}) {
        int hits = 0;
        for (uint64_t seed = 1; seed <= 60; ++seed) {
            World w = arena(Centre::Empty, seed);
            w.spawn_ship(0, 0, {600, 0}, 0);
            w.spawn_ship(1, 1, {-700, 0}, 1.9f); // 300 away, across the edge, flying past
            Inputs in{};
            in[0].missile = true;
            for (int i = 0; i < 70 && w.missiles.empty(); ++i) w.step(in);
            CHECK(w.missiles.size() == 1 && w.missiles[0].target == 1);
            in[0].missile = false;
            in[1].thrust = 0.5f;
            for (int i = 0; i < 360; ++i) { in[1].flare = flare && i == 30; w.step(in); }
            hits += w.stats[0].missile_hits;
            CHECK(w.stats[0].missiles == 1); // letting go after a launch must not fire again
        }
        std::printf("  missile hits, %s: %d of 60\n", flare ? "with a flare" : "no defence", hits);
        CHECK(flare ? hits < 40 : hits > 45);
    }
}

static void missile_button() {
    auto press = [](int ticks, float aim) {
        World w = arena();
        w.spawn_ship(0, 0, {-150, 0}, aim);
        w.spawn_ship(1, 1, {150, 0}, 0);
        Inputs in{};
        in[0].missile = true;
        for (int i = 0; i < ticks; ++i) w.step(in);
        in[0].missile = false;
        for (int i = 0; i < 5; ++i) w.step(in);
        return w;
    };
    World tap = press(3, 0);
    CHECK(tap.missiles.size() == 1 && tap.missiles[0].target == -1); // straight, even with an enemy ahead
    CHECK(press(30, 0).missiles.empty());                            // let go early: cancelled
    World hold = press(60, 0);
    CHECK(hold.missiles.size() == 1 && hold.missiles[0].target == 1);
    CHECK(press(60, 0.6f).missiles.empty()); // enemy outside the cone
}

static void mine_fly_by() {
    // Someone passes a resting ship at top speed and drops a mine beside it. What happens to the
    // victim depends on how it reacts, `wait` seconds after the drop.
    struct Outcome { bool alive; float hull, bomber; };
    auto pass = [](bool thrust, bool boost, float wait, float facing) {
        World w = arena();
        w.spawn_ship(0, 0, {-560, 34}, 0);
        w.spawn_ship(1, 1, {0, 0}, facing);
        Inputs in{};
        in[0].thrust = 1;
        float since = -1;
        for (int i = 0; i < 60 * 8 && !(since > tune::kMineFuse + 0.2f); ++i) {
            in[0].mine = since < 0 && w.ships[0].pos.x > 15;
            if (in[0].mine) CHECK(len(w.ships[0].vel) > 230);
            if (in[0].mine || since >= 0) since += since < 0 ? 1 : tune::kDt;
            in[1].thrust = thrust && since >= wait;
            in[1].boost = boost && since >= wait;
            w.step(in);
        }
        return Outcome{w.ships[1].alive, w.ships[1].hull(), w.ships[0].hull()};
    };
    for (float facing : {-kPi / 2, -kPi / 4, -kPi * 0.8f}) {
        Outcome rest = pass(false, false, 0, facing), run = pass(true, false, 0, facing), late = pass(true, false, 0.3f, facing),
                boost = pass(true, true, 0.3f, facing);
        std::printf("  hull left: resting %.0f%%, thrust at once %.0f%%, thrust after 0.3 s %.0f%%, boost after 0.3 s %.0f%%, bomber %.0f%%\n",
                    100 * rest.hull, 100 * run.hull, 100 * late.hull, 100 * boost.hull, 100 * rest.bomber);
        CHECK(!rest.alive);
        CHECK(run.hull < 0.7f);     // even a perfect reaction is not enough without the booster
        CHECK(late.hull < 0.35f);
        CHECK(boost.hull > 0.95f);  // with it, there is time to react
        CHECK(rest.bomber > 0.99f);
    }
}

static void cover_breaks_the_lock() {
    // Half-way through a lock, something appears between the two ships. Across the edge, to be thorough.
    auto lock_after = [](float radius, float aside, Centre centre) {
        World w = arena(centre);
        const Vec2 mid = centre == Centre::Empty ? Vec2{790, 0} : Vec2{0, 0};
        w.spawn_ship(0, 0, mid - Vec2{250, 0}, 0);
        w.spawn_ship(1, 1, mid + Vec2{250, 0}, 0);
        Inputs in{};
        in[0].missile = true;
        for (int i = 0; i < 25; ++i) w.step(in);
        if (radius > 0) {
            w.comets.push_back(comet(mid + Vec2{0, aside}, {}, radius));
        }
        w.step(in);
        return w.ships[0].lock;
    };
    const float ship = tune::kShipLength / 2;
    CHECK(lock_after(0, 0, Centre::Empty) > 0.4f);
    CHECK(lock_after(ship + 0.1f, 0, Centre::Empty) == 0);
    CHECK(lock_after(ship - 0.5f, 0, Centre::Empty) > 0.4f); // smaller than a ship: no cover
    CHECK(lock_after(30, 45, Centre::Empty) > 0.4f);         // beside the line
    CHECK(lock_after(0, 0, Centre::Star) == 0);
}

static void debris_can_make_debris() {
    // Every piece knocks a part off, with the list at full capacity, so it must grow while in use.
    World w = arena();
    for (int k = 0; k < 6; ++k) {
        w.spawn_ship(k, k, {float(k) * 200 - 500, 0}, 0);
        for (auto& m : w.ships[k].mod) m.hp = 0.01f;
        w.debris.push_back({k, Module::Nose, 7, w.ships[k].world({30, 0}), {-400, 0}, 0, 0, 5, false, false});
    }
    w.debris.shrink_to_fit();
    for (int i = 0; i < 20; ++i) { w.debris.shrink_to_fit(); w.step({}); }
    CHECK(w.debris.size() > 6);
}

static void hits_turn_rocks() {
    auto shoot = [](float aside) { // a bullet flying in +x, passing the middle at this distance
        World w = arena();
        Comet c = comet({500, 0}, {}, 30, 8); // away from the pull in the middle
        c.hp = 100;
        w.comets.push_back(c);
        w.bullets.push_back({{440, aside}, {500, 0}, 0.5f, 0});
        for (int i = 0; i < 12; ++i) w.step({});
        CHECK(w.bullets.empty() && w.comets.size() == 1);
        return w.comets[0];
    };
    const Comet centre = shoot(0), left = shoot(20), right = shoot(-20);
    CHECK(std::abs(centre.spin) < 0.01f && centre.vel.x > 0.5f); // pushed, not turned
    CHECK(left.spin < -0.05f && right.spin > 0.05f);             // turned, away from the side that was hit
    CHECK(std::abs(left.spin + right.spin) < 0.02f);
}

static void black_holes_tear_rocks_apart() {
    float seen[2] = {};
    for (int k = 0; k < 2; ++k) {
        World w = arena(Centre::BlackHole, 3);
        w.comets.push_back(comet({0, 200}, {0, -40}, k ? 36.0f : 19.0f, 11));
        int most = 1;
        bool swallowed = false;
        for (int i = 0; i < 60 * 12; ++i) {
            const float before = w.comets.empty() ? 0 : dist(w.comets[0].pos, {});
            w.step({});
            if (most == 1 && w.comets.size() > 1) seen[k] = before;
            most = std::max(most, int(w.comets.size()));
            for (auto& e : w.events) if (e.type == EventType::Swallowed) { swallowed = true; CHECK(e.detail == 0); }
            CHECK(w.packs.empty()); // only shooting them pays
        }
        CHECK(most >= 3 && swallowed);
    }
    std::printf("  a small rock breaks at %.0f, a large one at %.0f, the horizon is at %.0f\n", seen[0], seen[1], tune::kHoleRadius);
    CHECK(seen[1] > seen[0] + 8 && seen[0] > tune::kHoleRadius + 10);

    World w = arena(Centre::BlackHole); // at a safe distance nothing happens
    w.comets.push_back(comet({230, 0}, {0, 91}, 36, 11));
    for (int i = 0; i < 600; ++i) w.step({});
    CHECK(w.comets.size() == 1 && w.comets[0].damage() < 0.01f);

    World s = arena(Centre::Star);
    s.comets.push_back(comet({0, 120}, {0, -60}, 20, 4));
    int fire = 0;
    for (int i = 0; i < 300; ++i) { s.step({}); for (auto& e : s.events) fire += e.type == EventType::Swallowed && e.detail == 1; }
    CHECK(fire == 1);
}

static void wrecks_melt_down() {
    auto wreck = [] {
        World w = arena();
        w.spawn_ship(0, 0, {0, 0}, 0);
        w.spawn_ship(1, 1, {60, 40}, 0);
        for (Module m : {Module::Nose, Module::InnerL, Module::InnerR, Module::EngineR, Module::SteerFore, Module::SteerAft}) w.damage(w.ships[0], m, 100, 1);
        return w;
    };
    World w = wreck();
    CHECK(!w.ships[0].critical()); // core and one engine: hurt, but still in business
    w.damage(w.ships[0], Module::EngineL, 100, 1);
    CHECK(w.ships[0].alive && w.ships[0].critical());
    World saved = w;
    float t = 0;
    while (w.ships[0].alive && t < 60) { w.step({}); t += tune::kDt; }
    std::printf("  a bare core lasts %.0f s\n", t);
    CHECK(t > 8 && t < 25);
    CHECK(w.stats[1].kills == 1);          // credited, though the last hit was long ago
    CHECK(w.ships[1].hull() < 0.999f);     // and the blast reaches those who stay close
    for (int i = 0; i < 300; ++i) saved.step({});
    CHECK(saved.ships[0].alive);
    while (saved.ships[0].alive && saved.ships[0].critical() && saved.packs.size() < 3) {
        saved.packs.push_back({1, PackKind::Repair, saved.ships[0].pos, {}, 5});
        saved.step({});
        if (!saved.packs.empty()) break;
    }
    const bool rescued = !saved.ships[0].critical();
    const float core = saved.ships[0].mod[0].hp;
    for (int i = 0; i < 120; ++i) saved.step({});
    CHECK(rescued && (saved.ships[0].mod[0].hp >= core - 1.0f)); // repaired: the meltdown stops
}

static void bursts() {
    World w = arena();
    w.spawn_ship(0, 0, {0, 0}, 0);
    Inputs in{};
    in[0].fire = true;
    w.step(in);
    in[0].fire = false;
    for (int i = 0; i < 60; ++i) w.step(in);
    CHECK(w.stats[0].shots == tune::kBurstShots); // one tap, one full burst
}

static void packs() {
    World w = arena();
    w.spawn_ship(0, 0, {0, 0}, 0);
    Ship& s = w.ships[0];
    w.damage(s, Module::EngineL, 100, -1);
    const float lopsided = std::abs(s.pull);
    w.damage(s, Module::PylonR, 100, -1);
    w.damage(s, Module::Core, 8, -1);
    s.rack[0] = s.mines = s.flares = 0;
    float before = s.health(Module::Core);
    w.packs.push_back({1, PackKind::Repair, {10, 0}, {}, 5});
    w.step({});
    CHECK(w.packs.empty() && s.health(Module::Core) > before + 0.4f);
    CHECK(s.has(Module::EngineL) && !s.has(Module::PylonR)); // one part per pack, engines first
    CHECK(std::abs(s.pull) < 0.3f * lopsided); // the missing pylon still counts for a little
    w.packs.push_back({2, PackKind::Ammo, {-10, 0}, {}, 5});
    w.step({});
    CHECK(s.rack[0] == 2 && s.rack[1] == 0 && s.mines == tune::kMaxMines && s.flares == 3);

    int broken = 0, drops[2] = {};
    for (uint64_t seed = 1; seed <= 400; ++seed) {
        World v = arena(Centre::Empty, seed);
        v.comets.push_back(comet({0, 0}, {}, 10));
        v.comets[0].rock = seed & 1 ? Rock::Meteor : Rock::Comet;
        v.blast({0, 0}, 60, 50, -1);
        v.step({});
        ++broken;
        for (auto& p : v.packs) ++drops[int(p.kind)];
    }
    std::printf("  %d repair and %d ammo packs from %d small rocks\n", drops[0], drops[1], broken);
    CHECK(drops[0] > 20 && drops[1] > 20 && drops[0] + drops[1] < 140);
}

static void guns_and_shields() {
    World w = arena();
    w.spawn_ship(0, 0, {0, 0}, 0);
    Ship& s = w.ships[0];
    for (int i = 0; i < 5; ++i) s.restock();
    CHECK(s.guns == tune::kMaxGuns);
    Inputs in{};
    in[0].fire = true;
    w.step(in);
    CHECK(int(w.bullets.size()) == tune::kMaxGuns);
    w.spawn_ship(0, 0, {0, 0}, 0);
    CHECK(s.guns == 1 && s.shield == 0);

    w.damage(s, Module::Core, 9, -1);
    s.repair();
    CHECK(s.shield == 0); // mends first
    s.repair();
    s.repair();
    CHECK(near(s.shield, 0.5f * Ship::full_shield() / tune::kShield, 0.01f));
    const float hull = s.hull(), shield = s.shield;
    w.damage(s, Module::Nose, 5, -1);
    CHECK(s.hull() == hull && near(s.shield, shield - 5, 1e-3f));
    w.damage(s, Module::Nose, s.shield + 2, -1); // what is too much for it goes through
    CHECK(s.shield == 0 && near(s.health(Module::Nose), 1 - 2 / module_specs()[int(Module::Nose)].hp, 1e-3f));
}

static void locks_on_what_lies_ahead() {
    // Straight ahead at a distance that is shorter the other way round, over the edge behind.
    auto shoot = [](Vec2 from, float aim, Vec2 at, bool wall) {
        World w = wall ? walled() : arena();
        w.spawn_ship(0, 0, from, aim);
        w.spawn_ship(1, 1, at, 0);
        Inputs in{};
        in[0].missile = true;
        for (int i = 0; i < 60; ++i) w.step(in);
        const bool locked = w.missiles.size() == 1 && w.missiles[0].target == 1;
        for (int i = 0; i < 400; ++i) w.step({});
        return std::pair(locked, w.stats[0].missile_hits);
    };
    for (bool wall : {false, true}) {
        CHECK(shoot({200, -300}, kPi / 2, {200, 250}, wall) == std::pair(true, 1));
        CHECK(shoot({-500, 300}, 0, {550, 300}, wall) == std::pair(true, 1));
    }
    CHECK(!shoot({-560, 300}, 0, {560, 300}, true).first); // out of range
}

static void rocks_break_each_other() {
    auto meet = [](float speed, float ra, float rb) {
        World w = arena();
        w.comets.push_back(comet({450, 0}, {speed / 2, 0}, ra));
        w.comets.push_back(comet({560, 0}, {-speed / 2, 0}, rb, 9));
        w.comets[1].family = 1;
        const float before = w.comets[0].hp + w.comets[1].hp;
        for (int i = 0; i < 90; ++i) w.step({});
        float after = 0;
        for (auto& c : w.comets) after += c.hp;
        CHECK(w.packs.empty());
        return std::tuple(w.comets.size(), after / before, w.comets.empty() ? 0.0f : w.comets[0].damage());
    };
    CHECK(near(std::get<1>(meet(50, 30, 30)), 1, 1e-4f));
    const auto crack = meet(110, 34, 34);
    CHECK(std::get<0>(crack) == 2 && std::get<1>(crack) < 0.9f);
    CHECK(std::get<0>(meet(320, 34, 34)) >= 4);
    CHECK(std::get<0>(meet(220, 38, 14)) >= 2 && std::get<2>(meet(220, 38, 14)) < 0.5f); // the big one survives
}

static void new_rocks_can_be_avoided() {
    int rocks = 0, meteors = 0, fast = 0, missing = 0, hits = 0, late = 0;
    for (uint64_t seed = 1; seed <= 240; ++seed) {
        WorldConfig cfg;
        cfg.centre = Centre(seed % 4);
        cfg.comets = 3;
        cfg.walls = seed & 4;
        cfg.seed = seed;
        World w(cfg);
        Rng rng(seed);
        for (int i = 0; i < 8; ++i) {
            const float a = kTau * float(i) / 8;
            w.spawn_ship(i, i, {560 * std::cos(a), 300 * std::sin(a)}, a);
        }
        w.seed_comets();
        missing += 11 - int(w.comets.size());
        for (auto& c : w.comets) {
            ++rocks;
            if (c.rock != Rock::Meteor) continue;
            ++meteors;
            CHECK(len(c.vel) >= tune::kMeteorSpeedMin - 1 && len(c.vel) <= tune::kMeteorFastMax + 1);
            fast += len(c.vel) > tune::kMeteorSpeedMax + 1;
        }
        // Everybody coasts. Nothing may touch a ship within the promised time.
        for (float t = 0; t < tune::kRockWarning; t += tune::kDt) {
            w.step({});
            for (auto& e : w.events) hits += e.type == EventType::Ram;
        }
        // Later arrivals: clear the arena, let them come, watch each until its time is over.
        w.comets.clear();
        for (auto& s : w.ships) if (s.alive) { s = Ship{}; }
        for (int i = 0; i < 4; ++i) w.spawn_ship(i, i, {-600 + 400 * float(i), 330}, 0), w.ships[size_t(i)].vel = polar(rng.range(-kPi, kPi), 120);
        for (int i = 0; i < 300; ++i) {
            w.step({});
            for (auto& c : w.comets)
                if (c.family == c.id && c.solid() && c.age < tune::kCometFadeIn + tune::kRockWarning)
                    for (auto& s : w.ships) late += s.alive && s.touch(c.pos, c.turned().points(), c.reach + 2).has_value();
        }
    }
    std::printf("  %d rocks at the start (%d found no safe place), %d of %d meteors fast; ships hit at once: %d, by later ones: %d\n", rocks, missing, fast, meteors, hits, late);
    CHECK(hits <= 1 && late <= 2 && missing < rocks / 20);
    CHECK(fast > meteors / 20 && fast < meteors / 5);
}

static World carrying(Special what, Vec2 enemy, int mate = 1) {
    World w = arena();
    w.spawn_ship(0, 0, {0, 0}, 0);
    w.spawn_ship(1, mate, enemy, kPi / 2);
    w.ships[0].special = what;
    Inputs in{};
    in[0].special = true;
    w.step(in);
    return w;
}

static void one_special_at_a_time() {
    World w = arena();
    w.spawn_ship(0, 0, {0, 0}, 0);
    w.packs.push_back({1, PackKind::Lance, {10, 0}, {}, 9});
    w.step({});
    CHECK(w.ships[0].special == Special::Lance);
    Inputs in{};
    in[0].special = true;
    w.step(in);
    CHECK(w.ships[0].charge > 0);
    w.packs.push_back({2, PackKind::Emp, {10, 0}, {}, 9}); // replaces the first, even while that is charging
    w.step(in);
    CHECK(w.ships[0].special == Special::Emp && w.ships[0].charge == 0);
    for (int i = 0; i < 90; ++i) w.step(in); // the button is still down: that was the last one's press
    CHECK(w.ships[0].special == Special::Emp);
    w.step({});
    w.step(in);
    CHECK(w.ships[0].special == Special::None);

    int found[4] = {}, rocks = 0;
    for (uint64_t seed = 1; seed <= 8000; ++seed, ++rocks) {
        World v = arena(Centre::Empty, seed);
        v.comets.push_back(comet({0, 0}, {}, 10));
        v.blast({0, 0}, 60, 50, -1);
        v.step({});
        for (auto& p : v.packs) if (special_in(p.kind) != Special::None) ++found[int(special_in(p.kind)) - 1];
    }
    std::printf("  %d %d %d %d special packs from %d rocks\n", found[0], found[1], found[2], found[3], rocks);
    for (int i = 0; i < 4; ++i) {
        const float expected = float(rocks) * tune::kSpecialChance / float(3 + tune::kEmpShare) * float(i == 3 ? tune::kEmpShare : 1);
        CHECK(near(float(found[i]), expected, 0.35f * expected));
    }
}

static void singularities() {
    for (int mate : {1, 0}) { // team mates are only tugged at
        World w = carrying(Special::Singularity, {390, 60}, mate);
        CHECK(w.seeds.size() == 1 && w.ships[0].special == Special::None);
        w.packs.push_back({5, PackKind::Repair, {250, -90}, {}, 30});
        float nearest = 1e9f;
        bool opened = false;
        for (int i = 0; i < 330; ++i) {
            w.step({});
            for (auto& b : w.bodies()) { opened = true; if (w.ships[1].alive) nearest = std::min(nearest, dist(b.pos, w.ships[1].pos)); }
        }
        CHECK(opened && nearest < 60);
        CHECK(w.ships[1].alive == (mate == 0));
        CHECK(w.stats[0].kills == (mate == 1));
        CHECK(w.ships[0].alive);                        // far enough away
        CHECK(w.bodies().empty() && w.seeds.empty());   // and gone again
    }
}

static void lances() {
    World w = carrying(Special::Lance, {300, 0});
    w.spawn_ship(2, 2, {500, 0}, 0); // end on, behind the first
    w.spawn_ship(3, 3, {300, 60}, 0);
    w.comets.push_back(comet({620, 0}, {}, 34));
    CHECK(w.ships[0].charge > 0);
    const float whole = w.ships[1].hull();
    for (int i = 0; i < 30; ++i) w.step({});
    CHECK(w.ships[1].hull() == whole); // there is time to get away
    size_t most = 1;
    for (int i = 0; i < 40; ++i) { w.step({}); most = std::max(most, w.comets.size()); }
    CHECK(w.ships[1].alive && w.ships[1].hull() < 0.85f); // cut up, not killed
    CHECK(w.ships[2].hull() < 0.9f && w.ships[3].hull() == 1 && w.ships[0].hull() == 1);
    CHECK(most >= 3);
    World safe = carrying(Special::Lance, {300, 0}); // a shield and a wall
    safe.ships[1].shield = Ship::full_shield() * 3;
    for (int i = 0; i < 70; ++i) safe.step({});
    CHECK(safe.ships[1].hull() == 1 && safe.ships[1].shield < Ship::full_shield() * 3);
}

static void tamers() {
    World w = carrying(Special::Tamer, {420, 0});
    CHECK(w.ships[0].special == Special::Tamer && w.ships[0].charge == 0); // nothing to grip: kept
    w.step({});
    w.comets.push_back(comet({-120, 0}, {0, 0}, 30)); // behind: it has to pass the thrower
    Inputs in{};
    in[0].special = true;
    w.step(in);
    CHECK(w.ships[0].charge > 0 && w.ships[0].grip == 9999);
    for (int i = 0; i < 150; ++i) w.step({});
    CHECK(w.ships[0].special == Special::None && w.ships[0].hull() == 1);
    CHECK(w.ships[1].hull() < 0.75f && w.stats[0].damage > 10);
    for (int i = 0; i < 120; ++i) w.step({});
    for (auto& c : w.comets) CHECK(c.thrown == 0 && len(c.vel) < 260);
}

static void emps() {
    for (float range : {200.0f, 380.0f}) {
        World w = arena();
        w.spawn_ship(0, 0, {0, 0}, 0);
        w.spawn_ship(1, 1, {range, 0}, kPi / 2);
        w.ships[0].special = Special::Emp;
        Missile m;
        m.id = 50; m.owner = 1; m.target = 0; m.life = 5; m.pos = {range - 60, 40}; m.angle = kPi;
        w.missiles.push_back(m);
        Inputs in{};
        in[0].special = true;
        in[1].thrust = 1;
        w.step(in);
        const bool hit = range < 300;
        CHECK((w.ships[1].stun > 0) == hit && w.ships[0].stun == 0 && w.ships[1].hull() == 1);
        CHECK((w.missiles[0].target < 0) == (range - 60 < tune::kEmpReach));
        for (int i = 0; i < 60; ++i) w.step(in);
        CHECK((len(w.ships[1].vel) < 10) == hit);
        w.missiles.clear();
        for (int i = 0; i < 100; ++i) w.step(in);
        CHECK(w.ships[1].stun == 0 && len(w.ships[1].vel) > 60);
    }
}

static void centres() {
    for (Centre c : {Centre::Star, Centre::DoubleStar, Centre::BlackHole}) {
        World w = arena(c);
        // The pull must fade out where the arena wraps, or it would jump.
        for (float x = -800; x < 800; x += 10) CHECK(len(w.gravity({x, 399.9f}) - w.gravity({x, -400})) < 1.0f);
        w.spawn_ship(0, 0, {130, 0}, kPi);
        for (int i = 0; i < 900 && w.ships[0].alive; ++i) w.step({});
        CHECK(!w.ships[0].alive); // an idle ship falls in
        // At full thrust a ship can still climb away from close in.
        w.spawn_ship(1, 1, {0, 150}, kPi / 2);
        Inputs in{};
        in[1].thrust = 1;
        for (int i = 0; i < 90; ++i) w.step(in);
        CHECK(w.ships[1].alive);
    }
    int seen[4] = {};
    for (uint64_t s = 1; s < 200; ++s) ++seen[int(arena(Centre::Random, s).config().centre)];
    for (int n : seen) CHECK(n > 25);
}

static void comets_keep_circling() {
    for (int c = 0; c < 4; ++c) {
        WorldConfig cfg;
        cfg.centre = Centre(c);
        cfg.comets = 3;
        World w(cfg);
        w.seed_comets();
        CHECK(w.comets.size() >= 5);
        for (int i = 0; i < 60 * 60; ++i) w.step({});
        CHECK(!w.comets.empty());
        for (auto& k : w.comets) CHECK(len(k.vel) > 1 && len(k.vel) < 900);
        std::printf("  centre %d: %zu comets after a minute\n", c, w.comets.size());
    }
}

static void friendly_fire() {
    for (bool on : {false, true}) {
        World w = arena();
        WorldConfig cfg = w.config();
        cfg.friendly_fire = on;
        w = World(cfg);
        w.spawn_ship(0, 0, {-150, 0}, 0);
        w.spawn_ship(1, 0, {0, 0}, kPi / 2);
        Inputs in{};
        in[0].fire = true;
        for (int i = 0; i < 60; ++i) w.step(in);
        CHECK((w.stats[0].bullet_hits > 0) == on);
    }
}

static void repeatable() {
    auto run = [] {
        MatchConfig cfg;
        cfg.world.seed = 42;
        cfg.world.centre = Centre::Random;
        Match m(cfg);
        for (int i = 0; i < 6; ++i) m.add("b", true, Skill(i % 3));
        m.start();
        for (int i = 0; i < 60 * 40; ++i) m.step({});
        Vec2 sum;
        for (auto& s : m.world().ships) sum += s.pos;
        for (auto& c : m.world().comets) sum += c.pos;
        return sum;
    };
    Vec2 a = run(), b = run();
    CHECK(std::memcmp(&a, &b, sizeof a) == 0);
}

static void rules() {
    MatchConfig cfg;
    cfg.world.comets = 0;
    Match m(cfg);
    m.add("a", false);
    m.add("b", false);
    m.start();
    int rounds = 0;
    for (int i = 0; i < 60 * 60 && m.phase() != Phase::Done; ++i) {
        if (m.phase() == Phase::Fight && m.phase_time() > 0.2f) {
            m.world().damage(m.world().ships[1], Module::Core, 100, 0);
            ++rounds;
            m.step({});
            CHECK(m.phase() != Phase::Fight);
        }
        m.step({});
    }
    CHECK(m.phase() == Phase::Done && m.winner() == 0 && m.scores()[0] == 3 && rounds == 3);

    cfg.rule = Rule::Timed;
    cfg.time_limit = 30;
    cfg.world.comets = 2;
    Match t(cfg);
    for (int i = 0; i < 8; ++i) t.add("b", true, Skill::Hard);
    t.start();
    int most_dead = 0;
    for (int i = 0; i < 60 * 40 && t.phase() != Phase::Done; ++i) {
        t.step({});
        int dead = 0;
        for (auto& s : t.world().ships) dead += !s.alive;
        most_dead = std::max(most_dead, dead);
    }
    CHECK(t.phase() == Phase::Done && most_dead > 0);
}

static void everything_stays_finite() {
    for (uint64_t seed = 1; seed <= 12; ++seed) {
        MatchConfig cfg;
        cfg.world.seed = seed;
        cfg.world.centre = Centre(seed % 5);
        cfg.world.comets = 3;
        cfg.world.friendly_fire = seed & 1;
        cfg.teams = seed & 2;
        cfg.rule = Rule::Timed;
        cfg.time_limit = 60;
        Match m(cfg);
        for (int i = 0; i < 8; ++i) m.add("b", true, Skill(i % 3), i % 2);
        m.start();
        while (m.phase() != Phase::Done) {
            m.step({});
            const World& w = m.world();
            for (auto& s : w.ships) if (s.alive) CHECK(std::isfinite(s.pos.x + s.pos.y + s.vel.x + s.vel.y + s.angle + s.spin) && s.mass > 0);
            for (auto& c : w.comets) CHECK(std::isfinite(c.pos.x + c.vel.x));
            CHECK(w.debris.size() < 400 && w.bullets.size() < 600 && w.comets.size() < 120);
            if (failures > 20) return;
        }
    }
}

int main() {
    const std::pair<const char*, std::function<void()>> all[] = {
        {"wrapping", wrapping}, {"hits across the edge", hits_across_the_edge},
        {"walls bounce", walls_bounce}, {"nothing reaches through walls", nothing_reaches_through_walls}, {"walls hold everything", walls_hold_everything},
        {"every bullet hit hurts", every_bullet_hit_hurts}, {"no tunnelling", no_tunnelling},
        {"rocks break along their seams", rocks_break_along_their_seams}, {"broken edges fit together", broken_edges_fit_together}, {"rock shapes are solid", rock_shapes_are_solid},
        {"losing modules changes the ship", losing_modules_changes_the_ship},
        {"a lost wing bars one turn", a_lost_wing_bars_one_turn}, {"one engine is still flyable", one_engine_is_still_flyable}, {"flight", flight}, {"partial controls", partial_controls}, {"reversing", reversing}, {"homing", homing},
        {"missile button", missile_button}, {"mine fly-by", mine_fly_by}, {"debris can make debris", debris_can_make_debris}, {"cover breaks the lock", cover_breaks_the_lock}, {"hits turn rocks", hits_turn_rocks}, {"black holes tear rocks apart", black_holes_tear_rocks_apart}, {"wrecks melt down", wrecks_melt_down}, {"bursts", bursts}, {"packs", packs}, {"guns and shields", guns_and_shields}, {"locks on what lies ahead", locks_on_what_lies_ahead},
        {"one special at a time", one_special_at_a_time}, {"singularities", singularities}, {"lances", lances}, {"tamers", tamers}, {"EMPs", emps},
        {"rocks break each other", rocks_break_each_other}, {"new rocks can be avoided", new_rocks_can_be_avoided},
        {"centres", centres}, {"comets keep circling", comets_keep_circling}, {"friendly fire", friendly_fire},
        {"repeatable", repeatable}, {"rules", rules}, {"everything stays finite", everything_stays_finite},
    };
    for (auto& [name, fn] : all) { std::printf("%s\n", name); fn(); }
    std::printf(failures ? "%d checks FAILED\n" : "all passed\n", failures);
    return failures != 0;
}
