// SPDX-License-Identifier: MIT
// Plays many matches without graphics and reports how the bots and rules behave.
// --gates checks the acceptance numbers from PLAN.md, phase 1.
#include "sim/match.hpp"
#include <cstdio>
#include <cstring>

using namespace sim;

struct Outcome { int wins[2] = {}, draws = 0, rounds = 0, slow = 0; double seconds = 0; World::Stats stats[2]; int crashes = 0, packs = 0; };

// One round per game, two bots.
static Outcome duel(Skill a, Skill b, Centre centre, int games, int comets = 2) {
    Outcome o;
    for (int g = 0; g < games; ++g) {
        MatchConfig cfg;
        cfg.world.seed = uint64_t(g) + 1;
        cfg.world.centre = centre;
        cfg.world.comets = comets;
        cfg.rounds_to_win = 1;
        Match m(cfg);
        m.add("a", true, a);
        m.add("b", true, b);
        m.start();
        float t = 0;
        while (m.phase() == Phase::Intro || m.phase() == Phase::Fight) {
            m.step({});
            t += tune::kDt;
            for (auto& k : m.world().kills) o.crashes += k.by < 0;
        }
        ++o.rounds;
        o.seconds += t;
        o.slow += t > tune::kRoundLimit;
        if (m.winner() < 0) ++o.draws; else ++o.wins[m.winner()];
        for (int i = 0; i < 2; ++i) {
            auto& s = m.totals()[i];
            o.packs += s.packs;
            o.stats[i].shots += s.shots; o.stats[i].bullet_hits += s.bullet_hits;
            o.stats[i].missiles += s.missiles; o.stats[i].missile_hits += s.missile_hits;
        }
    }
    return o;
}

// The scenario in which the original AI never fired: a target under thrust that turns regularly.
static double missiles_per_minute(Skill skill, Centre centre) {
    int fired = 0;
    double minutes = 0;
    for (int g = 0; g < 40; ++g) {
        MatchConfig cfg;
        cfg.world.seed = uint64_t(g) + 1;
        cfg.world.centre = centre;
        cfg.rounds_to_win = 100;
        Match m(cfg);
        m.add("target", false);
        m.add("bot", true, skill);
        m.start();
        for (int t = 0; t < 3600; ++t) {
            Inputs in{};
            in[0].thrust = 1;
            in[0].turn = (t / 60) % 4 == 0 ? 1.0f : 0.0f;
            m.step(in);
            if (m.phase() == Phase::Fight) minutes += tune::kDt / 60;
        }
        fired += m.totals()[1].missiles;
    }
    return fired / minutes;
}

static const char* centre_name[] = {"empty", "star", "double star", "black hole", "random"};

int main(int argc, char** argv) {
    const bool gates = argc > 1 && !std::strcmp(argv[1], "--gates");
    const int games = gates ? 200 : 100;
    int failed = 0;
    auto show = [&](const char* what, const Outcome& o) {
        double s = o.seconds;
        std::printf("%-26s wins %3d/%3d draws %2d  mean %5.1f s  timed out %2d  crashes %3d  hit%% %4.1f/%4.1f  missiles/min %4.1f/%4.1f  hits %3d/%3d  packs %d\n",
                    what, o.wins[0], o.wins[1], o.draws, s / o.rounds, o.slow, o.crashes,
                    100.0 * o.stats[0].bullet_hits / std::max(1, o.stats[0].shots), 100.0 * o.stats[1].bullet_hits / std::max(1, o.stats[1].shots),
                    60 * o.stats[0].missiles / s, 60 * o.stats[1].missiles / s, o.stats[0].missile_hits, o.stats[1].missile_hits, o.packs);
    };
    for (int c = 0; c < 4; ++c) {
        std::printf("-- %s\n", centre_name[c]);
        if (!gates) {
            show("easy v easy", duel(Skill::Easy, Skill::Easy, Centre(c), games));
            show("normal v easy", duel(Skill::Normal, Skill::Easy, Centre(c), games));
            show("hard v normal", duel(Skill::Hard, Skill::Normal, Centre(c), games));
            show("hard v hard", duel(Skill::Hard, Skill::Hard, Centre(c), games));
        }
        Outcome n = duel(Skill::Normal, Skill::Normal, Centre(c), games), h = duel(Skill::Hard, Skill::Easy, Centre(c), games);
        show("normal v normal", n);
        show("hard v easy", h);
        double rate = missiles_per_minute(Skill::Normal, Centre(c));
        std::printf("normal bot, moving target: %.1f missiles per minute\n", rate);
        auto gate = [&](bool ok, const char* what) { if (!ok) { ++failed; std::printf("GATE FAILED: %s\n", what); } };
        gate(rate >= 2, "at least 2 missiles per minute at a moving target");
        gate(h.wins[0] >= 0.7 * h.rounds, "hard beats easy in 70% of games");
        gate(n.slow <= 0.05 * n.rounds && h.slow <= 0.05 * h.rounds, "95% of games decided before the time limit");
    }
    std::printf("%d gates failed\n", failed);
    return gates && failed;
}
