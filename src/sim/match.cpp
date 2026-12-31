// SPDX-License-Identifier: MIT
#include "match.hpp"

namespace sim {
using namespace tune;

Match::Match(const MatchConfig& cfg) : cfg_(cfg), rng_(cfg.world.seed ^ 0x9e3779b97f4a7c15ull), world_(cfg.world) {}

void Match::seat(int slot, const std::string& name, bool bot, Skill skill, int team) {
    seats_[size_t(slot)] = {true, bot, skill, cfg_.teams ? std::clamp(team, 0, kMaxShips - 1) : slot, name};
    bots_[size_t(slot)] = Bot(skill, rng_.next());
}

void Match::mirror(const Standing& s, const std::array<Seat, kMaxShips>& seats) {
    phase_ = s.phase;
    phase_time_ = s.phase_time;
    round_ = s.round;
    winner_ = s.winner;
    scores_ = s.scores;
    kills_ = s.kills;
    seats_ = seats;
}

int Match::add(const std::string& name, bool bot, Skill skill, int team) {
    for (int i = 0; i < kMaxShips; ++i) {
        if (seats_[i].used) continue;
        seat(i, name, bot, skill, team);
        return i;
    }
    return -1;
}

void Match::set_bot(int slot, bool bot, Skill skill) {
    seats_[slot].bot = bot;
    seats_[slot].skill = skill;
    if (bot) bots_[slot] = Bot(skill, rng_.next());
}

void Match::start() {
    round_ = 0;
    scores_ = {};
    kills_ = {};
    totals_ = {};
    begin_round();
}

float Match::time_left() const {
    float limit = cfg_.rule == Rule::Timed ? cfg_.time_limit : kRoundLimit;
    return phase_ == Phase::Intro ? limit : phase_ == Phase::Fight ? std::max(0.0f, limit - phase_time_) : 0.0f;
}

void Match::begin_round() {
    ++round_;
    winner_ = -1;
    WorldConfig wc = cfg_.world;
    wc.seed = uint64_t(rng_.next()) << 32 | rng_.next(); // also redraws a random centre
    world_ = World(wc);
    respawn_ = {};

    // Evenly around an ellipse, team mates side by side, starting point rotated every round.
    std::vector<int> order;
    for (int team = 0; team < kMaxShips; ++team)
        for (int i = 0; i < kMaxShips; ++i) if (seats_[i].used && seats_[i].team == team) order.push_back(i);
    const float n = float(order.size()), turn = float(rng_.below(int(std::max(n, 1.0f))));
    for (size_t k = 0; k < order.size(); ++k) {
        float a = kTau * (float(k) + turn) / n;
        Vec2 p = n <= 2 ? Vec2{400 * std::cos(a), 0} : Vec2{560 * std::cos(a), 300 * std::sin(a)};
        world_.spawn_ship(order[k], seats_[order[k]].team, p, a + kPi / 2);
    }
    world_.seed_comets();
    set_phase(Phase::Intro);
}

void Match::end_round(int winner) {
    winner_ = winner;
    if (cfg_.rule == Rule::Rounds && winner >= 0) ++scores_[winner];
    set_phase(Phase::RoundOver);
}

void Match::step(const Inputs& humans) {
    phase_time_ += kDt;
    if (phase_ == Phase::Intro) {
        world_.events.clear();
        world_.kills.clear();
        if (phase_time_ >= kIntroTime) set_phase(Phase::Fight);
        return;
    }
    Inputs in{};
    if (phase_ != Phase::Done)
        for (int i = 0; i < kMaxShips; ++i)
            if (seats_[i].used) in[i] = seats_[i].bot ? bots_[i].think(world_, i) : humans[i];
    inputs_ = in;
    const auto before = world_.stats;
    world_.step(in);
    for (int i = 0; i < kMaxShips; ++i) {
        const auto &a = before[i], &b = world_.stats[i];
        auto& t = totals_[i];
        t.shots += b.shots - a.shots;
        t.bullet_hits += b.bullet_hits - a.bullet_hits;
        t.missiles += b.missiles - a.missiles;
        t.missile_hits += b.missile_hits - a.missile_hits;
        t.kills += b.kills - a.kills;
        t.packs += b.packs - a.packs;
        t.damage += b.damage - a.damage;
    }

    if (phase_ == Phase::RoundOver) {
        if (phase_time_ < kRoundOverTime) return;
        bool done = cfg_.rule == Rule::Timed;
        for (int s : scores_) done |= s >= cfg_.rounds_to_win;
        if (done) set_phase(Phase::Done);
        else begin_round();
        return;
    }
    if (phase_ != Phase::Fight) return;

    for (auto& k : world_.kills) {
        if (k.by >= 0) {
            int point = world_.hostile(k.by, k.victim) ? 1 : -1;
            kills_[k.by] += point;
            if (cfg_.rule == Rule::Timed) scores_[seats_[k.by].team] += point;
        }
        respawn_[k.victim] = kRespawnTime;
    }

    if (cfg_.rule == Rule::Timed) {
        for (int i = 0; i < kMaxShips; ++i) {
            if (!seats_[i].used || world_.ships[i].alive || (respawn_[i] -= kDt) > 0) continue;
            for (int attempt = 0; attempt < 30; ++attempt) {
                Vec2 p{rng_.range(-kArenaW / 2, kArenaW / 2), rng_.range(-kArenaH / 2, kArenaH / 2)};
                if (cfg_.world.walls) p = world_.inside(p, 60);
                bool clear = world_.clearance(p) > 230;
                for (const Comet& c : world_.comets) clear &= world_.distance(c.pos, p) > c.radius + 90;
                clear = clear && !world_.rocks_due(p, kRockWarning);
                if (!clear && attempt < 29) continue;
                if (world_.clearance(p) > 120) world_.spawn_ship(i, seats_[i].team, p, rng_.range(-kPi, kPi));
                break;
            }
        }
        if (phase_time_ >= cfg_.time_limit) {
            int best = -1;
            bool tie = false;
            for (int t = 0; t < kMaxShips; ++t) {
                bool present = false;
                for (auto& s : seats_) present |= s.used && s.team == t;
                if (!present) continue;
                if (best < 0 || scores_[t] > scores_[best]) { best = t; tie = false; }
                else if (scores_[t] == scores_[best]) tie = true;
            }
            end_round(tie ? -1 : best);
        }
        return;
    }

    std::array<float, kMaxShips> hull{};
    unsigned present = 0, standing = 0;
    for (int i = 0; i < kMaxShips; ++i) {
        if (!seats_[i].used) continue;
        present |= 1u << seats_[i].team;
        if (world_.ships[i].alive) { standing |= 1u << seats_[i].team; hull[seats_[i].team] += world_.ships[i].hull(); }
    }
    const bool alone = (present & (present - 1)) == 0; // free flight, nobody to beat
    const bool decided = standing == 0 || (!alone && (standing & (standing - 1)) == 0);
    if (decided || (phase_time_ >= kRoundLimit && !alone)) {
        // Out of time: the side in better shape takes the round.
        int best = -1;
        for (int t = 0; t < kMaxShips; ++t)
            if ((standing >> t & 1) && (best < 0 || hull[t] > hull[best])) best = t;
        end_round(best);
    }
}

} // namespace sim
