// SPDX-License-Identifier: MIT
#pragma once
#include "bot.hpp"
#include <string>

namespace sim {

enum class Rule : uint8_t { Rounds, Timed };

struct MatchConfig {
    WorldConfig world;
    bool teams = false; // otherwise everyone for themselves
    Rule rule = Rule::Rounds;
    int rounds_to_win = 3;
    float time_limit = 240; // Timed only
};

struct Seat {
    bool used = false, bot = false;
    Skill skill = Skill::Normal;
    int team = 0; // equals the slot number when teams are off
    std::string name;
};

enum class Phase : uint8_t { Intro, Fight, RoundOver, Done };

class Match {
public:
    explicit Match(const MatchConfig& cfg);
    int add(const std::string& name, bool bot, Skill skill = Skill::Normal, int team = 0);
    void seat(int slot, const std::string& name, bool bot, Skill skill, int team);
    // Hands a seat over, for players who drop out or come back.
    void set_bot(int slot, bool bot, Skill skill = Skill::Normal);
    void start();
    void step(const Inputs& humans); // inputs in bot seats are ignored

    const MatchConfig& config() const { return cfg_; }
    World& world() { return world_; }
    const World& world() const { return world_; }
    Phase phase() const { return phase_; }
    float phase_time() const { return phase_time_; }
    float time_left() const;
    int round() const { return round_; }
    int winner() const { return winner_; } // team; -1 for a draw
    const std::array<Seat, kMaxShips>& seats() const { return seats_; }
    const std::array<int, kMaxShips>& scores() const { return scores_; } // per team
    const std::array<int, kMaxShips>& kills() const { return kills_; }   // per slot
    const std::array<World::Stats, kMaxShips>& totals() const { return totals_; }
    const Inputs& inputs() const { return inputs_; } // of the latest step, the bots' included

    // A client's copy of a match that runs on a server: takes over everything but the world.
    struct Standing {
        Phase phase = Phase::Intro;
        float phase_time = 0;
        int round = 0, winner = -1;
        std::array<int, kMaxShips> scores{}, kills{};
    };
    Standing standing() const { return {phase_, phase_time_, round_, winner_, scores_, kills_}; }
    void mirror(const Standing& s, const std::array<Seat, kMaxShips>& seats);

private:
    void begin_round();
    void end_round(int winner);
    void set_phase(Phase p) { phase_ = p; phase_time_ = 0; }

    MatchConfig cfg_;
    Rng rng_;
    World world_;
    Inputs inputs_{};
    std::array<Seat, kMaxShips> seats_{};
    std::array<Bot, kMaxShips> bots_;
    std::array<int, kMaxShips> scores_{}, kills_{};
    std::array<float, kMaxShips> respawn_{};
    std::array<World::Stats, kMaxShips> totals_{};
    Phase phase_ = Phase::Intro;
    float phase_time_ = 0;
    int round_ = 0, winner_ = -1;
};

} // namespace sim
