// SPDX-License-Identifier: MIT
// The state of a match on the wire, 30 times a second.
//
// What changes is sent every time in rounded form; what never changes (the shape of a rock, a piece of
// debris on its ballistic path) once, when the receiver first meets it. The connection is reliable and
// ordered, so the sender knows what each receiver knows, and leaving out a snapshot does no harm.
#pragma once
#include "messages.hpp"
#include <unordered_map>
#include <unordered_set>

namespace net {

class Encoder { // one per receiver
public:
    // pilot: the receiver's ship, or -1. ack: the last of its inputs that went into this state.
    std::string encode(const sim::Match& m, int pilot, uint32_t ack, std::vector<sim::Event>& events);
    void forget() { rocks_.clear(); debris_.clear(); round_ = -1; }

private:
    std::unordered_set<int> rocks_, debris_;
    int round_ = -1;
};

struct Snapshot {
    uint32_t tick = 0, ack = 0;
    bool fresh = false; // first of a round: nothing carries over
    int pilot = -1;
    sim::Match::Standing standing;
    sim::Centre centre = sim::Centre::Empty;
    bool walls = false;
    std::array<sim::Ship, sim::kMaxShips> ships;
    sim::Inputs inputs{}; // what the pilots were doing
    std::vector<sim::Bullet> bullets;
    std::vector<sim::Missile> missiles;
    std::vector<sim::Mine> mines;
    std::vector<sim::Flare> flares;
    std::vector<sim::Seed> seeds;
    std::vector<sim::Pack> packs;
    std::vector<sim::Comet> comets;
    std::vector<sim::Debris> new_debris;
    std::vector<int> gone_debris;
    std::vector<sim::Event> events;
};

class Decoder {
public:
    bool decode(Reader& r, const std::array<sim::Seat, sim::kMaxShips>& seats, Snapshot& out);
    void forget() { rocks_.clear(); }

private:
    std::unordered_map<int, sim::Comet> rocks_;
};

} // namespace net
