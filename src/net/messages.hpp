// SPDX-License-Identifier: MIT
#pragma once
#include "sim/match.hpp"
#include "wire.hpp"

namespace net {

constexpr unsigned kVersion = 4; // raise whenever anything on the wire changes meaning
constexpr size_t kNameChars = 14, kChatBytes = 160, kPasswordBytes = 24, kCodeLength = 5;

enum class ToServer : uint8_t { Hello = 1, Create, Join, Leave, Config, Ready, Seat, Chat, Start, Input, Ping };
enum class ToClient : uint8_t { Welcome = 1, Rooms, Room, Left, Error, Chat, Snapshot, Pong };

struct RoomConfig {
    bool teams = false, friendly_fire = false, walls = false;
    sim::Rule rule = sim::Rule::Rounds;
    sim::Centre centre = sim::Centre::Random;
    int comets = 2, bots = 0;
    sim::Skill skill = sim::Skill::Normal;
    std::string password; // sent to the server and back to the host only

    void write(Writer& w) const;
    void read(Reader& r); // keeps every value within its range
    sim::MatchConfig match(uint64_t seed) const;
};

struct RoomLine { // an entry in the list of rooms
    std::string code, host;
    int players = 0;
    bool playing = false, locked = false, teams = false;
    sim::Centre centre = sim::Centre::Random;
};

struct RoomState {
    struct Member { std::string name; int slot = 0; bool ready = false, here = true, host = false; int team = 0; };
    std::string code;
    RoomConfig config;
    bool locked = false, playing = false;
    int you = 0; // index into members
    std::vector<Member> members;

    void write(Writer& w) const;
    void read(Reader& r);
};

void write_input(Writer& w, uint32_t seq, const sim::Input& in);
sim::Input read_input(Reader& r);
sim::Input as_sent(const sim::Input& in); // what the other side will make of it

// Printable Latin letters only, trimmed, at most `chars` long; so names and chat always display.
std::string tidy(std::string_view s, size_t chars);

} // namespace net
