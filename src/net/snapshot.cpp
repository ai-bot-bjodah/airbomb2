// SPDX-License-Identifier: MIT
#include "snapshot.hpp"

namespace net {
using namespace sim;

namespace {

constexpr float kSpinStep = 1 / 1024.0f, kTimeStep = 1 / 200.0f;

// Everything the client needs to go on flying its own ship exactly as the server does.
template <class F> void own_floats(Ship& s, F f) {
    for (float* v : {&s.pos.x, &s.pos.y, &s.vel.x, &s.vel.y, &s.angle, &s.spin, &s.heat, &s.cannon_wait, &s.missile_wait, &s.mine_wait,
                     &s.flare_wait, &s.rack_reload[0], &s.rack_reload[1], &s.mine_reload, &s.flare_reload, &s.boost_left, &s.boost_wait,
                     &s.aiming, &s.lock, &s.contact_wait, &s.turning, &s.charge, &s.stun})
        f(*v);
}

void write_rock_shape(Writer& w, const Comet& c) {
    w.u8(unsigned(c.rock) | unsigned(c.outline.n) << 1);
    for (int i = 0; i < c.outline.n; ++i) {
        w.fixed(c.outline.p[size_t(i)].x, 1 / 256.0f);
        w.fixed(c.outline.p[size_t(i)].y, 1 / 256.0f);
        w.u8(c.outline.edge[size_t(i)]);
    }
    w.sunit(c.tone);
    w.u32(c.shape);
    w.f32(c.grain.x);
    w.f32(c.grain.y);
    w.var(uint32_t(c.family));
}

Comet read_rock_shape(Reader& r) {
    Comet c;
    const unsigned head = r.u8(), n = head >> 1;
    c.rock = Rock(head & 1);
    if (n < 3 || n > unsigned(Outline::kMax)) { r.fail(); return c; }
    Outline o;
    for (unsigned i = 0; i < n; ++i) {
        const float x = r.fixed(1 / 256.0f), y = r.fixed(1 / 256.0f);
        o.add({x, y}, uint8_t(r.u8()));
    }
    // Whatever arrives must be a shape the simulation can work with.
    for (unsigned i = 0; i < n; ++i)
        if (cross(o.p[(i + 1) % n] - o.p[i], o.p[(i + 2) % n] - o.p[(i + 1) % n]) < -1.0f || len(o.p[i]) > 90) { r.fail(); return c; }
    if (area(o.points()) < 1) { r.fail(); return c; }
    c.set_outline(o);
    c.tone = r.sunit();
    c.shape = r.u32();
    c.grain.x = r.f32();
    c.grain.y = r.f32();
    c.family = int(r.var() & 0x7fffffff);
    return c;
}

int slot_or_none(Reader& r) { const int s = int(r.u8()) - 1; if (s >= kMaxShips) { r.fail(); return -1; } return s; }

} // namespace

std::string Encoder::encode(const Match& m, int pilot, uint32_t ack, std::vector<Event>& events) {
    const World& world = m.world();
    const Match::Standing st = m.standing();
    const bool fresh = st.round != round_;
    if (fresh) { rocks_.clear(); debris_.clear(); round_ = st.round; }
    Writer w;
    w.u8(unsigned(ToClient::Snapshot));
    w.u32(world.ticks());
    w.u32(ack);
    w.u8(unsigned(pilot + 1));
    w.u8(unsigned(fresh) | unsigned(st.phase) << 1 | unsigned(world.config().centre) << 3 | unsigned(world.config().walls) << 5);
    w.f32(st.phase_time);
    w.var(uint32_t(st.round));
    w.u8(unsigned(st.winner + 1));
    for (int v : st.scores) w.u16(uint16_t(int16_t(v)));

    unsigned alive = 0;
    for (int i = 0; i < kMaxShips; ++i) alive |= unsigned(world.ships[size_t(i)].alive) << i;
    w.u8(alive);
    for (int i = 0; i < kMaxShips; ++i) {
        if (!(alive >> i & 1)) continue;
        Ship s = world.ships[size_t(i)];
        unsigned attached = 0, burning = 0;
        for (int k = 0; k < kModules; ++k) { attached |= unsigned(s.mod[size_t(k)].attached) << k; burning |= unsigned(s.mod[size_t(k)].burning) << k; }
        w.u16(attached | (burning & 15) << 12);
        w.u8(burning >> 4);
        for (int k = 0; k < kModules; ++k) if (attached >> k & 1) w.unit(s.health(Module(k)));
        w.u8(unsigned(s.rack[0]) | unsigned(s.rack[1]) << 2 | unsigned(s.mines) << 4 | unsigned(s.flares) << 6);
        const Input& in = m.inputs()[size_t(i)];
        w.sunit(in.turn);
        w.unit(in.thrust);
        w.unit(in.reverse);
        w.u8(unsigned(s.overheated) << 1 | unsigned(s.aim_spent) << 2 | unsigned(s.burst) << 3 | unsigned(s.guns - 1) << 6);
        w.unit(s.shield / Ship::full_shield());
        w.u8(unsigned(s.special) | unsigned(s.special_held) << 3);
        w.var(uint32_t(s.grip));
        w.u8(unsigned(s.last_hit_by + 1));
        if (i == pilot) {
            own_floats(s, [&](float& v) { w.f32(v); });
            w.u8(unsigned(s.lock_target + 1));
        } else {
            w.pos(s.pos);
            w.vel(s.vel);
            w.angle(s.angle);
            w.fixed(s.spin, kSpinStep);
            w.unit(s.heat);
            w.fixed(s.boost_left, kTimeStep);
            w.fixed(s.boost_wait, kTimeStep);
            w.sunit(s.turning);
            w.fixed(s.charge, kTimeStep);
            w.fixed(s.stun, kTimeStep);
        }
    }

    w.var(uint32_t(world.bullets.size()));
    for (const Bullet& b : world.bullets) { w.u8(unsigned(b.owner)); w.pos(b.pos); w.vel(b.vel); w.unit(b.life); }
    w.var(uint32_t(world.missiles.size()));
    for (const Missile& k : world.missiles) {
        w.var(uint32_t(k.id));
        w.u8(unsigned(k.owner) | unsigned(k.target + 1) << 3);
        w.var(uint32_t(k.flare + 1));
        w.pos(k.pos); w.vel(k.vel); w.angle(k.angle);
        w.fixed(k.life, kTimeStep);
    }
    w.var(uint32_t(world.mines.size()));
    for (const Mine& k : world.mines) { w.var(uint32_t(k.id)); w.u8(unsigned(k.owner)); w.pos(k.pos); w.vel(k.vel); w.fixed(k.age, kTimeStep); }
    w.var(uint32_t(world.flares.size()));
    for (const Flare& k : world.flares) { w.var(uint32_t(k.id)); w.u8(unsigned(k.owner)); w.pos(k.pos); w.vel(k.vel); w.fixed(k.life, kTimeStep); }
    w.var(uint32_t(world.seeds.size()));
    for (const Seed& k : world.seeds) { w.var(uint32_t(k.id)); w.u8(unsigned(k.owner)); w.pos(k.pos); w.vel(k.vel); w.fixed(k.age, kTimeStep); }
    w.var(uint32_t(world.packs.size()));
    for (const Pack& k : world.packs) { w.var(uint32_t(k.id)); w.u8(unsigned(k.kind)); w.pos(k.pos); w.vel(k.vel); w.fixed(k.life, kTimeStep); }

    std::unordered_set<int> present;
    w.var(uint32_t(world.comets.size()));
    for (const Comet& c : world.comets) {
        const bool known = !rocks_.insert(c.id).second;
        present.insert(c.id);
        w.var(uint32_t(c.id) << 1 | unsigned(!known));
        if (!known) write_rock_shape(w, c);
        w.pos(c.pos); w.vel(c.vel); w.angle(c.angle);
        w.fixed(c.spin, kSpinStep);
        w.unit(1 - c.damage());
        w.unit(c.age / tune::kCometFadeIn);
        w.unit(c.apart / tune::kFamilyPeace);
        w.u8(c.thrown > 0 ? unsigned(c.thrower + 1) | unsigned(std::ceil(c.thrown / tune::kThrowTime * 15)) << 4 : 0);
    }
    std::erase_if(rocks_, [&](int id) { return !present.count(id); });

    std::vector<const Debris*> born;
    present.clear();
    for (const Debris& d : world.debris) { present.insert(d.id); if (debris_.insert(d.id).second) born.push_back(&d); }
    std::vector<int> gone;
    for (int id : debris_) if (!present.count(id)) gone.push_back(id);
    for (int id : gone) debris_.erase(id);
    w.var(uint32_t(born.size()));
    for (const Debris* d : born) {
        w.var(uint32_t(d->id));
        w.u8(unsigned(d->module) | unsigned(d->burning) << 4 | unsigned(d->spent) << 5);
        w.u8(unsigned(d->owner + 1));
        w.pos(d->pos); w.vel(d->vel); w.angle(d->angle);
        w.fixed(d->spin, kSpinStep);
        w.fixed(d->life, kTimeStep);
    }
    w.var(uint32_t(gone.size()));
    for (int id : gone) w.var(uint32_t(id));

    if (events.size() > 250) events.resize(250);
    w.var(uint32_t(events.size()));
    for (const Event& e : events) {
        w.u8(unsigned(e.type));
        w.pos(e.pos); w.vel(e.vel);
        w.fixed(e.size, 1 / 64.0f);
        w.u8(unsigned(e.ship + 1));
        w.u8(unsigned(e.detail));
        w.var(uint32_t(e.rock));
    }
    events.clear();
    return std::move(w.out);
}

bool Decoder::decode(Reader& r, const std::array<Seat, kMaxShips>& seats, Snapshot& out) {
    out = {};
    out.tick = r.u32();
    out.ack = r.u32();
    out.pilot = slot_or_none(r);
    const unsigned head = r.u8();
    out.fresh = head & 1;
    out.standing.phase = Phase(head >> 1 & 3);
    out.centre = Centre(head >> 3 & 3);
    out.walls = head >> 5 & 1;
    out.standing.phase_time = r.f32();
    out.standing.round = int(r.var() & 0xffffff);
    out.standing.winner = slot_or_none(r);
    for (int& v : out.standing.scores) v = int16_t(uint16_t(r.u16()));
    if (out.fresh) rocks_.clear();

    const unsigned alive = r.u8();
    for (int i = 0; i < kMaxShips && r.ok(); ++i) {
        if (!(alive >> i & 1)) continue;
        Ship& s = out.ships[size_t(i)];
        s.spawn(i, seats[size_t(i)].team, {}, 0);
        const unsigned parts = r.u16(), attached = parts & 4095, burning = parts >> 12 | r.u8() << 4;
        for (int k = 0; k < kModules; ++k) {
            const bool on = attached >> k & 1;
            s.mod[size_t(k)] = {on ? std::max(r.unit(), 0.002f) * module_specs()[size_t(k)].hp : 0, on, on && (burning >> k & 1)};
        }
        const unsigned stock = r.u8();
        s.rack = {std::min(int(stock & 3), tune::kMissilesPerPylon), std::min(int(stock >> 2 & 3), tune::kMissilesPerPylon)};
        s.mines = std::min(int(stock >> 4 & 3), tune::kMaxMines);
        s.flares = std::min(int(stock >> 6 & 3), tune::kMaxFlares);
        s.refresh();
        Input& in = out.inputs[size_t(i)];
        in.turn = r.sunit();
        in.thrust = r.unit();
        in.reverse = r.unit();
        const unsigned f = r.u8();
        s.overheated = f & 2;
        s.aim_spent = f & 4;
        s.burst = std::min(int(f >> 3 & 7), tune::kBurstShots);
        s.guns = 1 + int(f >> 6 & 3);
        s.shield = r.unit() * Ship::full_shield();
        const unsigned extra = r.u8();
        if ((extra & 7) > unsigned(Special::Emp)) { r.fail(); break; }
        s.special = Special(extra & 7);
        s.special_held = extra & 8;
        s.grip = int(r.var() & 0x3fffffff);
        s.last_hit_by = slot_or_none(r);
        if (i == out.pilot) {
            own_floats(s, [&](float& v) { v = r.f32(); });
            s.lock_target = slot_or_none(r);
            s.pos = wrap(s.pos);
        } else {
            s.pos = r.pos();
            s.vel = r.vel();
            s.angle = r.angle();
            s.spin = r.fixed(kSpinStep);
            s.heat = r.unit();
            s.boost_left = r.fixed(kTimeStep);
            s.boost_wait = r.fixed(kTimeStep);
            s.turning = r.sunit();
            s.charge = r.fixed(kTimeStep);
            s.stun = r.fixed(kTimeStep);
        }
    }

    auto owner = [&](unsigned v) { if (v >= unsigned(kMaxShips)) r.fail(); return int(v & 7); };
    out.bullets.resize(size_t(r.count(800)));
    for (Bullet& b : out.bullets) { b.owner = owner(r.u8()); b.pos = r.pos(); b.vel = r.vel(); b.life = r.unit(); }
    out.missiles.resize(size_t(r.count(300)));
    for (Missile& k : out.missiles) {
        k.id = int(r.var() & 0x3fffffff);
        const unsigned who = r.u8();
        k.owner = int(who & 7);
        k.target = int(who >> 3) - 1;
        if (k.target >= kMaxShips) { r.fail(); k.target = -1; }
        k.flare = int(r.var() & 0x3fffffff) - 1;
        k.pos = r.pos(); k.vel = r.vel(); k.angle = r.angle();
        k.life = r.fixed(kTimeStep);
    }
    out.mines.resize(size_t(r.count(100)));
    for (Mine& k : out.mines) { k.id = int(r.var() & 0x3fffffff); k.owner = owner(r.u8()); k.pos = r.pos(); k.vel = r.vel(); k.age = std::max(0.0f, r.fixed(kTimeStep)); }
    out.flares.resize(size_t(r.count(100)));
    for (Flare& k : out.flares) { k.id = int(r.var() & 0x3fffffff); k.owner = owner(r.u8()); k.pos = r.pos(); k.vel = r.vel(); k.life = r.fixed(kTimeStep); }
    out.seeds.resize(size_t(r.count(60)));
    for (Seed& k : out.seeds) { k.id = int(r.var() & 0x3fffffff); k.owner = owner(r.u8()); k.pos = r.pos(); k.vel = r.vel(); k.age = std::max(0.0f, r.fixed(kTimeStep)); }
    out.packs.resize(size_t(r.count(200)));
    for (Pack& k : out.packs) { k.id = int(r.var() & 0x3fffffff); const unsigned kind = r.u8(); if (kind >= unsigned(kPackKinds)) { r.fail(); break; } k.kind = PackKind(kind); k.pos = r.pos(); k.vel = r.vel(); k.life = r.fixed(kTimeStep); }

    const int rocks = r.count(300);
    std::unordered_map<int, Comet> present;
    for (int i = 0; i < rocks && r.ok(); ++i) {
        const uint32_t head2 = r.var();
        const int id = int(head2 >> 1);
        if (head2 & 1) rocks_[id] = read_rock_shape(r);
        const auto it = rocks_.find(id);
        if (it == rocks_.end()) { r.fail(); break; }
        Comet c = it->second;
        present.emplace(id, c);
        c.id = id;
        c.pos = r.pos(); c.vel = r.vel(); c.angle = r.angle();
        c.spin = r.fixed(kSpinStep);
        c.hp = std::max(r.unit(), 0.002f) * c.toughness();
        c.age = r.unit() * tune::kCometFadeIn;
        c.apart = r.unit() * tune::kFamilyPeace;
        if (const unsigned flight = r.u8(); flight >> 4) {
            c.thrower = int(flight & 15) - 1;
            if (c.thrower < 0 || c.thrower >= kMaxShips) { r.fail(); break; }
            c.thrown = float(flight >> 4) / 15 * tune::kThrowTime;
        }
        out.comets.push_back(c);
    }
    if (r.ok()) rocks_ = std::move(present);

    out.new_debris.resize(size_t(r.count(600)));
    for (Debris& d : out.new_debris) {
        d.id = int(r.var() & 0x3fffffff);
        const unsigned f = r.u8();
        if ((f & 15) >= unsigned(kModules)) { r.fail(); break; }
        d.module = Module(f & 15);
        d.burning = f & 16;
        d.spent = f & 32;
        d.owner = slot_or_none(r);
        d.pos = r.pos(); d.vel = r.vel(); d.angle = r.angle();
        if (out.walls) { // the point it is drawn from may lie just behind a wall, but its middle never does
            const Vec2 middle = d.pos + Rot(d.angle).to_world(module_specs()[size_t(d.module)].centre);
            d.pos += wrap(middle) - middle;
        }
        d.spin = r.fixed(kSpinStep);
        d.life = r.fixed(kTimeStep);
    }
    out.gone_debris.resize(size_t(r.count(2000)));
    for (int& id : out.gone_debris) id = int(r.var() & 0x3fffffff);
    out.events.resize(size_t(r.count(250)));
    for (Event& e : out.events) {
        const unsigned type = r.u8();
        if (type > unsigned(EventType::Emp)) { r.fail(); break; }
        e.type = EventType(type);
        e.pos = r.pos(); e.vel = r.vel();
        e.size = std::max(0.0f, r.fixed(1 / 64.0f));
        e.ship = slot_or_none(r);
        e.detail = int(r.u8());
        e.rock = int(r.var() & 0x3fffffff);
    }
    return r.done();
}

} // namespace net
