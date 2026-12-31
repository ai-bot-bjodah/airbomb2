// SPDX-License-Identifier: MIT
#include "bot.hpp"

namespace sim {
using namespace tune;

namespace {
struct Traits {
    int react;          // ticks between looks at the world
    float aim, lead;    // aim noise in radians, share of the correct lead angle
    float missile_gap;  // seconds between launches
    float flare, foresight, slop, boost;
    float agility;      // share of the ship's steering the pilot dares to use
    float mine_gap;     // seconds between looking for a chance to drop a mine
};
constexpr Traits kTraits[3] = {
    {26, 0.17f, 0.35f, 8.0f, 0.25f, 0.8f, 0.08f, 0.1f, 0.6f, 14},
    {9, 0.06f, 0.8f, 2.8f, 0.6f, 0.9f, 0.05f, 0.5f, 0.85f, 6},
    {3, 0.014f, 1.0f, 1.0f, 0.95f, 0.9f, 0.02f, 1.0f, 1.0f, 2.5f},
};

// Direction to aim a shot of the given speed at something moving relative to the shooter.
Vec2 intercept(Vec2 r, Vec2 v, float speed, float lead, float& time) {
    float a = speed * speed - len2(v), b = dot(r, v), c = len2(r);
    time = a > 1 ? (b + std::sqrt(b * b + a * c)) / a : 10.0f;
    return r + v * (time * lead);
}

// Running away into a wall gains nothing: turn along it instead.
Vec2 off_the_wall(const World& w, Vec2 at, Vec2 dir) {
    if (!w.config().walls) return dir;
    if (std::abs(at.x) > kArenaW / 2 - 90 && at.x * dir.x > 0) dir.x *= -0.5f;
    if (std::abs(at.y) > kArenaH / 2 - 90 && at.y * dir.y > 0) dir.y *= -0.5f;
    return dir;
}
} // namespace

Bot::Bot(Skill skill, uint64_t seed) : skill_(skill), rng_(seed), mine_wait_(kTraits[int(skill)].mine_gap) {}

float Bot::face(const Ship& s, Vec2 dir, float thrust) const {
    float err = wrap_angle(heading(dir) - s.angle);
    // Without a wing, one way is barred: go round the other way, unless nearly there.
    if (std::abs(err) > 0.3f && (err > 0 ? s.left : s.right) <= 0) err -= std::copysign(kTau, err);
    float want = err * 7 - s.pull * thrust / kTurnResponse; // lean against lopsided engines
    const float most = kTraits[int(skill_)].agility;
    return std::clamp(want / (kTurnRate * s.steer * std::max(want > 0 ? s.left : s.right, 0.1f)), -most, most);
}

Bot::Danger Bot::look_ahead(const World& w, const Ship& s) const {
    const float horizon = kTraits[int(skill_)].foresight;
    Danger worst;
    // `early` looks further ahead and reacts sooner, for things that are deadly and pull us in.
    auto check = [&](Vec2 pos, Vec2 vel, float radius, bool comet, float early = 1) {
        Vec2 r = w.to(s.pos, pos), v = vel - s.vel;
        float vv = len2(v), t = vv > 1 ? std::clamp(-dot(r, v) / vv, 0.0f, horizon * early) : 0.0f;
        Vec2 miss = r + v * t; // from us to the obstacle at the closest point
        float gap = len(miss);
        if (gap >= radius) return;
        float when = std::max(0.0f, t - radius / std::max(len(v), 60.0f)) / early; // about when we get there
        if (when >= worst.time) return;
        Vec2 away = gap > radius * 0.25f ? -unit(miss) : perp(unit(v)) * (cross(v, r) > 0 ? 1.0f : -1.0f);
        worst = {when, unit(away - unit(r) * 0.35f), comet, r};
    };
    for (const Body& b : w.bodies()) {
        // A heavy centre needs a wider berth than its size suggests, as gravity bends us inwards.
        check(b.pos, b.vel, b.radius * (b.hot ? kHeatZone : 1.6f) + 45, false, 1.9f);
    }
    for (const Seed& k : w.seeds) if (k.age < kSeedFuse) check(k.pos, k.vel, 100, false);
    for (const Comet& c : w.comets) if (c.age > kCometFadeIn - 0.6f && c.thrower != s.id) check(c.pos, c.vel, c.reach + 26, true);
    for (const Mine& m : w.mines) {
        // Out of the blast before the fuse runs out, or it hurts. Slower pilots notice later.
        if (!w.can_hurt(m.owner, s) || m.age < float(kTraits[int(skill_)].react) * kDt) continue;
        const float left = kMineFuse - m.age;
        const Vec2 r = w.to(m.pos, s.pos), then = r + (s.vel - m.vel) * left;
        if (len(then) > kMineBlast + 30) continue;
        // Right on top of it every way out is equally long, so keep the one we already have.
        const Vec2 out = unit(r) * std::min(1.0f, len(r) / 90) + s.forward() * 0.8f + s.vel * 0.004f;
        worst = {0.05f, unit(out, s.forward()), false, -r};
    }
    return worst;
}

void Bot::observe(const World& w, const Ship& s) {
    float best = 1e9f;
    int pick = -1;
    for (const Ship& o : w.ships) {
        if (!o.alive || !w.hostile(s.id, o.id)) continue;
        float cost = w.distance(s.pos, o.pos) + 140 * std::abs(wrap_angle(heading(w.to(s.pos, o.pos)) - s.angle)) / kPi
                     + 120 * o.hull() - (o.id == target_ ? 90.0f : 0.0f) - (o.id == s.last_hit_by ? 40.0f : 0.0f);
        if (cost < best) { best = cost; pick = o.id; }
    }
    target_ = pick;
    if (pick >= 0) { seen_pos_ = w.ships[pick].pos; seen_vel_ = w.ships[pick].vel; seen_at_ = w.time(); }
    aim_error_ = 0.75f * aim_error_ + 0.66f * kTraits[int(skill_)].aim * rng_.gauss();
}

bool Bot::clear_shot(const World& w, const Ship& s, Vec2 dir, float range) const {
    auto blocks = [&](Vec2 pos, float radius) {
        Vec2 r = w.to(s.pos, pos);
        float along = dot(r, dir);
        return along > 0 && along < range && std::abs(cross(dir, r)) < radius;
    };
    for (const Body& b : w.bodies()) if (blocks(b.pos, b.radius)) return false;
    for (const Comet& c : w.comets) if (c.solid() && c.size() > 0 && blocks(c.pos, c.radius)) return false;
    for (const Ship& o : w.ships) if (o.alive && o.id != s.id && !w.hostile(s.id, o.id) && blocks(o.pos, 20)) return false;
    return true;
}

Input Bot::think(const World& w, int self) {
    const Ship& s = w.ships[self];
    Input in;
    if (!s.alive) { ticks_ = missiles_seen_ = 0; aiming_ = 0; return in; }
    const Traits& tr = kTraits[int(skill_)];
    for (float* t : {&missile_wait_, &mine_wait_, &break_left_, &break_wait_}) *t = std::max(0.0f, *t - kDt);
    if (ticks_++ % tr.react == 0 || target_ < 0 || !w.ships[target_].alive) observe(w, s);

    // Nearest homing missile. Every pilot gets this warning.
    const Missile* threat = nullptr;
    float impact = 1e9f;
    for (const Missile& m : w.missiles) {
        if (m.target != self || m.flare >= 0) continue;
        Vec2 r = w.to(m.pos, s.pos);
        float t = len(r) / std::max(dot(m.vel - s.vel, unit(r)), 120.0f);
        if (t < impact) { impact = t; threat = &m; }
    }
    const Danger danger = look_ahead(w, s);

    Vec2 r = w.to(s.pos, seen_pos_ + seen_vel_ * float(w.time() - seen_at_));
    const float range = target_ >= 0 ? len(r) : 1e9f;
    const Vec2 closing = seen_vel_ - s.vel;
    if (target_ >= 0 && break_left_ <= 0 && break_wait_ <= 0) {
        bool merge = range < 105 && dot(unit(r), closing) < -40;
        bool hurt = s.hull() < 0.4f && range < 260 && rng_.chance(0.6f * kDt);
        if (merge || hurt) {
            break_left_ = merge ? 0.55f : 1.3f;
            break_wait_ = break_left_ + (merge ? 0.8f : 4.0f);
            Vec2 side = perp(unit(r));
            break_dir_ = merge ? unit(side * (dot(side, s.vel) >= 0 ? 1.0f : -1.0f) + unit(r) * 0.4f) : -unit(r);
        }
    }

    // Score the options; the highest wins afresh every tick, so no mode can trap the pilot.
    // A pack is worth a detour when it would help and is not much further away than the enemy.
    const Pack* wanted = nullptr;
    float pack_range = s.critical() ? 900.0f : 380.0f; // a wreck has nothing better to do
    for (const Pack& p : w.packs) {
        const bool repair = p.kind == PackKind::Repair, special = special_in(p.kind) != Special::None;
        if (special && s.special != Special::None) continue; // one is enough
        const bool needed = special || (repair ? s.hull() < 0.75f : s.missiles() < 2);
        const bool useful = needed || (repair ? s.hull() >= kShieldFrom && s.shield < 0.5f * Ship::full_shield() : s.guns < kMaxGuns);
        float d = w.distance(s.pos, p.pos) + (needed ? 0.0f : 100.0f);
        if (useful && d < pack_range && d / 150 < p.life) { pack_range = d; wanted = &p; }
    }

    float score[5];
    score[int(Mode::Attack)] = target_ >= 0 ? 0.5f : 0.1f;
    score[int(Mode::Evade)] = threat ? 1.7f - impact : 0;
    score[int(Mode::Avoid)] = danger.time < tr.foresight ? 1.9f - danger.time : 0;
    score[int(Mode::BreakOff)] = break_left_ > 0 ? 0.7f : 0;
    score[int(Mode::Collect)] = wanted ? (s.critical() ? 1.2f : 0.75f) - pack_range / 1500 : 0;
    mode_ = Mode(std::max_element(score, score + 5) - score);

    float facing = 0;
    switch (mode_) {
    case Mode::Evade: {
        // Put the missile on the beam: it has to turn hardest there.
        Vec2 los = unit(w.to(threat->pos, s.pos)), side = perp(los);
        Vec2 dir = side * (dot(side, s.forward()) >= 0 ? 1.0f : -1.0f) + los * 0.35f;
        dir = off_the_wall(w, s.pos, dir);
        in.thrust = 1;
        in.turn = face(s, dir, 1);
        in.boost = impact < 0.8f && s.boost_wait <= 0 && dot(unit(dir), s.forward()) > 0.6f;
        break;
    }
    case Mode::Avoid: {
        facing = dot(danger.escape, s.forward());
        in.thrust = facing > 0.2f ? 1.0f : 0.0f;
        in.turn = face(s, danger.escape, in.thrust);
        in.reverse = facing < -0.3f; // backing off beats turning round first
        in.boost = danger.time < 0.25f && facing > 0.75f && s.boost_wait <= 0;
        in.fire = danger.comet && dot(unit(danger.at), s.forward()) > 0.97f && !s.overheated;
        break;
    }
    case Mode::BreakOff:
        in.thrust = 1;
        in.turn = face(s, off_the_wall(w, s.pos, break_dir_), 1);
        break;
    case Mode::Collect: {
        Vec2 go = w.to(s.pos, wanted->pos) + (wanted->vel - s.vel) * 0.9f; // cancel drift on the way
        in.thrust = dot(unit(go), s.forward()) > 0.5f ? 1.0f : 0.0f;
        in.turn = face(s, go, in.thrust);
        break;
    }
    case Mode::Attack: {
        if (target_ < 0) { in.reverse = dot(s.vel, s.forward()) > 15; break; }
        float time;
        Vec2 aim = intercept(r, closing, kBulletSpeed, tr.lead, time);
        aim = Rot(aim_error_).to_world(aim);
        const float closing_speed = -dot(closing, unit(r));
        facing = dot(unit(r), s.forward());
        if (range > 290 && aiming_ <= 0) aim = r + closing * 0.6f; // too far to shoot: fly there, cancelling drift
        if (facing > 0.4f && (range > 170 || closing_speed < 60)) in.thrust = 1;
        in.reverse = skill_ != Skill::Hard && range < 130 && closing_speed > 90; // slowing down invites a mine
        in.turn = face(s, aim, in.thrust);
        in.boost = range > 380 && facing > 0.95f && s.boost_wait <= 0 && rng_.chance(tr.boost * 2 * kDt);
        break;
    }
    }

    // Weapons are used in every mode, whenever they bear.
    if (target_ >= 0) {
        float time;
        Vec2 aim = Rot(aim_error_).to_world(intercept(r, closing, kBulletSpeed, tr.lead, time));
        float off = std::abs(wrap_angle(heading(aim) - s.angle));
        const bool clear = clear_shot(w, s, s.forward(), range);
        if (off < std::atan2(13.0f, range) + tr.slop && time < kBulletLife * 0.95f && clear && s.heat < 0.93f) in.fire = true;
        // Missiles: hold for a lock at a distance, tap for a straight shot up close.
        const float nose_off = std::abs(wrap_angle(heading(r) - s.angle));
        if (s.missiles() < missiles_seen_ || aiming_ > 3) { // launched, or no luck this time
            aiming_ = 0;
            missile_wait_ = tr.missile_gap * rng_.range(0.7f, 1.4f);
        } else if (aiming_ > 0 || (missile_wait_ <= 0 && s.missiles() > 0 && range > 150 && range < 850 && nose_off < kLockCone && clear)) {
            aiming_ += kDt;
            in.missile = true;
        } else if (missile_wait_ <= 0 && s.missiles() > 0 && range > 60 && range <= 150 && off < 0.08f && clear) {
            in.missile = true; // released next tick
            missile_wait_ = tr.missile_gap * 2;
        }
        if (mine_wait_ <= 0 && s.mines > 0 && range < 150) {
            // Worth dropping when they will still be near it at the bang and we will not.
            const float them = len(r + seen_vel_ * kMineFuse), us = len(s.vel) * kMineFuse * (1 - kMineCarry) +
                                                                               (skill_ != Skill::Easy && s.boost_wait <= 0 ? 80.0f : 0.0f);
            if (them < kMineBlast * 0.75f && us > kMineBlast + kShipReach) {
                in.mine = true;
                mine_wait_ = tr.mine_gap * rng_.range(0.7f, 1.3f);
            }
        }
    }
    if (s.special == Special::Lance && s.charge > 0 && target_ >= 0) {
        in.turn = face(s, r + closing * s.charge, 0); // hold it on them while it charges
    } else if (s.special != Special::None && s.charge <= 0 && s.stun <= 0) {
        const float off = std::abs(wrap_angle(heading(r) - s.angle));
        bool now = false;
        switch (s.special) {
        case Special::Singularity: now = range > 230 && range < 430 && off < 0.2f; break;
        case Special::Lance: now = range < 600 && off < 0.12f && clear_shot(w, s, s.forward(), range); break;
        case Special::Tamer: now = range < 700 && off < kGripCone; break;
        case Special::Emp: now = range < 230 || (threat && impact < 0.7f); break;
        case Special::None: break;
        }
        in.special = now && rng_.chance(10 / float(tr.react) * kDt * 4); // better pilots seize the moment
    }
    missiles_seen_ = s.missiles();
    if (threat && impact < 0.9f && s.flares > 0 && threat->id != handled_missile_) {
        handled_missile_ = threat->id;
        in.flare = rng_.chance(tr.flare);
    }
    return in;
}

} // namespace sim
