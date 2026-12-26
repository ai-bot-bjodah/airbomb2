// SPDX-License-Identifier: MIT
// Rooms, players and running matches. Knows nothing about sockets or real time: whoever owns it
// delivers messages, and calls tick() 60 times a second.
#pragma once
#include "net/snapshot.hpp"
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <utility>

namespace server {

class Hub {
public:
    struct Line { // a connection
        std::function<void(std::string)> send;
        std::function<size_t()> waiting;       // bytes not yet on their way
        std::function<void(std::string)> drop; // hang up, with the reason for the log
    };
    explicit Hub(uint64_t seed) : rng_(seed) {}

    int connect(Line line);
    void receive(int id, std::string_view message);
    void disconnect(int id);
    void tick();

    struct Load { size_t peers = 0, rooms = 0, matches = 0; };
    Load load() const;

    static constexpr size_t kMaxRooms = 100;
    static constexpr double kSeatHeld = 60, kLobbyHeld = 15; // seconds a lost player's place is kept

private:
    struct Room;
    struct Peer {
        int id = 0;
        Line line;
        std::string name, token;
        std::shared_ptr<Room> room;
        double allowance = 0, joined = 0; // messages it may still send; when it connected
        int bad_guesses = 0;
        bool closed = false;
    };
    struct Member {
        std::string name, token;
        int slot = 0, team = 0;
        bool ready = false;
        Peer* peer = nullptr; // null while the connection is lost
        double lost_at = 0;
        // match
        std::deque<std::pair<uint32_t, sim::Input>> inputs;
        sim::Input last;
        uint32_t ack = 0;
        size_t least = 99; // shortest queue of the last second
        int starved = 0;   // ticks without anything new
        bool filling = true; // waiting for a small reserve of inputs, against jitter
        net::Encoder encoder;
        std::vector<sim::Event> events;
    };
    struct Room {
        std::string code;
        net::RoomConfig config;
        std::vector<std::unique_ptr<Member>> members; // the first is the host
        std::unique_ptr<sim::Match> match;
        double done_since = -1;
        bool changed = true;
    };

    void greet(Peer& p, net::Reader& r);
    void enter(Peer& p, const std::shared_ptr<Room>& room);
    void leave(Peer& p);
    void remove(const std::shared_ptr<Room>& room, size_t member);
    void start(Peer& p, Room& room);
    void run(Room& room);
    void announce(Room& room); // state to everyone in it
    void send_rooms(Peer& p);
    void complain(Peer& p, const std::string& text, bool fatal = false, bool version = false);
    void chat(Room& room, const std::string& who, const std::string& text);
    void clean_config(Room& room);
    int free_slot(const Room& room) const;
    void balance_teams(Room& room, Member& m);
    Member* member(Peer& p);
    std::string secret(int letters, const char* alphabet, int size);
    double now() const { return double(ticks_) / 60; }

    sim::Rng rng_;
    std::map<int, std::unique_ptr<Peer>> peers_;
    std::map<std::string, std::shared_ptr<Room>> rooms_;
    int next_peer_ = 1;
    uint64_t ticks_ = 0;
    bool rooms_changed_ = false;
};

} // namespace server
