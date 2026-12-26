// SPDX-License-Identifier: MIT
#pragma once
#include "atlas.hpp"
#include "cascades.hpp"
#include "gl.hpp"
#include "sim/rock.hpp"
#include <memory>

namespace render {

struct Colour { float r = 1, g = 1, b = 1, a = 1; };
inline Colour mix(Colour a, Colour b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t}; }
inline Colour fade(Colour c, float a) { c.a *= a; return c; }
inline Colour bright(Colour c, float k) { return {c.r * k, c.g * k, c.b * k, c.a}; }

constexpr float kViewW = 1600, kViewH = 900, kHudH = 100; // interface units; the arena sits below the HUD

enum class Puff { Smoke, Glow, Spark, Ring, Fog };
enum class Align { Left, Centre, Right };

// Collects one frame, then draws it. Arena things are given in arena units and repeat across the
// wrapped edges by themselves. Interface things use 1600 x 900 units from the top left.
class Renderer {
public:
    bool start(std::string& error); // needs a current context
    void sky(uint32_t seed, Colour a, Colour b); // new background

    void begin(float time, bool walls = false); // walls: nothing repeats across the edges, not even light
    // state: scorched 0..1, embers 0..1, glow strength, seed for the wear pattern
    struct Wear { float burnt = 0, ember = 0, glow = 1, seed = 0; };
    void sprite(int which, sim::Vec2 pos, float angle, Colour paint, Wear wear, sim::Vec2 scale = {1, 1}, float roll = 0); // roll: leaning towards +y, in radians
    void rock(const sim::Comet& c, sim::Vec2 pos, float angle, float heat = 0); // heat 0 .. 1: glowing
    void star(sim::Vec2 pos, float radius, int which = 0);
    void black_hole(sim::Vec2 pos, float radius, float flare = 0); // flare: 0 calm .. about 1.6
    void light(sim::Vec2 pos, float reach, Colour power); // about half as bright at `reach` as next to it
    void puff(Puff kind, sim::Vec2 pos, sim::Vec2 half_axis, float half_width, Colour c, float seed = 0, float age = 0);

    void box(float x, float y, float w, float h, Colour c, float corner = 0, float border = 0);
    void line(float x0, float y0, float x1, float y1, float width, Colour c);
    void ring(float x, float y, float radius, float width, Colour c, float share = 1, float dashes = 0);
    void danger(float x, float y, float radius, float burnt, Colour c);
    void text(float x, float y, std::string_view utf8, float size, Colour c, Align align = Align::Left); // size: height of capitals
    float text_width(std::string_view utf8, float size) const { return font_.width(utf8) * size; }
    void diagram(int which, float x, float y, float angle, float scale, Colour c);
    void overlay(); // interface items so far belong to the arena; those that follow lie over the HUD area too

    void set_light_quality(int q) { light_quality_ = q; } // 0 low .. 2 high
    void set_sharpness(float s) { sharpness_ = s; }        // resolution of the arena, 1 = that of the window
    void finish(int width, int height, sim::Vec2 jolt, bool behind_hud = false); // draws to the window; menus let the arena fill it
    std::string info() const;

private:
    bool resize(int arena_width);
    void solve_light();
    void fullscreen();
    void shapes(const std::vector<float>& data, float time);

    Font font_;
    std::array<Atlas::Cell, kSprites> cell_{};
    Texture colour_, relief_, noise_, bumps_, glyphs_;
    Target material_, map_, around_, sky_, scene_;
    Cascades cascades_;
    int light_quality_ = 1;
    float sharpness_ = 1;
    std::vector<Target> bloom_;
    Program sprite_p_, rock_p_, body_p_, map_p_, blob_p_, around_p_, nebula_p_, compose_p_, particle_p_, down_p_, up_p_, final_p_, shape_p_;
    Stream sprite_s_, rock_s_, body_s_, particle_s_, blob_s_, shape_s_;
    GLuint empty_ = 0;
    std::vector<float> sprites_, rocks_, bodies_, covers_, smoke_, glow_, under_, over_, lamps_, shade_;
    sim::Vec2 hole_;
    float hole_radius_ = 0, time_ = 0;
    bool over_hud_ = false, walls_ = false;
    void set_edges();
    int arena_w_ = 0;
};

} // namespace render
