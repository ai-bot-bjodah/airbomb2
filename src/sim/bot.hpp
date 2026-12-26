// SPDX-License-Identifier: MIT
#pragma once
#include "world.hpp"

namespace sim {

enum class Skill : uint8_t { Easy, Normal, Hard };

// Computer pilot. It sees the same world as a player and answers with the same Input.
// Skill changes reactions and aim, never the rules.
class Bot {
public:
    enum class Mode : uint8_t { Attack, Evade, Avoid, BreakOff, Collect };

    explicit Bot(Skill skill = Skill::Normal, uint64_t seed = 1);
    Input think(const World& w, int self);
    Mode mode() const { return mode_; }
    Skill skill() const { return skill_; }

private:
    struct Danger { float time = 1e9f; Vec2 escape; bool comet = false; Vec2 at; };
    Danger look_ahead(const World& w, const Ship& s) const;
    void observe(const World& w, const Ship& s);
    float face(const Ship& s, Vec2 dir, float thrust) const;
    bool clear_shot(const World& w, const Ship& s, Vec2 dir, float range) const;

    Skill skill_;
    Rng rng_;
    Mode mode_ = Mode::Attack;
    int ticks_ = 0, target_ = -1, handled_missile_ = 0, missiles_seen_ = 0;
    double seen_at_ = 0;
    Vec2 seen_pos_, seen_vel_;
    float aim_error_ = 0, missile_wait_ = 1, aiming_ = 0, mine_wait_ = 2, break_left_ = 0, break_wait_ = 0;
    Vec2 break_dir_;
};

} // namespace sim
