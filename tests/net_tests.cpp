// SPDX-License-Identifier: MIT
// Server and clients in one process, joined by lines with delay, jitter and stalls.
#include "net/remote.hpp"
#include "server/hub.hpp"
#include <chrono>
#include <cstdio>

using namespace net;
using namespace sim;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { ++failures; std::printf("  FAILED %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

struct Wire { // like TCP: ordered; a late message holds up those behind it
    std::deque<std::pair<int, std::string>> queue;
    int last = 0;
    size_t bytes = 0;
    void push(int now, int delay, std::string m) {
        last = std::max(last, now + delay);
        bytes += m.size();
        queue.emplace_back(last, std::move(m));
    }
};

struct Net {
    server::Hub hub{5};
    Rng rng{9};
    int now = 0;
    struct Client {
        Remote remote;
        Wire up, down;
        int id = -1, delay = 0, jitter = 0; // in ticks, one way
        bool dropped = false;
        std::string why;
        Input keys;
        size_t received = 0;
    };
    std::vector<std::unique_ptr<Client>> clients;

    Client& add(const std::string& name, int delay = 0, int jitter = 0, const std::string& token = "") {
        clients.push_back(std::make_unique<Client>());
        Client* c = clients.back().get();
        c->delay = delay;
        c->jitter = jitter;
        auto late = [this, c] { return c->delay + (c->jitter ? rng.below(c->jitter + 1) : 0); };
        c->remote.send = [this, c, late](std::string m) { if (c->id >= 0) c->up.push(now, late(), std::move(m)); };
        c->id = hub.connect({[this, c, late](std::string m) { c->received += m.size(); c->down.push(now, late(), std::move(m)); }, [] { return size_t(0); }, [c](std::string why) { c->dropped = true; c->why = why; }});
        c->remote.hello(name, token);
        return *c;
    }
    void cut(Client& c) { hub.disconnect(c.id); c.id = -1; c.up.queue.clear(); }
    void run(int ticks, const std::function<void()>& each = {}) {
        for (int i = 0; i < ticks; ++i) {
            ++now;
            for (auto& c : clients) {
                while (c->id >= 0 && !c->up.queue.empty() && c->up.queue.front().first <= now) { auto m = std::move(c->up.queue.front().second); c->up.queue.pop_front(); hub.receive(c->id, m); }
            }
            hub.tick();
            for (auto& c : clients) {
                while (!c->down.queue.empty() && c->down.queue.front().first <= now) { auto m = std::move(c->down.queue.front().second); c->down.queue.pop_front(); if (c->id >= 0) CHECK(c->remote.receive(m)); }
                if (c->id >= 0) c->remote.tick(c->keys);
            }
            if (each) each();
        }
    }
};

static void lobby() {
    Net n;
    auto &a = n.add("  Björn\x01  "), &b = n.add("Anna"), &c = n.add("Anna");
    n.run(5);
    CHECK(a.remote.where == Remote::Where::Lobby && a.remote.name == "Björn" && a.remote.token.size() == 32);
    a.remote.create();
    n.run(40);
    CHECK(a.remote.where == Remote::Where::Room && a.remote.host());
    CHECK(b.remote.rooms.size() == 1 && b.remote.rooms[0].host == "Björn" && !b.remote.rooms[0].locked);
    RoomConfig cfg = a.remote.room.config;
    cfg.password = "hemlig";
    cfg.bots = 7;
    cfg.teams = true;
    a.remote.configure(cfg);
    n.run(3);
    const std::string code = a.remote.room.code;
    b.remote.join(code, "");
    n.run(3);
    CHECK(b.remote.where == Remote::Where::Lobby && !b.remote.notice.empty());
    b.remote.join(code, "hemlig");
    c.remote.join(code, "hemlig");
    n.run(3);
    CHECK(b.remote.where == Remote::Where::Room && c.remote.room.members.size() == 3);
    CHECK(b.remote.room.config.password.empty() && a.remote.room.config.password == "hemlig"); // only the host sees it
    CHECK(c.remote.room.members[1].name == "Anna" && c.remote.room.members[2].name == "Anna 2");
    CHECK(c.remote.room.config.bots == 5); // never more than eight ships
    CHECK(c.remote.room.members[0].team != c.remote.room.members[1].team);
    b.remote.configure({}); // not the host: ignored
    b.remote.say("hej \x1b[31m då");
    b.remote.start();
    n.run(3);
    CHECK(a.remote.room.config.teams && !a.remote.room.playing);
    CHECK(a.remote.chat.back().who == "Anna" && a.remote.chat.back().text == "hej [31m då");
    a.remote.start();
    n.run(3);
    CHECK(!a.remote.room.playing && a.remote.notice.find("Anna") != std::string::npos); // not everybody is ready
    a.remote.leave(); // the host goes, the next one takes over
    n.run(3);
    CHECK(b.remote.host() && b.remote.room.members.size() == 2 && a.remote.where == Remote::Where::Lobby);
    c.remote.ready(true);
    n.run(3);
    b.remote.start();
    n.run(200);
    CHECK(b.remote.playing() && c.remote.playing() && b.remote.match().phase() == Phase::Fight);
    int ships = 0;
    for (auto& s : b.remote.match().seats()) ships += s.used;
    CHECK(ships == 7);
    auto& d = n.add("Late");
    n.run(3);
    d.remote.join(code, "hemlig");
    n.run(10);
    CHECK(d.remote.pilot() >= 0 && d.remote.playing()); // took over a bot
    b.remote.leave();
    c.remote.leave();
    d.remote.leave();
    n.run(5);
    CHECK(n.hub.load().rooms == 0);
}

// Plays a match over lines of different quality and measures what the players see.
static void play(const char* what, int delay, int jitter, bool stalls, double most_off, bool walls = false) {
    Net n;
    auto &a = n.add("A", delay, jitter), &b = n.add("B", delay, jitter);
    n.run(60);
    a.remote.create();
    n.run(60);
    RoomConfig cfg = a.remote.room.config;
    cfg.bots = 6;
    cfg.rule = Rule::Timed;
    cfg.centre = Centre::Star;
    cfg.walls = walls;
    cfg.comets = 3;
    a.remote.configure(cfg);
    b.remote.join(a.remote.room.code, "");
    n.run(60);
    b.remote.ready(true);
    n.run(60);
    a.remote.start();
    n.run(60 + 2 * delay);
    Bot pa(Skill::Normal, 1), pb(Skill::Normal, 2);
    int shots = 0, seen = 0, alone = 0;
    a.remote.quality = b.remote.quality = {};
    a.received = 0;
    a.up.bytes = 0;
    const int seconds = 45;
    n.run(60 * seconds, [&] {
        for (auto* p : {&a, &b}) {
            const Match& m = p->remote.match();
            const int me = p->remote.pilot();
            if (me < 0) { ++alone; continue; }
            p->keys = (p == &a ? pa : pb).think(m.world(), me); // flown by what is on this player's screen
            for (auto& e : m.world().events) { shots += e.type == EventType::Shot && e.ship == me; seen += e.type == EventType::ModuleLost; }
        }
        if (stalls && n.now % 400 < 1) a.down.last = b.up.last = n.now + 18; // 0.3 s without a sound
    });
    CHECK(a.remote.match().world().config().walls == walls && b.remote.match().world().config().walls == walls);
    const auto &q = a.remote.quality, &p = b.remote.quality;
    const double off = (q.corrected + p.corrected) / double(q.snapshots + p.snapshots);
    std::printf("  %-28s own ship corrected by %.2f units on average, %.0f at worst; %.1f kB/s down, %.1f up; own shots seen %d; round trip %.0f ms\n", what, off,
                std::max(q.worst, p.worst), double(a.received) / 1000 / seconds, double(a.up.bytes) / 1000 / seconds, shots, 1000 * double(a.remote.round_trip()));
    CHECK(q.snapshots > 30 * seconds * 0.9);
    CHECK(off < most_off);
    CHECK(shots > 40 && seen > 5 && alone < 10);
    CHECK(double(a.received) / 1000 / seconds < 40);
    CHECK(!a.dropped && !b.dropped);
}

static void specials_online() {
    // What the server's world holds must arrive whole, for the pilot and for everybody else.
    MatchConfig cfg;
    cfg.world.centre = Centre::Star;
    Match m(cfg);
    m.add("a", false);
    m.add("b", false);
    m.start();
    while (m.phase() == Phase::Intro) m.step({});
    World& w = m.world();
    w.ships[0].special = Special::Lance;
    w.ships[0].charge = 0.5f;
    w.ships[0].special_held = true;
    w.ships[1].special = Special::Tamer;
    w.ships[1].grip = 77;
    w.ships[1].stun = 1.25f;
    w.seeds.push_back({5, 1, {200, 100}, {30, 0}, 1.9f});
    w.packs.push_back({6, PackKind::Emp, {0, 200}, {}, 9});
    Comet c = Comet::make(Rock::Meteor, {-300, 200}, {400, 0}, 25, 3);
    c.id = c.family = 77;
    c.age = 9;
    c.thrower = 1;
    c.thrown = 2;
    w.comets.push_back(c);
    std::vector<Event> none;
    for (int pilot : {0, 1}) {
        Encoder e;
        const std::string sent = e.encode(m, pilot, 1, none);
        Reader r(sent);
        r.u8();
        Snapshot s;
        Decoder d;
        CHECK(d.decode(r, m.seats(), s));
        CHECK(s.ships[0].special == Special::Lance && std::abs(s.ships[0].charge - 0.5f) < 0.01f && s.ships[0].special_held);
        CHECK(s.ships[1].special == Special::Tamer && s.ships[1].grip == 77 && std::abs(s.ships[1].stun - 1.25f) < 0.01f);
        CHECK(s.seeds.size() == 1 && s.seeds[0].owner == 1 && std::abs(s.seeds[0].age - 1.9f) < 0.01f);
        CHECK(s.packs.back().kind == PackKind::Emp && s.comets.back().thrower == 1 && std::abs(s.comets.back().thrown - 2) < 0.2f);
    }
    Input in;
    in.special = true;
    CHECK(as_sent(in).special && !as_sent({}).special);

    Net n; // and a press travels to the server and back
    auto& a = n.add("A", 3, 1);
    n.run(60);
    a.remote.create();
    n.run(30);
    RoomConfig room = a.remote.room.config;
    room.bots = 7;
    room.rule = Rule::Timed;
    room.comets = 3;
    a.remote.configure(room);
    n.run(20);
    a.remote.start();
    n.run(100);
    Bot pilot(Skill::Hard, 4);
    int seen[6] = {}, wells = 0;
    a.remote.quality = {};
    n.run(60 * 200, [&] {
        if (a.remote.pilot() < 0) return;
        const World& now = a.remote.match().world();
        a.keys = pilot.think(now, a.remote.pilot());
        for (auto& e : now.events) if (e.type >= EventType::SeedLaunch) ++seen[int(e.type) - int(EventType::SeedLaunch)];
        wells += now.config().centre == Centre::Empty && !now.bodies().empty();
    });
    std::printf("  seen from a client: %d seeds, %d opened, %d charges, %d beams, %d throws, %d EMPs; own ship corrected by %.2f units\n", seen[0], seen[1], seen[2], seen[3], seen[4], seen[5],
                a.remote.quality.corrected / double(a.remote.quality.snapshots));
    CHECK(seen[0] + seen[2] + seen[5] > 3);
    CHECK(a.remote.quality.corrected / double(a.remote.quality.snapshots) < 1.5);
}

static void good_and_bad_lines() {
    play("no delay", 0, 0, false, 0.6);
    play("100 ms, 20 ms jitter", 3, 1, false, 1.5);
    play("100 ms, jitter and stalls", 3, 1, true, 2.5);
    play("250 ms, 50 ms jitter", 7, 3, false, 4);
    play("100 ms, between walls", 3, 1, false, 1.5, true);
}

static void coming_back() {
    Net n;
    auto &a = n.add("A"), &b = n.add("B");
    n.run(5);
    a.remote.create();
    n.run(5);
    b.remote.join(a.remote.room.code, "");
    n.run(5);
    b.remote.ready(true);
    n.run(5);
    a.remote.start();
    n.run(200);
    const int seat = b.remote.pilot();
    const std::string token = b.remote.token;
    n.cut(b);
    n.run(120);
    CHECK(a.remote.match().seats()[size_t(seat)].bot); // a bot flies on
    auto& again = n.add("somebody", 0, 0, token);
    n.run(20);
    CHECK(again.remote.where == Remote::Where::Room && again.remote.playing() && again.remote.pilot() == seat && again.remote.name == "B");
    CHECK(!a.remote.match().seats()[size_t(seat)].bot);
    n.cut(again);
    n.run(60 * 61);
    CHECK(a.remote.room.members.size() == 1);
    auto& thief = n.add("X", 0, 0, token); // after a minute the seat is gone
    n.run(5);
    CHECK(thief.remote.where == Remote::Where::Lobby);
}

static void whole_match() {
    Net n;
    auto &a = n.add("A"), &b = n.add("B");
    n.run(5);
    a.remote.create();
    n.run(5);
    b.remote.join(a.remote.room.code, "");
    n.run(5);
    for (int match = 0; match < 2; ++match) { // and a rematch
        b.remote.ready(true);
        n.run(5);
        a.remote.start();
        n.run(10);
        CHECK(a.remote.room.playing);
        Bot pa(Skill::Hard, 1), pb(Skill::Easy, 2);
        int rounds = 0, done = 0;
        for (int i = 0; i < 60 * 60 * 8 && a.remote.room.playing; ++i)
            n.run(1, [&] {
                if (!a.remote.playing() || !b.remote.playing()) return;
                if (a.remote.pilot() >= 0) a.keys = pa.think(a.remote.match().world(), a.remote.pilot());
                if (b.remote.pilot() >= 0) b.keys = pb.think(b.remote.match().world(), b.remote.pilot());
                rounds += a.remote.new_round();
                done += a.remote.match().phase() == Phase::Done;
            });
        CHECK(rounds >= 3 && done > 100);
        CHECK(!a.remote.room.playing && a.remote.where == Remote::Where::Room && !a.remote.playing());
        CHECK(!a.remote.room.members[1].ready);
    }
}

static void garbage() {
    // Nothing that arrives may crash either side or get past the checks.
    Rng rng(77);
    std::vector<std::string> real; // genuine messages to twist
    Net n;
    auto &a = n.add("A");
    n.run(5);
    a.remote.create();
    n.run(5);
    RoomConfig cfg;
    cfg.bots = 7;
    a.remote.configure(cfg);
    n.run(5);
    a.remote.start();
    const auto forward = a.remote.send;
    a.remote.send = [&](std::string m) { if (real.size() < 400) real.push_back(m); forward(m); };
    std::vector<std::string> snaps;
    n.run(500, [&] { if (!a.down.queue.empty()) for (auto& m : a.down.queue) snaps.push_back(m.second); });
    for (int i = 0; i < 300; ++i) { // re-encode a running match for a fresh receiver each time
        Encoder e;
        std::vector<Event> ev = a.remote.match().world().events;
        if (i % 30 == 0) snaps.push_back(e.encode(a.remote.match(), i % 2 ? 0 : -1, 1, ev));
    }
    CHECK(real.size() > 100 && snaps.size() > 5);
    auto twist = [&](std::string m) {
        for (int k = 1 + rng.below(6); k > 0 && !m.empty(); --k) {
            const size_t at = size_t(rng.below(int(m.size())));
            switch (rng.below(4)) {
            case 0: m[at] = char(rng.next()); break;
            case 1: m.resize(at); break;
            case 2: m[at] = char(m[at] ^ (1 << rng.below(8))); break;
            default: m.insert(at, 1, char(rng.next()));
            }
        }
        return m;
    };
    server::Hub hub(1);
    for (int i = 0; i < 20000; ++i) {
        bool up = true;
        const int id = hub.connect({[](std::string) {}, [] { return size_t(0); }, [&](std::string) { up = false; }});
        Writer w;
        w.u8(1); w.u16(kVersion); w.text("x"); w.text("");
        if (rng.chance(0.9f)) hub.receive(id, w.out);
        for (int k = 0; k < 6 && up; ++k) {
            std::string m = rng.chance(0.6f) ? twist(real[size_t(rng.below(int(real.size())))]) : std::string();
            if (m.empty()) for (int b = rng.below(40); b > 0; --b) m += char(b == 1 ? rng.next() : rng.below(12));
            hub.receive(id, m);
        }
        if (i % 7 == 0) hub.tick();
        hub.disconnect(id);
    }
    int accepted = 0;
    for (int i = 0; i < 30000; ++i) {
        Remote victim;
        victim.send = [](std::string) {};
        victim.where = Remote::Where::Room;
        const std::string& whole = snaps[size_t(rng.below(int(snaps.size())))];
        accepted += victim.receive(twist(whole));
        for (int k = 0; k < 3 && victim.playing(); ++k) victim.tick({}); // whatever was accepted must run
    }
    std::printf("  %d of 30000 twisted snapshots were still well-formed, and ran\n", accepted);
}

static void flooding() {
    Net n;
    auto& a = n.add("A");
    n.run(5);
    for (int i = 0; i < 1000; ++i) a.remote.say("spam");
    n.run(2);
    CHECK(a.dropped);
}

static void load() {
    // Eight full rooms on one core, bots included.
    server::Hub hub(3);
    size_t bytes = 0;
    std::vector<int> ids;
    for (int i = 0; i < 64; ++i) {
        const int id = hub.connect({[&](std::string m) { bytes += m.size(); }, [] { return size_t(0); }, [](std::string) {}});
        Writer w;
        w.u8(1); w.u16(kVersion); w.text("P"); w.text("");
        hub.receive(id, w.out);
        ids.push_back(id);
    }
    // Rooms cannot be read back here, so every client simply opens its own with seven bots.
    for (int i = 0; i < 64; ++i) {
        hub.receive(ids[size_t(i)], std::string(1, char(ToServer::Create)));
        Writer w;
        RoomConfig c;
        c.bots = 7;
        c.rule = Rule::Timed;
        w.u8(unsigned(ToServer::Config));
        c.write(w);
        hub.receive(ids[size_t(i)], w.out);
        hub.receive(ids[size_t(i)], std::string(1, char(ToServer::Start)));
    }
    CHECK(hub.load().matches == 64);
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 600; ++i) hub.tick();
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 600;
    std::printf("  64 matches with 8 ships each: %.2f ms per tick of 16.7 ms, %.1f kB/s per player\n", ms, double(bytes) / 1000 / 10 / 64);
}

int main(int argc, char** argv) { // names of tests to run; none for all
    const std::pair<const char*, void (*)()> all[] = {{"lobby", lobby}, {"lines", good_and_bad_lines}, {"returning", coming_back}, {"specials", specials_online},
                                                      {"match", whole_match}, {"garbage", garbage}, {"flooding", flooding}, {"load", load}};
    for (auto& [name, fn] : all) {
        bool wanted = argc < 2;
        for (int i = 1; i < argc; ++i) wanted |= std::string(argv[i]) == name;
        if (!wanted) continue;
        std::printf("%s\n", name);
        fn();
        if (failures > 40) break;
    }
    std::printf(failures ? "%d checks FAILED\n" : "all passed\n", failures);
    return failures != 0;
}
