// SPDX-License-Identifier: MIT
#include "hub.hpp"
#include <random>

namespace server {
using namespace net;
using namespace sim;

namespace {
constexpr double kPerSecond = 90, kBurst = 240; // messages a client may send
constexpr size_t kSkipAbove = 48 * 1024, kDropAbove = 1024 * 1024; // bytes waiting for a slow client
constexpr const char* kCodeLetters = "ABCDEFGHJKLMNPQRSTUVWXYZ"; // no I or O, which look like digits
constexpr const char* kHex = "0123456789abcdef";
}

std::string Hub::secret(int letters, const char* alphabet, int size) {
    // Tokens and codes must not be guessable from earlier ones, so not from the game's generator.
    static std::random_device source;
    std::string s;
    std::uniform_int_distribution<int> pick(0, size - 1);
    for (int i = 0; i < letters; ++i) s += alphabet[pick(source)];
    return s;
}

int Hub::connect(Line line) {
    const int id = next_peer_++;
    auto p = std::make_unique<Peer>();
    p->id = id;
    p->line = std::move(line);
    p->allowance = kBurst;
    p->joined = now();
    peers_[id] = std::move(p);
    return id;
}

Hub::Member* Hub::member(Peer& p) {
    if (p.room)
        for (auto& m : p.room->members) if (m->peer == &p) return m.get();
    return nullptr;
}

void Hub::complain(Peer& p, const std::string& text, bool fatal, bool version) {
    Writer w;
    w.u8(unsigned(ToClient::Error));
    w.u8(version ? 1 : fatal ? 2 : 0);
    w.text(text);
    p.line.send(std::move(w.out));
    if (fatal && !p.closed) { p.closed = true; p.line.drop(text); }
}

void Hub::chat(Room& room, const std::string& who, const std::string& text) {
    Writer w;
    w.u8(unsigned(ToClient::Chat));
    w.text(who);
    w.text(text);
    for (auto& m : room.members) if (m->peer) m->peer->line.send(w.out);
}

int Hub::free_slot(const Room& room) const {
    for (int s = 0; s < kMaxShips; ++s) {
        bool taken = false;
        for (auto& m : room.members) taken |= m->slot == s;
        if (!taken) return s;
    }
    return -1;
}

void Hub::balance_teams(Room& room, Member& m) {
    int count[2] = {};
    for (auto& o : room.members) if (o.get() != &m) ++count[o->team & 1];
    m.team = count[1] < count[0];
}

void Hub::clean_config(Room& room) {
    room.config.bots = std::clamp(room.config.bots, 0, kMaxShips - int(room.members.size()));
    room.config.password = tidy(room.config.password, kPasswordBytes / 2);
}

void Hub::greet(Peer& p, Reader& r) {
    if (r.u16() != kVersion) {
        complain(p, "The server runs another version of the game. Reload the page, or update.", true, true);
        return;
    }
    std::string name = tidy(r.text(64), kNameChars);
    const std::string token = r.text(64);
    if (!r.done()) { complain(p, "Garbled greeting.", true); return; }
    p.name = name.empty() ? "PILOT" : name;

    // Someone coming back after a lost connection takes up their old place.
    std::shared_ptr<Room> old;
    Member* place = nullptr;
    if (token.size() == 32)
        for (auto& [code, room] : rooms_)
            for (auto& m : room->members) if (m->token == token) { old = room; place = m.get(); }
    if (place) {
        if (Peer* ghost = place->peer) { // the old line may not have noticed yet
            ghost->room.reset();
            place->peer = nullptr;
            complain(*ghost, "You connected from somewhere else.", true);
        }
        p.token = token;
        p.name = place->name;
    } else {
        p.token = secret(32, kHex, 16);
    }
    Writer w;
    w.u8(unsigned(ToClient::Welcome));
    w.text(p.token);
    w.text(p.name);
    p.line.send(std::move(w.out));
    if (place) {
        place->peer = &p;
        place->encoder.forget();
        place->inputs.clear();
        place->filling = true;
        place->ack = 0;
        p.room = old;
        if (old->match && old->match->seats()[size_t(place->slot)].used) old->match->set_bot(place->slot, false);
        old->changed = true;
        chat(*old, "", p.name + " is back");
    } else {
        send_rooms(p);
    }
}

void Hub::enter(Peer& p, const std::shared_ptr<Room>& room) {
    auto m = std::make_unique<Member>();
    m->name = p.name;
    for (int n = 2;; ++n) { // two players must not look the same
        bool taken = false;
        for (auto& o : room->members) taken |= o->name == m->name;
        if (!taken) break;
        m->name = p.name + " " + std::to_string(n);
    }
    m->token = p.token;
    m->peer = &p;
    m->slot = free_slot(*room);
    balance_teams(*room, *m);
    if (room->match) { // take over from a bot, or else watch until the next match
        for (int s = 0; s < kMaxShips; ++s) {
            const Seat& seat = room->match->seats()[size_t(s)];
            bool reserved = false;
            for (auto& o : room->members) reserved |= o->slot == s;
            if (!seat.used || !seat.bot || reserved) continue;
            m->slot = s;
            m->team = room->config.teams ? seat.team & 1 : m->team;
            room->match->seat(s, m->name, false, Skill::Normal, seat.team);
            break;
        }
    }
    room->members.push_back(std::move(m));
    p.room = room;
    clean_config(*room);
    room->changed = rooms_changed_ = true;
    chat(*room, "", room->members.back()->name + " joined");
}

void Hub::remove(const std::shared_ptr<Room>& room, size_t i) {
    Member& m = *room->members[i];
    if (room->match && room->match->seats()[size_t(m.slot)].used) room->match->set_bot(m.slot, true, room->config.skill);
    if (m.peer) m.peer->room.reset();
    const std::string name = m.name;
    room->members.erase(room->members.begin() + long(i));
    room->changed = rooms_changed_ = true;
    if (room->members.empty()) { rooms_.erase(room->code); return; }
    // Whoever is first is the host; that should be somebody who is here.
    for (size_t k = 0; k < room->members.size(); ++k)
        if (room->members[k]->peer) { std::rotate(room->members.begin(), room->members.begin() + long(k), room->members.begin() + long(k) + 1); break; }
    chat(*room, "", name + " left");
}

void Hub::leave(Peer& p) {
    const auto room = p.room;
    if (!room) return;
    for (size_t i = 0; i < room->members.size(); ++i)
        if (room->members[i]->peer == &p) { remove(room, i); break; }
    p.room.reset();
    p.token = secret(32, kHex, 16); // the old one must not lead back in
    Writer w;
    w.u8(unsigned(ToClient::Welcome));
    w.text(p.token);
    w.text(p.name);
    p.line.send(std::move(w.out));
    Writer l;
    l.u8(unsigned(ToClient::Left));
    p.line.send(std::move(l.out));
    send_rooms(p);
}

void Hub::disconnect(int id) {
    const auto it = peers_.find(id);
    if (it == peers_.end()) return;
    Peer& p = *it->second;
    if (Member* m = member(p)) {
        Room& room = *p.room;
        m->peer = nullptr;
        m->lost_at = now();
        m->ready = false;
        m->last = {};
        m->events.clear();
        if (room.match && room.match->seats()[size_t(m->slot)].used) room.match->set_bot(m->slot, true, room.config.skill);
        room.changed = rooms_changed_ = true;
        chat(room, "", m->name + " lost the connection");
        for (size_t k = 0; k < room.members.size(); ++k) // hand the room to somebody present
            if (room.members[k]->peer) { std::rotate(room.members.begin(), room.members.begin() + long(k), room.members.begin() + long(k) + 1); break; }
    }
    peers_.erase(it);
}

void Hub::send_rooms(Peer& p) {
    Writer w;
    w.u8(unsigned(ToClient::Rooms));
    w.var(uint32_t(rooms_.size()));
    for (auto& [code, room] : rooms_) {
        w.text(code);
        w.text(room->members.front()->name);
        w.u8(unsigned(room->members.size()));
        w.u8(unsigned(room->match != nullptr) | unsigned(!room->config.password.empty()) << 1 | unsigned(room->config.teams) << 2 | unsigned(room->config.centre) << 3);
    }
    p.line.send(std::move(w.out));
}

void Hub::announce(Room& room) {
    room.changed = false;
    RoomState s;
    s.code = room.code;
    s.locked = !room.config.password.empty();
    s.playing = room.match != nullptr;
    for (size_t i = 0; i < room.members.size(); ++i) {
        const Member& m = *room.members[i];
        s.members.push_back({m.name, m.slot, m.ready, m.peer != nullptr, i == 0, m.team});
    }
    for (size_t i = 0; i < room.members.size(); ++i) {
        Member& m = *room.members[i];
        if (!m.peer) continue;
        s.you = int(i);
        s.config = room.config;
        if (i > 0) s.config.password.clear();
        Writer w;
        w.u8(unsigned(ToClient::Room));
        s.write(w);
        unsigned seats = 0;
        if (room.match) for (auto& seat : room.match->seats()) seats += seat.used;
        w.var(seats);
        if (room.match)
            for (int k = 0; k < kMaxShips; ++k) {
                const Seat& seat = room.match->seats()[size_t(k)];
                if (!seat.used) continue;
                w.u8(unsigned(k) | unsigned(seat.bot) << 3 | unsigned(seat.team) << 4);
                w.text(seat.name);
            }
        m.peer->line.send(std::move(w.out));
    }
}

void Hub::start(Peer& p, Room& room) {
    if (room.match) return;
    if (room.members.front()->peer != &p) { complain(p, "Only the host can start."); return; }
    std::string missing;
    for (size_t i = 1; i < room.members.size(); ++i)
        if (room.members[i]->peer && !room.members[i]->ready) missing += (missing.empty() ? "" : ", ") + room.members[i]->name;
    if (!missing.empty()) { complain(p, "Not ready yet: " + missing); return; }
    clean_config(room);
    room.match = std::make_unique<Match>(room.config.match(uint64_t(std::random_device{}()) << 16 | (ticks_ & 65535)));
    int side[2] = {}, bot = 0;
    for (auto& m : room.members) {
        room.match->seat(m->slot, m->name, m->peer == nullptr, room.config.skill, m->team);
        ++side[m->team & 1];
        m->inputs.clear();
        m->events.clear();
        m->last = {};
        m->ack = 0;
        m->filling = true;
        m->encoder.forget();
    }
    for (int s = 0; s < kMaxShips && bot < room.config.bots; ++s) {
        if (room.match->seats()[size_t(s)].used) continue;
        const int team = side[1] < side[0];
        ++side[team];
        room.match->seat(s, "BOT " + std::to_string(++bot), true, room.config.skill, team);
    }
    room.match->start();
    room.done_since = -1;
    room.changed = rooms_changed_ = true;
}

void Hub::run(Room& room) {
    Match& match = *room.match;
    Inputs in{};
    for (auto& m : room.members) {
        if (!m->peer) continue;
        if (m->filling && m->inputs.size() < 2) { if (++m->starved > 30) m->last = {}; in[size_t(m->slot)] = m->last; continue; }
        m->filling = false;
        if (m->inputs.empty()) {
            m->filling = true;
            if (++m->starved > 30) m->last = {}; // a sleeping browser tab must not keep the trigger pressed
            in[size_t(m->slot)] = m->last;
            continue;
        }
        m->starved = 0;
        auto take = [&] {
            m->ack = m->inputs.front().first;
            const Input next = m->inputs.front().second;
            m->inputs.pop_front();
            return next;
        };
        Input now_in = take();
        m->least = std::min(m->least, m->inputs.size());
        const bool standing = ticks_ % 60 == 0 && std::exchange(m->least, size_t(99)) > 2; // a queue that never empties only delays
        if (!m->inputs.empty() && (standing || m->inputs.size() > 7)) { // work off two, losing no key press
            const Input more = take();
            now_in = {more.turn, more.thrust, more.reverse, now_in.fire || more.fire, more.missile, now_in.mine || more.mine, now_in.flare || more.flare, now_in.boost || more.boost, now_in.special || more.special};
        }
        m->last = now_in;
        in[size_t(m->slot)] = now_in;
    }
    const int round = match.round();
    match.step(in);
    if (match.round() != round) for (auto& m : room.members) m->events.clear();
    for (auto& m : room.members) {
        if (!m->peer) continue;
        if (m->events.size() < 600) m->events.insert(m->events.end(), match.world().events.begin(), match.world().events.end());
        if (ticks_ % 2) continue;
        const size_t waiting = m->peer->line.waiting();
        if (waiting > kDropAbove) { complain(*m->peer, "Your connection is too slow.", true); continue; }
        if (waiting > kSkipAbove) continue;
        const bool flies = match.seats()[size_t(m->slot)].used && !match.seats()[size_t(m->slot)].bot;
        m->peer->line.send(m->encoder.encode(match, flies ? m->slot : -1, m->ack, m->events));
    }
    if (match.phase() == Phase::Done && room.done_since < 0) room.done_since = now();
    if (room.done_since >= 0 && now() - room.done_since > 7) { // back to the room, for another one
        room.match.reset();
        for (auto& m : room.members) m->ready = false;
        room.changed = rooms_changed_ = true;
    }
}

void Hub::receive(int id, std::string_view message) {
    const auto it = peers_.find(id);
    if (it == peers_.end() || it->second->closed) return;
    Peer& p = *it->second;
    if (--p.allowance < 0) { complain(p, "Too many messages.", true); return; }
    Reader r(message);
    const auto type = ToServer(r.u8());
    if (p.token.empty()) {
        if (type == ToServer::Hello) greet(p, r);
        else complain(p, "Say hello first.", true);
        return;
    }
    Member* m = member(p);
    Room* room = p.room.get();
    switch (type) {
    case ToServer::Input: {
        const uint32_t seq = r.u32();
        const Input in = read_input(r);
        if (!r.done() || !m || !room->match) break; // may cross with the end of a match
        if (!m->inputs.empty() && int32_t(seq - m->inputs.back().first) <= 0) break;
        if (m->inputs.size() < 60) m->inputs.emplace_back(seq, in);
        break;
    }
    case ToServer::Ping: {
        const uint32_t stamp = r.u32();
        Writer w;
        w.u8(unsigned(ToClient::Pong));
        w.u32(stamp);
        p.line.send(std::move(w.out));
        break;
    }
    case ToServer::Create: {
        if (room) break;
        if (rooms_.size() >= kMaxRooms) { complain(p, "The server is full. Join a room instead."); break; }
        auto fresh = std::make_shared<Room>();
        do fresh->code = secret(int(kCodeLength), kCodeLetters, 24); while (rooms_.count(fresh->code));
        rooms_[fresh->code] = fresh;
        enter(p, fresh);
        break;
    }
    case ToServer::Join: {
        std::string code = r.text(kCodeLength);
        const std::string password = r.text(kPasswordBytes);
        if (!r.done() || room) break;
        for (char& c : code) if (c >= 'a' && c <= 'z') c = char(c - 32);
        const auto found = rooms_.find(code);
        if (found == rooms_.end()) { complain(p, "There is no room " + tidy(code, kCodeLength) + "."); break; }
        Room& target = *found->second;
        if (!target.config.password.empty() && target.config.password != password) {
            if (++p.bad_guesses > 8) complain(p, "Too many wrong passwords.", true);
            else complain(p, password.empty() ? "This room needs a password." : "Wrong password.");
            break;
        }
        if (target.members.size() >= size_t(kMaxShips)) { complain(p, "That room is full."); break; }
        enter(p, found->second);
        break;
    }
    case ToServer::Leave: leave(p); break;
    case ToServer::Config: {
        RoomConfig c;
        c.read(r);
        if (!r.done() || !m || room->match || room->members.front().get() != m) break;
        room->config = c;
        clean_config(*room);
        room->changed = rooms_changed_ = true;
        break;
    }
    case ToServer::Ready:
        if (m && !room->match) { m->ready = r.u8() & 1; room->changed = true; }
        break;
    case ToServer::Seat: { // free for all: a slot, which is also a colour; teams: a side
        const int want = int(r.u8());
        if (!m || room->match) break;
        if (room->config.teams) m->team = want & 1;
        else if (want < kMaxShips) {
            bool taken = false;
            for (auto& o : room->members) taken |= o->slot == want;
            if (!taken) m->slot = want;
        }
        room->changed = true;
        break;
    }
    case ToServer::Chat: {
        const std::string text = tidy(r.text(kChatBytes), 80);
        p.allowance -= 12; // talk is not as cheap as steering
        if (m && !text.empty()) chat(*room, m->name, text);
        break;
    }
    case ToServer::Start: if (m) start(p, *room); break;
    default: complain(p, "Garbled message.", true); return;
    }
    if (!r.ok()) complain(p, "Garbled message.", true);
}

void Hub::tick() {
    ++ticks_;
    for (auto it = rooms_.begin(); it != rooms_.end();) {
        const auto room = (it++)->second; // may be erased below
        if (room->changed) announce(*room); // before any snapshot that relies on it
        if (room->match) run(*room);
        for (size_t i = room->members.size(); i-- > 0;) {
            const Member& m = *room->members[i];
            if (!m.peer && now() - m.lost_at > (room->match ? kSeatHeld : kLobbyHeld)) remove(room, i);
        }
    }
    const bool tell = rooms_changed_ && ticks_ % 30 == 0;
    if (tell) rooms_changed_ = false;
    for (auto& [id, p] : peers_) {
        p->allowance = std::min(kBurst, p->allowance + kPerSecond / 60);
        if (p->token.empty() && !p->closed && now() - p->joined > 10) complain(*p, "No greeting.", true);
        else if (tell && !p->token.empty() && !p->room) send_rooms(*p);
    }
}

Hub::Load Hub::load() const {
    Load l{peers_.size(), rooms_.size(), 0};
    for (auto& [code, room] : rooms_) l.matches += room->match != nullptr;
    return l;
}

} // namespace server
