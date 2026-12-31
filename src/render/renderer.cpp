// SPDX-License-Identifier: MIT
#include "renderer.hpp"
#include "shaders.hpp"

namespace render {
using namespace sim;

namespace {
constexpr int kLightWidth[3] = {256, 512, 1024};

// Calls f(position) for every copy of a wrapped object that reaches into view; between walls there is just one.
template <class F> void copies(bool walls, Vec2 p, float reach, F f) {
    if (walls) { f(p); return; }
    p = wrap(p);
    const float hw = kArenaW / 2, hh = kArenaH / 2;
    for (int i = p.x > hw - reach ? -1 : 0; i <= (p.x < reach - hw ? 1 : 0); ++i)
        for (int j = p.y > hh - reach ? -1 : 0; j <= (p.y < reach - hh ? 1 : 0); ++j) f(p + Vec2{float(i) * kArenaW, float(j) * kArenaH});
}
void push(std::vector<float>& v, std::initializer_list<float> x) { v.insert(v.end(), x); }
} // namespace

bool Renderer::start(std::string& error) {
    if (!load_gl(error) || !cascades_.start(error)) return false;
    using namespace shader;
    if (!sprite_p_.build("sprite", kSpriteVertex, kSpriteFragment, error) || !rock_p_.build("rock", kRockVertex, kRockFragment, error) ||
        !body_p_.build("body", kBodyVertex, kBodyFragment, error) || !map_p_.build("map", kFullscreenVertex, kMapFragment, error) ||
        !blob_p_.build("blob", kBlobVertex, kBlobFragment, error) || !around_p_.build("around", kFullscreenVertex, kSurroundFragment, error) ||
        !nebula_p_.build("nebula", kFullscreenVertex, kNebulaFragment, error) || !compose_p_.build("compose", kFullscreenVertex, kComposeFragment, error) ||
        !particle_p_.build("particle", kParticleVertex, kParticleFragment, error) || !down_p_.build("down", kFullscreenVertex, kDownFragment, error) ||
        !up_p_.build("up", kFullscreenVertex, kUpFragment, error) || !final_p_.build("final", kFullscreenVertex, kFinalFragment, error) ||
        !shape_p_.build("shape", kShapeVertex, kShapeFragment, error))
        return false;

    auto upload = [](Texture& t, const Image& i, bool repeat, bool mips) { t.make(i.w, i.h, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, i.px.data(), repeat, mips); };
    const Atlas atlas = paint_atlas();
    cell_ = atlas.cell;
    upload(colour_, atlas.colour, false, true);
    upload(relief_, atlas.relief, false, true);
    upload(noise_, make_noise(), true, true);
    upload(bumps_, make_bumps(), true, true);
    font_ = make_font();
    upload(glyphs_, font_.distance, false, false);
    font_.distance = {};

    glGenVertexArrays(1, &empty_);
    sprite_s_.make({4, 4, 4, 4, 4, 1}, true);
    rock_s_.make({4, 4, 4, 1}, false);
    body_s_.make({4}, true);
    particle_s_.make({4, 4, 4}, true);
    blob_s_.make({4, 4}, true);
    shape_s_.make({4, 4, 4, 4}, true);

    if (!cascades_.resize(kLightWidth[0], kLightWidth[0] / 2) || !sky_.make(1024, 512, {GL_RGBA16F}, true)) {
        error = "this graphics card cannot draw to high dynamic range textures";
        return false;
    }
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    sky(1, {0.25f, 0.4f, 1, 1}, {0.8f, 0.25f, 0.6f, 1});
    return true;
}

std::string Renderer::info() const {
    auto s = [](GLenum e) { auto* p = reinterpret_cast<const char*>(glGetString(e)); return std::string(p ? p : "?"); };
    return s(GL_RENDERER) + ", " + s(GL_VERSION);
}

bool Renderer::resize(int w) {
    if (w == arena_w_) return true;
    arena_w_ = w;
    const int h = w / 2;
    bool ok = material_.make(w, h, {GL_RGBA8, GL_RGBA8, GL_RGBA16F}, false) && scene_.make(w, h, {GL_RGBA16F}, true);
    for (Target& t : bloom_) t.free();
    bloom_.clear();
    for (int bw = w / 2, bh = h / 2; bh >= 6 && bloom_.size() < 7; bw /= 2, bh /= 2) {
        bloom_.emplace_back();
        ok = ok && bloom_.back().make(bw, bh, {GL_RGBA16F}, true);
    }
    return ok;
}

// Bloom, shaking and light on solid things read beyond the edge of these pictures.
void Renderer::set_edges() {
    auto edges = [&](const Target& t) {
        for (const Texture& x : t.tex) {
            glBindTexture(GL_TEXTURE_2D, x.id);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, walls_ ? GL_CLAMP_TO_EDGE : GL_REPEAT);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, walls_ ? GL_CLAMP_TO_EDGE : GL_REPEAT);
        }
    };
    glActiveTexture(GL_TEXTURE0);
    edges(scene_);
    edges(around_);
    for (const Target& t : bloom_) edges(t);
}

void Renderer::fullscreen() {
    glBindVertexArray(empty_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

void Renderer::sky(uint32_t seed, Colour a, Colour b) {
    glDisable(GL_BLEND);
    sky_.bind();
    nebula_p_.use();
    nebula_p_.set("seed", float(seed % 997));
    nebula_p_.set("tint_a", a.r, a.g, a.b, 1);
    nebula_p_.set("tint_b", b.r, b.g, b.b, 1);
    fullscreen();
}

// --- collecting -----------------------------------------------------------------------------

void Renderer::begin(float time, bool walls) {
    walls_ = walls;
    time_ = time;
    for (auto* v : {&sprites_, &rocks_, &bodies_, &covers_, &smoke_, &glow_, &under_, &over_, &lamps_, &shade_}) v->clear();
    hole_radius_ = 0;
    over_hud_ = false;
}

void Renderer::sprite(int which, Vec2 pos, float angle, Colour c, Wear w, Vec2 scale, float roll) {
    const auto& k = cell_[size_t(which)];
    const Vec2 a = polar(angle), squeeze{scale.x, scale.y * std::cos(roll)}, lo{k.lo.x * squeeze.x, k.lo.y * squeeze.y}, hi{k.hi.x * squeeze.x, k.hi.y * squeeze.y};
    const float lean = std::sin(roll);
    c = {c.r * c.r, c.g * c.g, c.b * c.b, c.a}; // screen colour to (about) linear light, or it washes out
    copies(walls_, pos, std::max({-lo.x, -lo.y, hi.x, hi.y}) * 1.42f, [&](Vec2 p) {
        push(sprites_, {p.x, p.y, a.x, a.y, lo.x, lo.y, hi.x, hi.y, k.u0, k.v0, k.u1, k.v1, c.r, c.g, c.b, c.a, w.burnt, w.ember, w.glow, w.seed, lean});
    });
}

void Renderer::rock(const Comet& c, Vec2 pos, float angle, float heat) {
    const Rot r(angle);
    const std::vector<Vec2> pts = c.jagged();
    const size_t n = pts.size();
    const float opacity = std::min(1.0f, c.age / tune::kCometFadeIn), kind = c.rock == Rock::Meteor ? 1.0f : 0.0f, hurt = std::clamp(c.damage(), 0.0f, 0.99f), state = heat > 0 ? 1 + heat : hurt;
    // Three nested outlines: a soft rim for smooth edges, the edge itself, and where the slope ends.
    const float feather = 0.7f, bevel = std::min(c.radius * 0.42f, 9.0f);
    std::vector<Vec2> outer(n), inner(n), slope(n);
    for (size_t i = 0; i < n; ++i) {
        const Vec2 before = unit(pts[i] - pts[(i + n - 1) % n]), after = unit(pts[(i + 1) % n] - pts[i]);
        const Vec2 n0{before.y, -before.x}, n1{after.y, -after.x};
        const Vec2 out = unit(n0 + n1, n0);
        const float reach = std::min(1 / std::max(dot(out, n0), 0.3f), 2.2f);
        outer[i] = pts[i] + out * (feather * reach);
        inner[i] = pts[i] * (1 - bevel / std::max(len(pts[i]), bevel * 1.2f));
        slope[i] = out;
    }
    const Fracture f = c.fracture();
    copies(walls_, pos, c.reach + 2, [&](Vec2 at) {
        auto put = [&](Vec2 v, Vec2 s, float a, float seam) {
            const Vec2 w = at + r.to_world(v), g = c.grain + v;
            push(rocks_, {w.x, w.y, s.x, s.y, g.x, g.y, r.c, r.s, kind, c.tone, state, a * opacity, seam});
        };
        for (size_t i = 0; i < n; ++i) {
            const size_t j = (i + 1) % n;
            const Vec2 si = slope[i] * 0.85f, sj = slope[j] * 0.85f, ti = slope[i] * 0.70f, tj = slope[j] * 0.70f;
            put(outer[i], si, 0, 0); put(outer[j], sj, 0, 0); put(pts[j], sj, 1, 0);
            put(outer[i], si, 0, 0); put(pts[j], sj, 1, 0); put(pts[i], si, 1, 0);
            put(pts[i], si, 1, 0); put(pts[j], sj, 1, 0); put(inner[j], tj, 1, 0);
            put(pts[i], si, 1, 0); put(inner[j], tj, 1, 0); put(inner[i], ti, 1, 0);
            put({}, {}, 1, 0); put(inner[i], ti, 1, 0); put(inner[j], tj, 1, 0);
        }
        // Cracks run along the seams the rock will break at, from a hairline to a gap.
        const float width = 0.35f + 1.7f * hurt, a = 0.25f + 0.75f * std::min(1.0f, hurt * 1.6f);
        for (int s = 0; s < f.seams; ++s) {
            const auto& seam = f.seam[size_t(s)];
            const std::vector<Vec2> bend = c.jagged(seam.from, seam.to, seam.id);
            Rng uneven(seam.id);
            std::vector<Vec2> across(bend.size());
            for (size_t k = 0; k < bend.size(); ++k) {
                const Vec2 along = unit(bend[std::min(k + 1, bend.size() - 1)] - bend[k ? k - 1 : 0]);
                const bool end = k == 0 || k + 1 == bend.size();
                across[k] = perp(along) * (width * (end ? 0.5f : uneven.range(0.45f, 1.3f)));
            }
            for (size_t k = 0; k + 1 < bend.size(); ++k)
                for (float side : {-1.0f, 1.0f}) {
                    const Vec2 u = bend[k], v = bend[k + 1], du = across[k] * side, dv = across[k + 1] * side, lean = unit(du) * -0.8f;
                    put(u, lean, a, 1); put(v, lean, a, 1); put(v + dv, lean, a * 0.2f, 1);
                    put(u, lean, a, 1); put(v + dv, lean, a * 0.2f, 1); put(u + du, lean, a * 0.2f, 1);
                }
        }
    });
}

void Renderer::star(Vec2 pos, float radius, int which) {
    copies(walls_, pos, radius * 1.45f, [&](Vec2 p) { push(covers_, {p.x, p.y, radius, float(-which)}); });
}

void Renderer::black_hole(Vec2 pos, float radius, float flare) {
    if (radius > hole_radius_) { hole_ = pos; hole_radius_ = radius; } // only one can bend the light
    copies(walls_, pos, radius * 4.2f, [&](Vec2 p) { push(bodies_, {p.x, p.y, radius, 1 + flare}); push(covers_, {p.x, p.y, radius, 9}); });
}

void Renderer::light(Vec2 pos, float reach, Colour c) {
    // In two dimensions light falls off with distance, not its square: a lamp giving off `p` in total
    // yields p / r. The blob's profile (1 - x^2)^2 holds a third of pi r^2 times its middle.
    const float cell = kArenaW / float(cascades_.width()), radius = std::max(reach * 0.35f, 4.5f * cell);
    const float k = 0.42f * reach * 3 / (kPi * radius * radius) * cell;
    copies(walls_, pos, radius, [&](Vec2 p) { push(lamps_, {p.x, p.y, radius, 0, c.r * k, c.g * k, c.b * k, 0}); });
}

void Renderer::puff(Puff kind, Vec2 pos, Vec2 axis, float width, Colour c, float seed, float age) {
    copies(walls_, pos, std::max(len(axis), width), [&](Vec2 p) {
        if (kind == Puff::Smoke && width > 2) push(shade_, {p.x, p.y, width, c.a * std::max(0.0f, 1 - age) * 0.016f * kArenaW / float(cascades_.width()), 0, 0, 0, 0});
        push(kind == Puff::Smoke || kind == Puff::Fog ? smoke_ : glow_, {p.x, p.y, axis.x, axis.y, width, float(int(kind)), seed, age, c.r, c.g, c.b, c.a});
    });
}

void Renderer::overlay() { over_hud_ = true; }

void Renderer::box(float x, float y, float w, float h, Colour c, float corner, float border) {
    push(over_hud_ ? over_ : under_, {x + w / 2, y + h / 2, w / 2, h / 2, 1, 0, 0, 0, c.r, c.g, c.b, c.a, 0, std::min({corner, w / 2, h / 2}), border, 0});
}

void Renderer::line(float x0, float y0, float x1, float y1, float width, Colour c) {
    const Vec2 d{x1 - x0, y1 - y0}, a = unit(d);
    push(over_hud_ ? over_ : under_, {(x0 + x1) / 2, (y0 + y1) / 2, len(d) / 2, width / 2, a.x, a.y, 0, 0, c.r, c.g, c.b, c.a, 0, width / 2, 0, 0});
}

void Renderer::ring(float x, float y, float radius, float width, Colour c, float share, float dashes) {
    push(over_hud_ ? over_ : under_, {x, y, radius, radius, 1, 0, 0, 0, c.r, c.g, c.b, c.a, 1, width, share, dashes});
}

void Renderer::danger(float x, float y, float radius, float burnt, Colour c) {
    push(over_hud_ ? over_ : under_, {x, y, radius, radius, 1, 0, 0, 0, c.r, c.g, c.b, c.a, 4, burnt, 0, 0});
}

void Renderer::text(float x, float y, std::string_view s, float size, Colour c, Align align) {
    if (align != Align::Left) x -= text_width(s, size) * (align == Align::Centre ? 0.5f : 1.0f);
    while (!s.empty()) {
        const Font::Glyph& g = font_.glyph[next_char(s)];
        if (g.w > 0) {
            const float w = g.w * size, h = g.h * size;
            push(over_hud_ ? over_ : under_, {x + g.x * size + w / 2, y + g.y * size + h / 2, w / 2, h / 2, g.u0, g.v0, g.u1, g.v1, c.r, c.g, c.b, c.a, 2, 0.7f, 0, 0});
        }
        x += g.advance * size;
    }
}

void Renderer::diagram(int which, float x, float y, float angle, float scale, Colour c) {
    const auto& k = cell_[size_t(which)];
    const Vec2 a = polar(angle), mid = (k.lo + k.hi) * 0.5f * scale, half = (k.hi - k.lo) * 0.5f * scale;
    const Vec2 at = Rot(angle).to_world(mid);
    push(over_hud_ ? over_ : under_, {x + at.x, y - at.y, half.x, half.y, k.u0, k.v0, k.u1, k.v1, c.r, c.g, c.b, c.a, 3, 0, a.x, a.y});
}

// --- drawing --------------------------------------------------------------------------------

void Renderer::shapes(const std::vector<float>& data, float time) {
    shape_p_.use();
    shape_p_.texture("font", 0, glyphs_.id);
    shape_p_.texture("colour", 1, colour_.id);
    shape_p_.texture("relief", 2, relief_.id);
    shape_p_.set("time", time);
    shape_s_.draw(data);
}

void Renderer::solve_light() {
    const int w = kLightWidth[std::clamp(light_quality_, 0, 2)], h = w / 2;
    if (map_.w != w) {
        if (!map_.make(w, h, {GL_RGBA16F}, true) || !around_.make(w, h, {GL_RGBA16F, GL_RGBA16F}, true)) return;
        for (const Texture& t : around_.tex) {
            glBindTexture(GL_TEXTURE_2D, t.id);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        }
    }
    if (!cascades_.resize(w, h)) return;
    map_.bind();
    glDisable(GL_BLEND);
    map_p_.use();
    map_p_.texture("m0", 0, material_.tex[0].id);
    map_p_.texture("m1", 1, material_.tex[1].id);
    map_p_.texture("m2", 2, material_.tex[2].id);
    map_p_.texture("nebula", 3, sky_.tex[0].id);
    map_p_.texture("field", 4, cascades_.field().tex[0].id); // last frame's light, for the bounces
    map_p_.set("step_", 0.25f / float(w), 0.25f / float(h));
    map_p_.set("cell", kArenaW / float(w));
    map_p_.set("walls", walls_ ? 1.0f : 0.0f);
    fullscreen();
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    blob_p_.use();
    blob_s_.draw(lamps_);
    blob_s_.draw(shade_);
    cascades_.run(map_.tex[0].id);

    around_.bind();
    around_p_.use();
    around_p_.texture("field", 0, cascades_.field().tex[0].id);
    around_p_.texture("source", 1, cascades_.field().tex[1].id);
    around_p_.texture("map", 2, map_.tex[0].id);
    around_p_.set("cell", kArenaW / float(w));
    fullscreen();
    glActiveTexture(GL_TEXTURE0);
    for (const Texture& t : around_.tex) {
        glBindTexture(GL_TEXTURE_2D, t.id);
        glGenerateMipmap(GL_TEXTURE_2D);
    }
}

void Renderer::finish(int width, int height, Vec2 jolt, bool behind_hud) {
    // The largest 16:9 area that fits, with the arena as its lower eight ninths.
    int vw = width, vh = width * 9 / 16;
    if (vh > height) { vh = height; vw = height * 16 / 9; }
    const int vx = (width - vw) / 2, vy = (height - vh) / 2;
    if (!resize(std::clamp(int(float(vw) * sharpness_), 640, 3840) & ~1)) return;

    set_edges();

    // Materials.
    material_.bind();
    glDisable(GL_BLEND);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    body_p_.use();
    body_p_.texture("noise", 0, noise_.id);
    body_p_.set("time", time_);
    body_s_.draw(bodies_);
    rock_p_.use();
    rock_p_.texture("noise", 0, noise_.id);
    rock_p_.texture("bumps", 1, bumps_.id);
    rock_s_.draw(rocks_);
    sprite_p_.use();
    sprite_p_.texture("colour", 0, colour_.id);
    sprite_p_.texture("relief", 1, relief_.id);
    sprite_p_.texture("noise", 2, noise_.id);
    sprite_s_.draw(sprites_);
    // Stars and the horizon come last: whatever falls in goes under.
    body_p_.use();
    body_p_.texture("noise", 0, noise_.id);
    body_s_.draw(covers_);

    solve_light();
    const Target& field = cascades_.field();

    // Everything together, then what floats above it.
    scene_.bind();
    compose_p_.use();
    compose_p_.texture("m0", 0, material_.tex[0].id);
    compose_p_.texture("m1", 1, material_.tex[1].id);
    compose_p_.texture("m2", 2, material_.tex[2].id);
    compose_p_.texture("light", 3, field.tex[0].id);
    compose_p_.texture("nebula", 4, sky_.tex[0].id);
    compose_p_.texture("around", 5, around_.tex[0].id);
    compose_p_.texture("around_from", 6, around_.tex[1].id);
    compose_p_.set("hole", hole_.x, hole_.y, hole_radius_, 0);
    compose_p_.set("time", time_);
    compose_p_.set("walls", walls_ ? 1.0f : 0.0f);
    compose_p_.set("texel", kArenaW / float(arena_w_));
    fullscreen();
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    particle_p_.use();
    particle_p_.texture("noise", 0, noise_.id);
    particle_p_.texture("light", 1, field.tex[0].id);
    particle_p_.texture("solid", 2, material_.tex[0].id);
    particle_s_.draw(smoke_);
    particle_s_.draw(glow_);

    // Bloom: shrink step by step, then add the levels back up.
    glDisable(GL_BLEND);
    down_p_.use();
    for (size_t i = 0; i < bloom_.size(); ++i) {
        const Target& from = i ? bloom_[i - 1] : scene_;
        bloom_[i].bind();
        down_p_.texture("image", 0, from.tex[0].id);
        down_p_.set("step_", 1 / float(from.w), 1 / float(from.h));
        down_p_.set("knee", i ? 0.0f : 0.85f);
        fullscreen();
    }
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    up_p_.use();
    for (size_t i = bloom_.size(); i-- > 1;) {
        bloom_[i - 1].bind();
        up_p_.texture("image", 0, bloom_[i].tex[0].id);
        up_p_.set("step_", 1 / float(bloom_[i].w), 1 / float(bloom_[i].h));
        up_p_.set("gain", 0.82f);
        fullscreen();
    }

    // To the window.
    glDisable(GL_BLEND);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, width, height);
    glClear(GL_COLOR_BUFFER_BIT);
    glViewport(vx, vy, vw, behind_hud ? vh : vh * 8 / 9);
    final_p_.use();
    final_p_.set("narrow", behind_hud ? 8.0f / 9 : 1.0f);
    final_p_.texture("image", 0, scene_.tex[0].id);
    final_p_.texture("bloom", 1, bloom_[0].tex[0].id);
    final_p_.set("jolt", jolt.x / kArenaW, jolt.y / kArenaH);
    fullscreen();
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glViewport(vx, vy, vw, vh);
    glEnable(GL_SCISSOR_TEST);
    glScissor(vx, vy, vw, behind_hud ? vh : vh * 8 / 9); // arena markers must not spill into the HUD
    shapes(under_, time_);
    glScissor(vx, vy, vw, vh);
    shapes(over_, time_);
    glDisable(GL_SCISSOR_TEST);
}

} // namespace render
