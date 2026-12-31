// SPDX-License-Identifier: MIT
#include "remote.hpp"

namespace net {
using namespace sim;

void Remote::simple(ToServer t) {
    Writer w;
    w.u8(unsigned(t));
    send(std::move(w.out));
}

void Remote::hello(const std::string& wanted, const std::string& old_token) {
    where = Where::Connecting;
    Writer w;
    w.u8(unsigned(ToServer::Hello));
    w.u16(kVersion);
    w.text(wanted);
    w.text(old_token);
    send(std::move(w.out));
}

void Remote::create() { simple(ToServer::Create); }
void Remote::leave() { simple(ToServer::Leave); }
void Remote::start() { simple(ToServer::Start); }

void Remote::join(const std::string& code, const std::string& password) {
    Writer w;
    w.u8(unsigned(ToServer::Join));
    w.text(code);
    w.text(password);
    send(std::move(w.out));
}

void Remote::configure(const RoomConfig& c) {
    Writer w;
    w.u8(unsigned(ToServer::Config));
    c.write(w);
    send(std::move(w.out));
}

void Remote::ready(bool on) {
    Writer w;
    w.u8(unsigned(ToServer::Ready));
    w.u8(on);
    send(std::move(w.out));
}

void Remote::take_seat(int slot) {
    Writer w;
    w.u8(unsigned(ToServer::Seat));
    w.u8(unsigned(slot));
    send(std::move(w.out));
}

void Remote::say(const std::string& text) {
    Writer w;
    w.u8(unsigned(ToServer::Chat));
    w.text(std::string_view(text).substr(0, kChatBytes));
    send(std::move(w.out));
}

bool Remote::receive(std::string_view message) {
    Reader r(message);
    switch (ToClient(r.u8())) {
    case ToClient::Welcome:
        token = r.text(64);
        name = r.text(64);
        where = Where::Lobby;
        return r.done();
    case ToClient::Rooms: {
        rooms.clear();
        const int n = r.count(200);
        for (int i = 0; i < n && r.ok(); ++i) {
            RoomLine l;
            l.code = r.text(kCodeLength);
            l.host = r.text(64);
            l.players = int(r.u8());
            const unsigned f = r.u8();
            l.playing = f & 1;
            l.locked = f & 2;
            l.teams = f & 4;
            l.centre = Centre(std::min(f >> 3, unsigned(kCentreChoices - 1)));
            rooms.push_back(l);
        }
        return r.done();
    }
    case ToClient::Room: {
        RoomState s;
        s.read(r);
        for (Seat& seat : seats_) seat = {};
        const int n = r.count(kMaxShips); // who flies in the running match, bots included
        for (int i = 0; i < n && r.ok(); ++i) {
            const unsigned f = r.u8();
            Seat& seat = seats_[f & 7];
            seat.used = true;
            seat.bot = f >> 3 & 1;
            seat.team = int(f >> 4 & 7);
            seat.name = r.text(64);
        }
        if (!r.done()) return false;
        if (where != Where::Room || s.code != room.code) { chat.clear(); notice.clear(); }
        room = std::move(s);
        where = Where::Room;
        if (!room.playing && match_) { match_.reset(); now_.reset(); decoder_.forget(); }
        return true;
    }
    case ToClient::Left:
        where = Where::Lobby;
        match_.reset();
        now_.reset();
        decoder_.forget();
        return r.done();
    case ToClient::Error:
        { const unsigned kind = r.u8(); outdated = kind == 1; final = kind != 0; }
        notice = r.text(200);
        return r.done();
    case ToClient::Chat: {
        Line l;
        l.who = r.text(64);
        l.text = r.text(kChatBytes);
        l.at = clock_;
        chat.push_back(l);
        if (chat.size() > 50) chat.pop_front();
        return r.done();
    }
    case ToClient::Pong: {
        const float took = float(clock_ - r.u32()) * tune::kDt;
        if (took >= 0 && took < 60) round_trip_ = round_trip_ > 0 ? 0.8f * round_trip_ + 0.2f * took : took;
        return r.done();
    }
    case ToClient::Snapshot: {
        Snapshot s;
        if (!decoder_.decode(r, seats_, s)) return false;
        ++quality.snapshots;
        quality.bytes += long(message.size());
        if (where == Where::Room) apply(std::move(s));
        return true;
    }
    }
    return false;
}

void Remote::apply(Snapshot&& s) {
    if (!now_ && !s.fresh) return; // joined in the middle of something; the next round starts clean
    const bool restart = s.fresh || !now_;
    if (restart) {
        MatchConfig cfg = room.config.match(1);
        cfg.world.centre = s.centre;
        cfg.world.walls = s.walls;
        match_ = std::make_unique<Match>(cfg);
        now_ = std::make_unique<World>(cfg.world);
        ship_off_ = {};
        rock_off_.clear();
        arrived_.clear();
        new_round_ = true;
    }
    pilot_ = s.pilot;
    standing_ = s.standing;
    others_ = s.inputs;
    for (Event& e : s.events) if (!World::foreseen(e, pilot_) && arrived_.size() < 500) arrived_.push_back(e);

    // Start from what the server knows and repeat our own inputs it had not seen yet.
    const World before = *now_;
    World& w = *now_;
    w.forecast(pilot_);
    w.seeds = std::move(s.seeds);
    w.set_ticks(s.tick); // also puts the stars and black holes in place
    w.ships = s.ships;
    w.bullets = std::move(s.bullets);
    w.missiles = std::move(s.missiles);
    w.mines = std::move(s.mines);
    w.flares = std::move(s.flares);
    w.packs = std::move(s.packs);
    w.comets = std::move(s.comets);
    w.debris = std::move(s.new_debris);
    while (!sent_.empty() && int32_t(sent_.front().first - s.ack) <= 0) sent_.pop_front();
    if (standing_.phase != Phase::Intro)
        for (auto& [seq, in] : sent_) {
            Inputs all = others_;
            if (pilot_ >= 0) all[size_t(pilot_)] = in;
            w.step(all);
        }
    // Debris flies on undisturbed; the server only tells us about new and vanished pieces.
    for (const Debris& d : before.debris)
        if (!restart && std::find(s.gone_debris.begin(), s.gone_debris.end(), d.id) == s.gone_debris.end()) w.debris.push_back(d);
    if (restart) return;

    auto absorb = [&](Offset& o, Vec2 was, float was_angle, Vec2 is, float is_angle, bool own) {
        const Vec2 jump = delta(is, was);
        if (own) { quality.corrected += double(len(jump)); quality.worst = std::max(quality.worst, double(len(jump))); }
        o.at += jump;
        o.angle = wrap_angle(o.angle + was_angle - is_angle);
        if (len(o.at) > 70) o = {}; // too far to glide: it really was moved
    };
    for (int i = 0; i < kMaxShips; ++i) {
        const Ship &a = before.ships[size_t(i)], &b = w.ships[size_t(i)];
        if (a.alive && b.alive) absorb(ship_off_[size_t(i)], a.pos, a.angle, b.pos, b.angle, i == pilot_);
        else ship_off_[size_t(i)] = {};
    }
    std::unordered_map<int, Offset> kept;
    for (const Comet& c : w.comets)
        for (const Comet& o : before.comets) {
            if (o.id != c.id) continue;
            Offset off = rock_off_[c.id];
            absorb(off, o.pos, o.angle, c.pos, c.angle, false);
            kept[c.id] = off;
            break;
        }
    rock_off_ = std::move(kept);
}

void Remote::tick(const Input& wanted) {
    ++clock_;
    if (--ping_wait_ <= 0 && where != Where::Connecting) {
        ping_wait_ = 60;
        Writer w;
        w.u8(unsigned(ToServer::Ping));
        w.u32(clock_);
        send(std::move(w.out));
    }
    if (!match_) return;
    const Input mine = as_sent(wanted);
    if (pilot_ >= 0) {
        Writer w;
        write_input(w, ++seq_, mine);
        send(std::move(w.out));
        sent_.emplace_back(seq_, mine);
        if (sent_.size() > 90) sent_.pop_front(); // the line is dead; do not run ever further ahead
    }
    standing_.phase_time += tune::kDt;
    if (standing_.phase != Phase::Intro && (pilot_ < 0 || sent_.size() < 90)) {
        Inputs all = others_;
        if (pilot_ >= 0) all[size_t(pilot_)] = mine;
        now_->step(all);
    } else {
        now_->events.clear();
    }
    const float fade = 0.88f;
    for (Offset& o : ship_off_) { o.at *= fade; o.angle *= fade; }
    for (auto& [id, o] : rock_off_) { o.at *= fade; o.angle *= fade; }
    present();
}

void Remote::present() {
    World& shown = match_->world();
    shown = *now_;
    for (int i = 0; i < kMaxShips; ++i) {
        Ship& s = shown.ships[size_t(i)];
        s.pos = shown.inside(s.pos + ship_off_[size_t(i)].at);
        s.angle = wrap_angle(s.angle + ship_off_[size_t(i)].angle);
    }
    for (Comet& c : shown.comets)
        if (auto it = rock_off_.find(c.id); it != rock_off_.end()) { c.pos = shown.inside(c.pos + it->second.at); c.angle = wrap_angle(c.angle + it->second.angle); }
    shown.events.insert(shown.events.end(), arrived_.begin(), arrived_.end());
    arrived_.clear();
    match_->mirror(standing_, seats_);
}

} // namespace net
