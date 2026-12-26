// SPDX-License-Identifier: MIT
#pragma once
#include "rock.hpp"
#include "ship.hpp"

namespace sim {

constexpr int kMaxShips = 8;

enum class Centre : uint8_t { Empty, Star, DoubleStar, BlackHole, Random };
constexpr int kCentreChoices = 5;

struct WorldConfig {
    Centre centre = Centre::Empty; // Random is resolved when the world is created
    int comets = 2;                // 0 none .. 3 many, meteors included
    bool friendly_fire = false;
    bool walls = false;            // things bounce off the edges instead of crossing to the other side
    uint64_t seed = 1;
};

struct Body { // something heavy in the middle
    Vec2 pos, vel;
    float radius = 0, mu = 0;
    bool hot = false;
};

struct Bullet { Vec2 pos, vel; float life = 0; int owner = -1; };
struct Missile {
    int id = 0, owner = -1;
    Vec2 pos, vel;
    float angle = 0, life = 0;
    int target = -1; // ship slot
    int flare = -1;  // id of the flare that fooled it
};
struct Mine { int id = 0, owner = -1; Vec2 pos, vel; float age = 0; };
struct Flare { int id = 0, owner = -1; Vec2 pos, vel; float life = 0; };
struct Debris {
    int id = 0;
    Module module{};
    int owner = -1;
    Vec2 pos, vel;
    float angle = 0, spin = 0, life = 0;
    bool burning = false, spent = false;
};
enum class PackKind : uint8_t { Repair, Ammo };
struct Pack { int id = 0; PackKind kind{}; Vec2 pos, vel; float life = 0; };

enum class EventType : uint8_t {
    Shot, Hit, Blast, ModuleLost, ShipLost, CometHit, CometBreak, MissileLaunch, MineDrop, FlareDrop,
    Boost, Ignite, Swallowed, Ram, Overheat, PackDrop, PackTaken
};
struct Event { // for effects and sound only; the simulation never reads these back
    EventType type;
    Vec2 pos, vel;
    float size = 0;
    int ship = -1;
    int detail = 0;
    int rock = 0; // id, when a rock is swallowed
};

using Inputs = std::array<Input, kMaxShips>;

class World {
public:
    explicit World(const WorldConfig& cfg);

    void spawn_ship(int slot, int team, Vec2 pos, float angle);
    void remove_ship(int slot);
    void seed_comets(); // call once ships are placed
    void step(const Inputs& in);

    // Online play. A client runs the same world a little ahead of the server's latest word. In a
    // forecast everything moves, bounces and flies as usual, but nothing is hurt, broken or created,
    // except by the weapons of the ship flown here; what really happens comes from the server.
    void forecast(int pilot) { forecast_ = true; pilot_ = pilot; }
    void set_ticks(uint32_t t) { ticks_ = t; time_ = double(t) * tune::kDt; place_bodies(); }
    uint32_t ticks() const { return ticks_; }

    const WorldConfig& config() const { return cfg_; }
    double time() const { return time_; }
    // Between walls the straight line counts, otherwise the shortest way across the edges. Contacts can
    // use plain delta() either way: walls keep things inside, so nothing overlaps across an edge.
    Vec2 to(Vec2 a, Vec2 b) const { return cfg_.walls ? b - a : delta(a, b); }
    float distance(Vec2 a, Vec2 b) const { return len(to(a, b)); }
    // Brings a position back into the arena: to the nearest place `margin` off the wall, or round the edge.
    Vec2 inside(Vec2 p, float margin = 1) const;
    std::span<const Body> bodies() const { return {bodies_.data(), size_t(body_count_)}; }
    Vec2 gravity(Vec2 at) const;       // acts on everything but comets
    Vec2 comet_gravity(Vec2 at) const; // the same, or a stand-in when the centre is empty
    bool hostile(int a, int b) const { return a != b && ships[a].team != ships[b].team; }
    // Whether a missile seeker can see from a to b. Central bodies block it, and so do comets and
    // meteors at least as big as a ship.
    bool line_of_sight(Vec2 a, Vec2 b) const;
    bool can_hurt(int by, const Ship& s) const; // by: ship slot, or -1 for the environment
    float clearance(Vec2 at) const; // distance to the nearest ship or central body

    // Deals damage at a module, as a hit from `by` (-1 for the environment).
    void damage(Ship& s, Module m, float amount, int by);
    void blast(Vec2 at, float radius, float amount, int by);

    std::array<Ship, kMaxShips> ships;
    std::vector<Bullet> bullets;
    std::vector<Missile> missiles;
    std::vector<Mine> mines;
    std::vector<Flare> flares;
    std::vector<Debris> debris;
    std::vector<Comet> comets; // and meteors
    std::vector<Pack> packs;
    std::vector<Event> events; // from the latest step

    struct Stats { int shots = 0, bullet_hits = 0, missiles = 0, missile_hits = 0, kills = 0, packs = 0; float damage = 0; };
    std::array<Stats, kMaxShips> stats{};
    struct Kill { int victim, by; };
    std::vector<Kill> kills; // from the latest step

    // Events a client already saw in its own forecast.
    static bool foreseen(const Event& e, int pilot) { return e.ship == pilot && own_doing(e.type); }

private:
    void place_bodies();
    void weapons(Ship& s, const Input& in);
    void update_lock(Ship& s, bool held);
    void launch(Ship& s, int target);
    void move_packs();
    void burn(Ship& s);
    void detach(Ship& s, Module m, int by);
    void destroy(Ship& s, bool swallowed);
    void move_bullets();
    void move_missiles();
    void move_mines();
    void move_flares();
    void move_debris();
    void move_comets();
    void collide_ships();
    void hold(Ship& s);   // these two keep things between the walls and bounce them off
    void hold(Comet& c);
    Vec2 bounced(Vec2 pos, Vec2& vel, float radius) const;
    Vec2 mount(const Ship& s, Vec2 local) const { return inside(s.pos + Rot(s.angle).to_world(local)); } // where weapons come out
    float wall_ahead(Vec2 from, Vec2 motion) const; // share of the motion until a wall, or 2
    void hurt_comet(Comet& c, float amount, Vec2 at);
    void break_comet(Comet& c, float overkill, bool drops = true);
    void swallow(Vec2 pos, Vec2 vel, float size, int ship = -1); // tells whether a star or a black hole did it
    void run_blasts();
    void add_rock(Rock kind, bool ready);
    const Body* body_at(Vec2 p, float margin = 0) const;
    static bool own_doing(EventType t) {
        return t == EventType::Shot || t == EventType::MissileLaunch || t == EventType::MineDrop || t == EventType::FlareDrop ||
               t == EventType::Boost || t == EventType::Overheat;
    }
    void emit(EventType t, Vec2 pos, Vec2 vel = {}, float size = 0, int ship = -1, int detail = 0) {
        if (forecast_ && !(ship == pilot_ && own_doing(t))) return;
        events.push_back({t, inside(pos), vel, size, ship, detail, 0});
    }

    WorldConfig cfg_;
    Rng rng_;
    double time_ = 0;
    uint32_t ticks_ = 0;
    bool forecast_ = false;
    int pilot_ = -1;
    std::array<Body, 2> bodies_{};
    int body_count_ = 0;
    int next_id_ = 1;
    float comet_timer_ = 0;
    std::array<double, kMaxShips> hit_time_{};
    std::vector<Comet> fragments_;
    struct Blast { Vec2 at; float radius, amount; int by; bool heavy = false; }; // heavy: nearly full force to the rim
    std::vector<Blast> blasts_;
};

} // namespace sim
