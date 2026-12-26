// SPDX-License-Identifier: MIT
// The client's half of online play, without the socket: feed it what arrives, send what it asks to.
#pragma once
#include "snapshot.hpp"
#include <deque>
#include <functional>
#include <memory>
#include <utility>

namespace net {

class Remote {
public:
    std::function<void(std::string)> send;

    // --- lobby
    enum class Where { Connecting, Lobby, Room };
    Where where = Where::Connecting;
    std::vector<RoomLine> rooms;
    RoomState room;
    std::string token;   // lets the server recognise us after a lost connection
    std::string name;    // as the server accepted it
    std::string notice;  // latest message for the player
    bool outdated = false; // server and client speak different versions
    bool final = false;    // the server hung up on purpose: do not come back
    struct Line {
        std::string who, text;
        uint32_t at = 0;
        float age(uint32_t clock) const { return float(clock - at) * sim::tune::kDt; }
    };
    uint32_t clock() const { return clock_; } // ticks
    std::deque<Line> chat;

    void hello(const std::string& name, const std::string& token);
    void create();
    void join(const std::string& code, const std::string& password);
    void leave();
    void configure(const RoomConfig& c);
    void ready(bool on);
    void take_seat(int slot);
    void say(const std::string& text);
    void start();
    bool host() const { return where == Where::Room && !room.members.empty() && room.members[size_t(room.you)].host; }

    bool receive(std::string_view message); // false: not something our server would say

    // --- match
    bool playing() const { return match_ != nullptr; }
    void tick(const sim::Input& mine); // 60 times a second
    const sim::Match& match() const { return *match_; }
    int pilot() const { return pilot_; }
    bool new_round() { return std::exchange(new_round_, false); } // since the last call
    float round_trip() const { return round_trip_; }              // seconds
    struct Quality { double corrected = 0, worst = 0; long snapshots = 0, bytes = 0; }; // how far predictions were off
    Quality quality;

private:
    void apply(Snapshot&& s);
    void present();
    void simple(ToServer t);

    Decoder decoder_;
    std::unique_ptr<sim::Match> match_; // what is shown
    std::unique_ptr<sim::World> now_;   // our forecast, before smoothing
    sim::Match::Standing standing_;
    std::array<sim::Seat, sim::kMaxShips> seats_{};
    sim::Inputs others_{};
    std::deque<std::pair<uint32_t, sim::Input>> sent_; // not yet in any snapshot
    std::vector<sim::Event> arrived_;
    uint32_t seq_ = 0;
    int pilot_ = -1;
    bool new_round_ = false;
    // A correction is not shown as a jump: the old error is kept as an offset that dies away.
    struct Offset { sim::Vec2 at; float angle = 0; };
    std::array<Offset, sim::kMaxShips> ship_off_{};
    std::unordered_map<int, Offset> rock_off_;
    int ping_wait_ = 0;
    uint32_t clock_ = 0;
    float round_trip_ = 0;
};

} // namespace net
