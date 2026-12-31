// SPDX-License-Identifier: MIT
#include "soundstage.hpp"

namespace audio {
using namespace sim;

void Soundstage::idle() {
    heat_ = 0;
    synth.scene = {};
}

void Soundstage::tick(const World& w, unsigned locals) {
    auto mine = [&](int ship) { return ship >= 0 && (locals >> ship & 1); };
    for (const Event& e : w.events) {
        // The whole arena is on screen, so sounds pan by screen position. Your own are louder.
        const float pan = e.pos.x / (kArenaW / 2), near = mine(e.ship) ? 1.0f : 0.55f;
        auto play = [&](Sfx s, float gain, float excite) { synth.play(s, gain, pan); heat_ += excite; };
        switch (e.type) {
        case EventType::Shot: play(Sfx::Shot, near * 0.8f, 0.006f); break;
        case EventType::Hit: play(Sfx::Hit, near * std::min(1.4f, 0.8f + e.size * 0.1f), 0.02f); break;
        case EventType::Blast: play(e.size > 100 ? Sfx::BigBlast : Sfx::Blast, std::min(1.1f, 0.45f + e.size / 110), 0.1f); break;
        case EventType::ModuleLost: play(Sfx::Tear, near, 0.05f); break;
        case EventType::ShipLost: play(Sfx::BigBlast, 1, 0.3f); break;
        case EventType::CometHit: play(Sfx::Hit, 0.3f, 0.005f); break;
        case EventType::CometBreak: play(e.detail < 10 ? Sfx::IceBreak : Sfx::RockBreak, 0.4f + e.size / 55, 0.05f); break;
        case EventType::MissileLaunch: play(Sfx::Launch, near, 0.08f); break;
        case EventType::MineDrop: play(Sfx::Mine, near, 0.02f); break;
        case EventType::FlareDrop: play(Sfx::Flare, near, 0.05f); break;
        case EventType::Boost: play(Sfx::Boost, near, 0.03f); break;
        case EventType::Ignite: play(Sfx::Ignite, near, 0.03f); break;
        case EventType::Swallowed: play(e.detail ? Sfx::Inferno : Sfx::Crush, std::min(1.1f, 0.10f + e.size / 32), 0.004f * e.size); break;
        case EventType::Ram: play(Sfx::Ram, near * std::min(1.2f, 0.4f + e.size * 0.2f), 0.05f); break;
        case EventType::Overheat: if (mine(e.ship)) play(Sfx::Overheat, 1, 0); break;
        case EventType::PackTaken: play(e.detail > 1 ? Sfx::PackSpecial : e.detail ? Sfx::PackAmmo : Sfx::PackRepair, near, 0); break;
        case EventType::SeedLaunch: play(Sfx::Seed, near, 0.1f); break;
        case EventType::WellOpen: play(Sfx::Well, 1, 0.3f); break;
        case EventType::Charge: play(Sfx::Charge, std::max(near, 0.8f), 0.1f); break; // a warning to everybody
        case EventType::Beam: play(Sfx::Beam, 1, 0.3f); break;
        case EventType::Throw: play(Sfx::Throw, 1, 0.2f); break;
        case EventType::Emp: play(Sfx::Emp, 1, 0.2f); break;
        case EventType::PackDrop: break;
        }
    }

    Scene& s = synth.scene;
    s.engine = s.boost = s.fire = s.engine_pan = 0;
    tick_wait_ -= tune::kDt;
    warn_wait_ -= tune::kDt;
    alarm_wait_ -= tune::kDt;
    float lock = 0, danger = 1e9f;
    for (const Ship& ship : w.ships) {
        if (!ship.alive || !mine(ship.id)) continue;
        s.engine = std::max(s.engine, std::max(ship.thrusting * ship.thrust_accel / tune::kThrustAccel, 0.5f * ship.reversing));
        s.boost = std::max(s.boost, ship.boost_left > 0 ? 0.8f : 0.0f);
        s.engine_pan = ship.pos.x / (kArenaW / 2);
        for (auto& m : ship.mod) if (m.attached && m.burning) s.fire = 1;
        if (ship.critical() && alarm_wait_ <= 0) { synth.play(Sfx::Alarm); alarm_wait_ = 0.6f + 1.1f * ship.health(Module::Core); }
        if (ship.critical()) s.fire = 1.6f;
        if (ship.lock_target >= 0) lock = std::max(lock, ship.lock);
        for (const Missile& m : w.missiles)
            if (m.target == ship.id && m.flare < 0) danger = std::min(danger, w.distance(m.pos, ship.pos));
    }
    for (const Mine& m : w.mines) { // beeps on the same rhythm as the blinking light
        auto beat = [](float age) { float t = age / tune::kMineFuse; return std::floor(t * t * 9); };
        if (m.age > 0 && beat(m.age) != beat(m.age - tune::kDt)) synth.play(Sfx::Fuse, 0.8f, m.pos.x / (kArenaW / 2));
    }
    for (const Event& e : w.events)
        if (e.type == EventType::MissileLaunch && e.detail && mine(e.ship)) synth.play(Sfx::LockDone);
    if (lock > 0 && tick_wait_ <= 0) { synth.play(Sfx::LockTick); tick_wait_ = 0.22f - 0.15f * lock; }
    if (danger < 700 && warn_wait_ <= 0) { synth.play(Sfx::Warning, danger < 250 ? 1.0f : 0.6f); warn_wait_ = 0.12f + danger / 1100; heat_ += 0.05f; }

    heat_ = std::min(heat_, 1.6f) * (1 - 0.35f * tune::kDt);
    s.action = std::min(1.0f, heat_);
}

} // namespace audio
