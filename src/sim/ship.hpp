// SPDX-License-Identifier: MIT
#pragma once
#include "convex.hpp"
#include "tuning.hpp"

namespace sim {

// x points forward, y to the left. Parents come before their children.
enum class Module : uint8_t {
    Core, Nose, InnerL, InnerR, OuterL, OuterR, PylonL, PylonR, EngineL, EngineR, SteerFore, SteerAft
};
constexpr int kModules = 12;

struct ModuleSpec {
    const char* name;
    int parent; // -1 for the core
    float hp, mass;
    std::array<Vec2, 4> shape; // convex, counter-clockwise
    Vec2 centre;
};
const std::array<ModuleSpec, kModules>& module_specs();
constexpr float kShipReach = 23 * tune::kShipScale; // no module extends further from the ship's origin

// What the pilot asks for. Sent over the network as is.
struct Input {
    float turn = 0;   // -1 right .. +1 left
    float thrust = 0, reverse = 0; // 0 .. 1
    bool fire = false, missile = false, mine = false, flare = false, boost = false, special = false;
};

enum class Special : uint8_t { None, Singularity, Lance, Tamer, Emp };

struct ModuleState {
    float hp = 0;
    bool attached = false, burning = false;
};

struct Ship {
    int id = -1; // player slot
    int team = 0;
    bool alive = false;
    Vec2 pos, vel;   // pos is the hull origin, not the centre of mass
    float angle = 0, spin = 0;
    std::array<ModuleState, kModules> mod;

    float heat = 0;
    bool overheated = false;
    int guns = 1;  // 1 .. kMaxGuns
    float shield = 0; // damage it still takes before the hull does
    int burst = 0; // shots still to come from the current trigger pull
    float cannon_wait = 0, missile_wait = 0, mine_wait = 0, flare_wait = 0;
    std::array<int, 2> rack{};
    std::array<float, 2> rack_reload{};
    int mines = 0, flares = 0;
    float mine_reload = 0, flare_reload = 0;
    Special special = Special::None;
    bool special_held = false; // the button; each press counts once
    float charge = 0;          // seconds until the lance fires or the rock flies
    int grip = 0;              // id of the rock being gripped
    float stun = 0;            // seconds until the engines come back
    float boost_left = 0, boost_wait = 0;
    float aiming = 0;        // how long the missile button has been held
    bool aim_spent = false;  // this press has already launched a missile
    int lock_target = -1;
    float lock = 0; // 0 .. 1
    float contact_wait = 0;
    // What the controls are doing, for drawing and sound.
    float thrusting = 0; // share of full engine thrust
    float reversing = 0; // share of full reverse thrust
    float turning = 0;   // -1 right .. +1 left, eased like a surface that needs time to move
    int last_hit_by = -1;

    // Derived from the surviving modules by refresh().
    float mass = 1, inertia = 1;
    Vec2 com;
    float thrust_accel = 0, steer = 1, pull = 0, left = 1, right = 1; // left, right: share of steer that way; pull: spin caused by lopsided engines at full thrust

    void spawn(int id, int team, Vec2 pos, float angle);
    void refresh();
    void repair();  // health pack: mends what is left and grows back one lost part; a sound ship gets a shield
    void restock(); // ammo pack: also adds a gun
    static float full_shield();
    bool has(Module m) const { return mod[int(m)].attached; }
    float health(Module m) const; // 0 .. 1
    float hull() const;           // share of total module health left
    bool critical() const { return alive && hull() < tune::kCriticalHull; }
    int missiles() const { return rack[0] + rack[1]; }
    Vec2 forward() const { return polar(angle); }
    Vec2 world(Vec2 local) const { return wrap(pos + Rot(angle).to_world(local)); }

    // Advances the pilot's controls and motion by one tick. External acceleration is gravity.
    // Clients also run this to predict their own ship.
    void fly(const Input& in, Vec2 external_accel);

    struct Hit { Module module; float t; };
    // First module crossed by a segment, relative to the ship at its current pose.
    std::optional<Hit> trace(Vec2 from_world, Vec2 motion) const;
    // Module nearest to a circle, if it touches the hull. normal points from hull to circle.
    struct Contact { Module module; Vec2 normal; float depth; Vec2 point; };
    std::optional<Contact> touch(Vec2 centre_world, float radius) const;
    // The same for a convex shape given relative to `at`.
    std::optional<Contact> touch(Vec2 at, std::span<const Vec2> shape, float reach) const;
    std::optional<Contact> touch(const Ship& other) const;
};

} // namespace sim
