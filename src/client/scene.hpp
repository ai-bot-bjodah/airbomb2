// SPDX-License-Identifier: MIT
#pragma once
#include "particles.hpp"
#include "sim/match.hpp"

namespace client {

Colour team_colour(int team);
Colour accent_colour(int mate); // tells ships of one team apart

// Turns the state of a match into pictures.
class Scene {
public:
    std::string done_hint; // under the final result
    void reset(render::Renderer& r, const sim::Match& m); // at the start of every round
    void tick(const sim::World& w);                       // once per simulation step, reads its events
    void draw(render::Renderer& r, const sim::Match& m, float ahead, unsigned locals);
    sim::Vec2 jolt() const { return sim::polar(clock_ * 97, shake_ * 0.4f); }
    size_t particles() const { return fx_.count(); }

private:
    void draw_world(render::Renderer& r, const sim::World& w, float ahead, unsigned locals);
    struct Sinking { // something on its way into a star or black hole; the simulation has let go of it
        bool is_ship = false, hot = false;
        sim::Ship ship;
        sim::Comet rock;
        int body = 0;
        sim::Vec2 pos, vel, stretch{1, 1};
        float angle = 0, spin = 0, size = 0, age = 0;
    };
    void sink(Sinking& s, const sim::World& w);
    void cross_horizon(const sim::Body& hole, sim::Vec2 up, sim::Vec2 vel, float k); // k: how big a meal
    void draw_hull(render::Renderer& r, const sim::Ship& s, sim::Vec2 pos, float angle, sim::Vec2 stretch, float heat);
    void draw_marks(render::Renderer& r, const sim::World& w, float ahead, unsigned locals);
    void draw_hud(render::Renderer& r, const sim::Match& m, unsigned locals);
    void flash(sim::Vec2 at, float reach, Colour c, float life) { flashes_.push_back({at, reach, c, life, life}); }

    // Effects near an edge continue on the other side, or are lost behind the wall.
    sim::Vec2 fold(sim::Vec2 p) const { return walls_ ? p : sim::wrap(p); }
    bool walls_ = false;
    Colour trim(const sim::Ship& s) const; // the colour of its nose, fins, wing tips and ring

    std::array<int, sim::kMaxShips> mate_{}; // place within the team, or -1 for a ship on its own side
    struct Flash { sim::Vec2 at; float reach; Colour power; float left, life; };
    Particles fx_;
    std::vector<Flash> flashes_;
    struct Ray { sim::Vec2 from, way; float left; }; // a lance that has just fired
    std::vector<Ray> rays_;
    void streak(render::Renderer& r, sim::Vec2 from, sim::Vec2 way, float width, Colour c, float wobble = 0); // a line of light, across the edges too
    std::vector<Sinking> sinking_;
    std::array<sim::Ship, sim::kMaxShips> ships_before_{}; // as of the previous step
    std::array<float, sim::kMaxShips> shield_hit_{}; // how brightly a shield still flashes
    std::vector<sim::Comet> rocks_before_;
    sim::Rng rng_{7};
    float shake_ = 0, clock_ = 0, feast_ = 0; // feast: how brightly the black hole flares after a meal
};

void pose_gallery(sim::Match& m); // a still life with everything in it, for checking the graphics

} // namespace client
