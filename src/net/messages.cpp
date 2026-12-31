// SPDX-License-Identifier: MIT
#include "messages.hpp"

namespace net {
using namespace sim;

void RoomConfig::write(Writer& w) const {
    w.u8(unsigned(teams) | unsigned(friendly_fire) << 1 | unsigned(rule) << 2 | unsigned(walls) << 3);
    w.u8(unsigned(centre));
    w.u8(unsigned(comets));
    w.u8(unsigned(bots));
    w.u8(unsigned(skill));
    w.text(password);
}

void RoomConfig::read(Reader& r) {
    const unsigned flags = r.u8();
    teams = flags & 1;
    friendly_fire = flags & 2;
    rule = flags & 4 ? Rule::Timed : Rule::Rounds;
    walls = flags & 8;
    centre = Centre(std::min(r.u8(), unsigned(kCentreChoices - 1)));
    comets = int(std::min(r.u8(), 3u));
    bots = int(std::min(r.u8(), unsigned(kMaxShips - 1)));
    skill = Skill(std::min(r.u8(), 2u));
    password = r.text(kPasswordBytes);
}

MatchConfig RoomConfig::match(uint64_t seed) const {
    MatchConfig m;
    m.world.seed = seed;
    m.world.centre = centre;
    m.world.walls = walls;
    m.world.comets = comets;
    m.world.friendly_fire = friendly_fire;
    m.teams = teams;
    m.rule = rule;
    return m;
}

void RoomState::write(Writer& w) const {
    w.text(code);
    config.write(w);
    w.u8(unsigned(locked) | unsigned(playing) << 1);
    w.u8(unsigned(you));
    w.u8(unsigned(members.size()));
    for (const Member& m : members) {
        w.text(m.name);
        w.u8(unsigned(m.slot) | unsigned(m.team) << 3 | unsigned(m.ready) << 5 | unsigned(m.here) << 6 | unsigned(m.host) << 7);
    }
}

void RoomState::read(Reader& r) {
    code = r.text(kCodeLength);
    config.read(r);
    const unsigned flags = r.u8();
    locked = flags & 1;
    playing = flags & 2;
    you = int(r.u8());
    members.clear();
    const unsigned n = r.u8();
    if (n > unsigned(kMaxShips) || you >= int(std::max(n, 1u))) { r.fail(); return; }
    for (unsigned i = 0; i < n && r.ok(); ++i) {
        Member m;
        m.name = r.text(64);
        const unsigned f = r.u8();
        m.slot = int(f & 7);
        m.team = int(f >> 3 & 3);
        m.ready = f >> 5 & 1;
        m.here = f >> 6 & 1;
        m.host = f >> 7 & 1;
        members.push_back(m);
    }
}

void write_input(Writer& w, uint32_t seq, const Input& in) {
    w.u8(unsigned(ToServer::Input));
    w.u32(seq);
    w.sunit(in.turn);
    w.unit(in.thrust);
    w.unit(in.reverse);
    w.u8(unsigned(in.fire) << 1 | unsigned(in.missile) << 2 | unsigned(in.mine) << 3 | unsigned(in.flare) << 4 | unsigned(in.boost) << 5 | unsigned(in.special) << 6);
}

Input read_input(Reader& r) {
    Input in;
    in.turn = r.sunit();
    in.thrust = r.unit();
    in.reverse = r.unit();
    const unsigned f = r.u8();
    in.fire = f & 2;
    in.missile = f & 4;
    in.mine = f & 8;
    in.flare = f & 16;
    in.boost = f & 32;
    in.special = f & 64;
    return in;
}

Input as_sent(const Input& in) {
    Writer w;
    write_input(w, 0, in);
    Reader r(std::string_view(w.out).substr(5));
    return read_input(r);
}

std::string tidy(std::string_view s, size_t chars) {
    std::string out;
    size_t n = 0;
    bool gap = true; // no spaces in front, none doubled
    for (size_t i = 0; i < s.size() && n < chars;) {
        const auto a = static_cast<unsigned char>(s[i]);
        if (a >= 0x20 && a < 0x7f) {
            ++i;
            if (a == ' ' && gap) continue;
            gap = a == ' ';
            out += char(a);
            ++n;
        } else if ((a == 0xc2 || a == 0xc3) && i + 1 < s.size() && (static_cast<unsigned char>(s[i + 1]) & 0xc0) == 0x80) {
            const auto b = static_cast<unsigned char>(s[i + 1]);
            i += 2;
            if (a == 0xc2 && b < 0xa1) continue; // control characters and the hard space
            out += char(a);
            out += char(b);
            gap = false;
            ++n;
        } else {
            ++i;
        }
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

} // namespace net
